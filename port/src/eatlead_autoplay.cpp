// eatlead - autoplay test harness: the engine side. See eatlead_autoplay.h and notes/autoplay.md.

#include "eatlead_autoplay.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <deque>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <regex>
#include <sstream>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <rex/app/app.h>
#include <rex/hid/input_system.h>
#include <rex/input_keys.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/memory_view.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/logging/logger.h>
#include <rex/ppc/midasm.h>
#include <rex/settings_registry.h>
#include <rex/ui/ui_system.h>

#include "eatlead_autoplay_script.h"
#include "eatlead_frame_capture.h"
#include "eatlead_pad.h"
#include "eatlead_settings.h"

namespace eatlead::autoplay {

namespace {

rex::hid::IInputSystem* g_input = nullptr;
rex::ui::IUISystem* g_ui = nullptr;
std::filesystem::path g_log_root;
std::optional<rex::kernel::MemoryView> g_view;
std::atomic<bool> g_running{false};
std::unique_ptr<std::jthread> g_thread;

// ---------------------------------------------------------------------------------------------
// Pad: what the script holds, merged into user 0.

std::mutex g_pad_mutex;
std::atomic<uint64_t> g_pad_polls{0};  // reads of pad 0, by the game
PadState g_pad;

void PadFilter(uint32_t user, pad::Gamepad& pad, bool& connected) {
  if (user != 0 || !g_running.load(std::memory_order_relaxed)) {
    return;
  }
  // Counted before g_pad is read: a read counted after the runner's mark sees what it set.
  g_pad_polls.fetch_add(1);
  PadState held;
  {
    std::lock_guard lock(g_pad_mutex);
    held = g_pad;
  }
  if (held == PadState{}) {
    return;
  }
  connected = true;
  pad.buttons = static_cast<uint16_t>(pad.buttons | held.buttons);
  pad.left_trigger = std::max(pad.left_trigger, held.left_trigger);
  pad.right_trigger = std::max(pad.right_trigger, held.right_trigger);
  if (held.lx || held.ly) {
    pad.lx = held.lx;
    pad.ly = held.ly;
  }
  if (held.rx || held.ry) {
    pad.rx = held.rx;
    pad.ry = held.ry;
  }
}

// ---------------------------------------------------------------------------------------------
// wait_for: a log sink keeps the recent lines; a wait matches any line written since the previous
// wait_for ended (or the script started), so an event that lands while the script is still busy
// with the command before the wait (a press's release gap, say) is not missed.

constexpr size_t kRecentLines = 1024;
std::mutex g_wait_mutex;
std::condition_variable_any g_wait_cv;
std::deque<std::pair<uint64_t, std::string>> g_recent;  // (sequence, text)
uint64_t g_last_sequence = 0;
uint64_t g_wait_mark = 0;

class WaitSink final : public rex::log::ILogSink {
 public:
  void Write(const rex::log::Message& message) override {
    const std::string_view text = message.text;
    if (text.starts_with("autoplay:")) {
      return;  // our own lines (which quote the pattern) never satisfy a wait
    }
    std::lock_guard lock(g_wait_mutex);
    g_last_sequence = std::max(g_last_sequence, message.sequence);
    g_recent.emplace_back(message.sequence, std::string(text));
    if (g_recent.size() > kRecentLines) {
      g_recent.pop_front();
    }
    g_wait_cv.notify_all();
  }
  void Flush() override {}
};

// Under g_wait_mutex: a line after the mark that matches.
bool MatchSinceMark(const std::regex& pattern) {
  for (const auto& [sequence, text] : g_recent) {
    if (sequence > g_wait_mark && std::regex_search(text, pattern)) {
      return true;
    }
  }
  return false;
}
WaitSink g_sink;
// Heap held and never destroyed at exit: a static guard's destructor could run after the logger
// is gone. Removed by quit and by Stop.
rex::ScopeGuard* g_sink_guard = nullptr;

void RemoveSink() {
  delete std::exchange(g_sink_guard, nullptr);
}

// ---------------------------------------------------------------------------------------------
// Screenshots: requested by the script thread, taken on the game thread at VdSwap.

std::mutex g_shot_mutex;
std::condition_variable_any g_shot_cv;
bool g_shot_pending = false;
int g_shot_skip = 0;
bool g_shot_done = false;
std::optional<capture::Frame> g_shot_frame;
std::string g_shot_error;
std::string g_shot_info;

// Called for every VdSwap (game thread) with the frontbuffer's texture fetch constant.
void OnSwap(u32 fetch_address) {
  if (!g_running.load(std::memory_order_relaxed)) {
    return;
  }
  std::lock_guard lock(g_shot_mutex);
  if (!g_shot_pending) {
    return;
  }
  // A few frames with resolve readback on before taking one, so the frontbuffer in guest memory
  // holds this frame.
  if (g_shot_skip > 0) {
    --g_shot_skip;
    return;
  }
  g_shot_pending = false;
  g_shot_done = true;
  g_shot_frame.reset();
  const u8* fetch = g_view ? g_view->TryTranslateVirtual<const u8*>(fetch_address) : nullptr;
  if (!fetch) {
    g_shot_error = "no texture fetch constant at VdSwap";
  } else {
    std::array<u32, 6> words{};
    for (size_t i = 0; i < words.size(); ++i) {
      u32 be;
      std::memcpy(&be, fetch + i * 4, 4);
      words[i] = __builtin_bswap32(be);
    }
    const capture::Frontbuffer fb = capture::DecodeFetch(words);
    auto translate = [](u32 address) -> const u8* {
      return g_view->TryTranslateVirtual<const u8*>(address);
    };
    std::string error;
    g_shot_frame = capture::Read(fb, translate, &error);
    char words_text[80];
    std::snprintf(words_text, sizeof(words_text), "%08X %08X %08X %08X %08X %08X", words[0],
                  words[1], words[2], words[3], words[4], words[5]);
    g_shot_error = error + " (" + capture::Describe(fb) + "; fetch " + words_text + ")";
    g_shot_info = capture::Describe(fb);
  }
  g_shot_cv.notify_all();
}

// ---------------------------------------------------------------------------------------------
// The backend the script runs against.

std::optional<rex::MouseButton> MouseButtonNamed(const std::string& name) {
  if (name == "LMB") return rex::MouseButton::kLeft;
  if (name == "RMB") return rex::MouseButton::kRight;
  if (name == "MMB") return rex::MouseButton::kMiddle;
  if (name == "Mouse4") return rex::MouseButton::kX1;
  if (name == "Mouse5") return rex::MouseButton::kX2;
  return std::nullopt;
}

// Window input goes to the input system on the UI thread, as the UI driver would deliver it.
void PostInput(rex::InputEvent event) {
  g_ui->PostTask([event]() mutable {
    if (g_running.load()) {
      g_input->OnInputEvent(event);
    }
  });
}

class EngineBackend final : public Backend {
 public:
  explicit EngineBackend(std::stop_token stop) : stop_(std::move(stop)) {}

  void SetPad(const PadState& pad) override {
    std::lock_guard lock(g_pad_mutex);
    g_pad = pad;
  }

  uint64_t PadPolls() override { return g_pad_polls.load(); }

  bool WaitPadPolls(uint64_t count) override {
    // The game reads the pad every frame, also in menus; a stall this long means it stopped (a
    // load), and the press goes on as before rather than holding the script.
    constexpr auto kGiveUp = std::chrono::seconds(10);
    const auto until = std::chrono::steady_clock::now() + kGiveUp;
    while (g_pad_polls.load() < count) {
      if (stop_.stop_requested()) {
        return false;
      }
      if (std::chrono::steady_clock::now() >= until) {
        REXLOG_WARN("autoplay: the game did not read the pad for {} s", kGiveUp.count());
        return true;
      }
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return true;
  }

  void Key(const std::string& key, bool down) override {
    const rex::VirtualKey vk = g_input->ParseVirtualKey(key);
    if (vk == rex::VirtualKey::kNone) {
      REXLOG_WARN("autoplay: unknown key '{}'", key);
      return;
    }
    rex::InputEvent event;
    event.type = down ? rex::InputEvent::Type::kKeyDown : rex::InputEvent::Type::kKeyUp;
    event.key = vk;
    PostInput(event);
  }

  void MouseMove(double dx, double dy) override {
    rex::InputEvent event;
    event.type = rex::InputEvent::Type::kMotion;
    const rex::PointerState pointer = g_input->GetPointer();
    event.dx = static_cast<float>(dx);
    event.dy = static_cast<float>(dy);
    event.x = pointer.x + event.dx;
    event.y = pointer.y + event.dy;
    PostInput(event);
  }

  void MouseButton(const std::string& button, bool down) override {
    const auto which = MouseButtonNamed(button);
    if (!which) {
      return;
    }
    rex::InputEvent event;
    event.type = down ? rex::InputEvent::Type::kButtonDown : rex::InputEvent::Type::kButtonUp;
    event.button = *which;
    PostInput(event);
  }

  bool Screenshot(const std::string& name) override {
    // The frontbuffer reaches guest memory only with resolve readback on; turn it on for the shot.
    constexpr char kReadback[] = "gpu.xenos.readback_resolve";
    std::string previous;
    if (auto setting = REX_SETTINGS().Find(kReadback); setting) {
      previous = (*setting)->GetText();
    }
    const bool switched = previous != "full" && REX_SETTINGS().SetText(kReadback, "full");
    std::optional<capture::Frame> frame;
    std::string error;
    std::string info;
    {
      std::unique_lock lock(g_shot_mutex);
      g_shot_pending = true;
      g_shot_skip = 3;
      g_shot_done = false;
      g_shot_cv.wait_for(lock, stop_, std::chrono::seconds(10), [] { return g_shot_done; });
      if (!g_shot_done) {
        g_shot_pending = false;
        error = "no frame presented within 10 s";
      } else {
        frame = std::move(g_shot_frame);
        error = g_shot_error;
        info = g_shot_info;
      }
    }
    if (switched) {
      (void)REX_SETTINGS().SetText(kReadback, previous);
    }
    if (!frame) {
      REXLOG_WARN("autoplay: screenshot {} failed: {}", name, error);
      return false;
    }
    const std::filesystem::path path = g_log_root / "autoplay" / (name + ".png");
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    if (!capture::WritePng(path, *frame)) {
      REXLOG_WARN("autoplay: cannot write {}", path.string());
      return false;
    }
    REXLOG_INFO("autoplay: screenshot {} ({}) -> {}", name, info, path.string());
    return true;
  }

  void Marker(const std::string& text) override { REXLOG_INFO("autoplay: MARKER {}", text); }

  bool SetSetting(const std::string& name, const std::string& value) override {
    auto set = REX_SETTINGS().SetText(name, value);
    if (!set) {
      REXLOG_WARN("autoplay: cannot set {} to '{}': {}", name, value, set.error().message);
      return false;
    }
    REXLOG_INFO("autoplay: set {} = {}", name, value);
    return true;
  }

  bool WaitForLog(const std::string& regex, std::chrono::milliseconds timeout) override {
    std::optional<std::regex> pattern;
    try {
      pattern.emplace(regex, std::regex::ECMAScript);
    } catch (const std::regex_error&) {
      REXLOG_WARN("autoplay: bad regex '{}'", regex);
      return false;
    }
    REXLOG_INFO("autoplay: wait_for '{}' ({} s)", regex, timeout.count() / 1000.0);
    bool hit = false;
    {
      std::unique_lock lock(g_wait_mutex);
      hit = g_wait_cv.wait_for(lock, stop_, timeout, [&] { return MatchSinceMark(*pattern); });
      g_wait_mark = g_last_sequence;
    }
    if (hit) {
      REXLOG_INFO("autoplay: wait_for '{}' matched", regex);
    }
    return hit;
  }

  bool Sleep(std::chrono::milliseconds duration) override {
    std::mutex mutex;
    std::condition_variable_any cv;
    std::unique_lock lock(mutex);
    cv.wait_for(lock, stop_, duration, [] { return false; });
    return !stop_.stop_requested();
  }

  bool Stopping() override { return stop_.stop_requested(); }

  void Quit() override {
    REXLOG_INFO("autoplay: quit");
    RemoveSink();
    rex::app::RequestShutdown(0);
  }

  void Log(const std::string& text) override { REXLOG_WARN("autoplay: {}", text); }

 private:
  std::stop_token stop_;
};

std::string ReadText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    return {};
  }
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

}  // namespace

void Init(rex::hid::IInputSystem& input, rex::ui::IUISystem& ui, std::filesystem::path log_root) {
  g_input = &input;
  g_ui = &ui;
  g_log_root = std::move(log_root);
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  const std::string script_path = eatlead::Settings().autoplay.Get();
  if (script_path.empty()) {
    return {};  // off: nothing registered, nothing runs
  }
  const std::string text = ReadText(script_path);
  if (text.empty()) {
    REXLOG_ERROR("autoplay: cannot read the script {}", script_path);
    return {};
  }
  ParseResult parsed = Parse(text);
  for (const std::string& error : parsed.errors) {
    REXLOG_ERROR("autoplay: {}: {}", script_path, error);
  }
  if (!parsed.errors.empty()) {
    REXLOG_ERROR("autoplay: not running {} ({} errors)", script_path, parsed.errors.size());
    return {};
  }
  g_view.emplace(title.GetGuestMemory().GetView());
  // First, so the keyboard and mouse layer sees the script's pad as a pad.
  pad::AddFilter(PadFilter, /*first=*/true);
  g_sink_guard = new rex::ScopeGuard(REX_LOGGER().AddSink(g_sink));
  {
    // The sink replays the kept lines on AddSink; waits start from here.
    std::lock_guard lock(g_wait_mutex);
    g_wait_mark = g_last_sequence;
  }
  g_running.store(true);
  REXLOG_INFO("autoplay: running {} ({} commands)", script_path, parsed.commands.size());
  g_thread = std::make_unique<std::jthread>(
      [commands = std::move(parsed.commands)](std::stop_token stop) {
        EngineBackend backend(stop);
        const RunResult result = Run(commands, backend);
        REXLOG_INFO("autoplay: finished, {} failure(s){}", result.failures,
                    result.stopped ? " (stopped)" : "");
        {
          std::lock_guard lock(g_pad_mutex);
          g_pad = {};
        }
        if (!result.quit) {
          g_running.store(false);
        }
      });
  return {};
}

void Stop() {
  if (g_thread) {
    g_thread->request_stop();
    if (g_thread->joinable() && g_thread->get_id() != std::this_thread::get_id()) {
      g_thread->join();
    }
    g_thread.reset();
  }
  g_running.store(false);
  RemoveSink();
}

bool Running() {
  return g_running.load();
}

}  // namespace eatlead::autoplay

// D3D Swap (0x822765C0) calling VdSwap: r4 points at the frontbuffer's texture fetch constant.
REX_MIDASM_HOOK(EatleadAutoplaySwap, (PPCRegister& fetch)) {
  eatlead::autoplay::OnSwap(fetch.u32);
}
REX_MIDASM_AT(EatleadAutoplaySwap, 0x82276824, before, r4);
