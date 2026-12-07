// eatlead - keyboard and mouse button prompts at run time. See eatlead_glyphs.h and notes/kbm.md 7.
//
// The game's button sprite sheet (UI_Buttons_X360) is a texture in guest physical memory. The port
// reads the original from the disc, finds every copy in memory by its contents (an incremental scan
// on the game thread, repeated so a level load that re-uploads or moves it is picked up), and keeps
// each copy holding the keyboard and mouse sheet while those are in use, the original otherwise.
// It only ever writes over memory that holds exactly the game's sheet or exactly what it last wrote
// there. Writes go through GuestMemory, so the GPU's write watch sees them and re-uploads the
// texture.

#include "eatlead_glyphs.h"

#include "generated/default/eatlead_funcs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

#include <imgui.h>

#include <rex/filesystem/file.h>
#include <rex/filesystem/file_open.h>
#include <rex/filesystem/file_system.h>
#include <rex/kernel/guest_memory.h>
#include <rex/kernel/memory_view.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/ui/ui_system.h>

#include "eatlead_glyph_sheet.h"
#include "eatlead_kbm.h"

namespace eatlead::glyphs {

namespace {

constexpr char kGamePath[] = "game:\\Games\\0000000100000001.gam";
constexpr char kSheetName[] = "ui_x360buttons";  // the texture record's name, NUL included below
constexpr uint32_t kTexelsAfterName = 0x60;       // texel block starts 0x60 after the name
constexpr uint32_t kSearchBytes = 8u << 20;       // the record sits in the first MB of the file

// Where copies can be: the physical views at 0xA0000000 (64 KB pages) and 0xE0000000 (4 KB pages).
// Texture bases are 4 KB aligned.
struct ScanRange {
  u32 start, end;
};
constexpr ScanRange kScanRanges[] = {{0xA0000000u, 0xC0000000u}, {0xE0000000u, 0xFFFF0000u}};
constexpr u32 kPage = 0x1000;
constexpr u32 kPagesPerTick = 4096;     // 16 MB of address space per frame
constexpr int kRescanFrames = 600;      // a fresh pass every ~10 s while a copy is known
constexpr int kVerifyFrames = 15;

struct Copy {
  u32 address = 0;
  u32 physical = 0;
  std::shared_ptr<const std::vector<uint8_t>> written;  // what the port last wrote, or null
};

rex::kernel::GuestMemory* g_memory = nullptr;
std::optional<rex::kernel::MemoryView> g_view;
std::vector<uint8_t> g_original;  // the game's texture block, from the disc
std::shared_ptr<const std::vector<uint8_t>> g_original_shared;
std::vector<uint8_t> g_font_ttf;
bool g_ready = false;

// The keyboard and mouse texture, built off the game thread.
std::mutex g_build_mutex;
std::shared_ptr<const std::vector<uint8_t>> g_kbm_texture;
GlyphSet g_built_for{};
bool g_building = false;
GlyphSet g_requested{};
bool g_requested_valid = false;

// Game thread state.
std::vector<Copy> g_copies;
std::vector<Copy> g_pass_found;
size_t g_scan_range = 0;
u32 g_scan_cursor = kScanRanges[0].start;
bool g_scanning = true;
int g_frames_since_pass = 0;
int g_frame = 0;
bool g_last_want = false;
bool g_logged_no_copy = false;

u32 PhysicalOf(u32 address) {
  return address >= 0xE0000000u ? address - 0xE0000000u + 0x1000u : address & 0x1FFFFFFFu;
}

std::span<const uint8_t> Readable(u32 address, u32 length) {
  if (!g_memory) {
    return {};
  }
  auto span = g_memory->GetReadOnlySpan(address, length);
  if (!span) {
    return {};
  }
  return {reinterpret_cast<const uint8_t*>(span->data()), span->size()};
}

std::filesystem::path FindFont() {
  const std::string configured = kbm::Settings().prompt_font.Get();
  if (!configured.empty()) {
    return configured;
  }
  std::vector<std::filesystem::path> candidates;
#ifdef _WIN32
  std::filesystem::path windows = "C:\\Windows";
  char* windir = nullptr;
  size_t length = 0;
  if (_dupenv_s(&windir, &length, "WINDIR") == 0 && windir) {
    windows = windir;
  }
  std::free(windir);
  const std::filesystem::path fonts = windows / "Fonts";
  for (const char* name : {"segoeuib.ttf", "arialbd.ttf", "tahomabd.ttf", "verdanab.ttf"}) {
    candidates.push_back(fonts / name);
  }
#else
  for (const char* path : {"/usr/share/fonts/truetype/dejavu/DejaVuSans-Bold.ttf",
                           "/usr/share/fonts/TTF/DejaVuSans-Bold.ttf",
                           "/usr/share/fonts/dejavu/DejaVuSans-Bold.ttf"}) {
    candidates.emplace_back(path);
  }
#endif
  for (const auto& path : candidates) {
    std::error_code ec;
    if (std::filesystem::is_regular_file(path, ec)) {
      return path;
    }
  }
  return {};
}

std::vector<uint8_t> ReadHostFile(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::vector<uint8_t>((std::istreambuf_iterator<char>(in)), {});
}

// The texel block of UI_Buttons_X360 from the disc's .gam.
std::vector<uint8_t> ReadOriginal(rex::filesystem::IFileSystem& fs) {
  auto opened = fs.Open(kGamePath, rex::filesystem::OpenOptions{});
  if (!opened) {
    REXLOG_WARN("eatlead_glyphs: cannot open {}: {}", kGamePath, opened.error().message);
    return {};
  }
  std::vector<uint8_t> head(kSearchBytes);
  auto read = opened->file->Read(head, 0);
  if (!read) {
    REXLOG_WARN("eatlead_glyphs: cannot read {}: {}", kGamePath, read.error().message);
    return {};
  }
  head.resize(*read);
  const auto name = std::span(kSheetName, sizeof(kSheetName));  // with the NUL
  const auto it = std::search(head.begin(), head.end(), name.begin(), name.end());
  if (it == head.end()) {
    REXLOG_WARN("eatlead_glyphs: no {} record in {}", kSheetName, kGamePath);
    return {};
  }
  const u64 offset = static_cast<u64>(it - head.begin()) + kTexelsAfterName;
  std::vector<uint8_t> texture(kTextureBytes);
  auto texels = opened->file->Read(texture, offset);
  if (!texels || *texels != kTextureBytes) {
    REXLOG_WARN("eatlead_glyphs: short read of the sheet at {:#x}", offset);
    return {};
  }
  // Sanity: the A button is opaque in the middle, the sheet's bottom right corner is empty.
  const Image sheet = DecodeBaseLevel(texture);
  auto alpha = [&](int x, int y) { return sheet.rgba[(y * kSheetSize + x) * 4 + 3]; };
  if (alpha(23, 22) < 200 || alpha(250, 250) != 0) {
    REXLOG_WARN("eatlead_glyphs: the sheet at {:#x} does not look like the button sheet", offset);
    return {};
  }
  REXLOG_INFO("eatlead_glyphs: button sheet read from {} at {:#x}", kGamePath, offset);
  return texture;
}

void StartBuild(const GlyphSet& glyphs) {
  {
    std::lock_guard lock(g_build_mutex);
    if (g_building) {
      return;  // the next check after it finishes starts another
    }
    g_building = true;
  }
  // Pure CPU work on its own thread: no guest memory, so nothing to stop at exit.
  std::thread([glyphs, original = g_original, ttf = g_font_ttf] {
    const Font font = ttf.empty() ? Font() : Font(ttf);
    const Image sheet = BuildSheet(DecodeBaseLevel(original), glyphs, font);
    auto texture = std::make_shared<const std::vector<uint8_t>>(EncodeTexture(sheet, original));
    std::lock_guard lock(g_build_mutex);
    g_kbm_texture = std::move(texture);
    g_built_for = glyphs;
    g_building = false;
  }).detach();
}

std::shared_ptr<const std::vector<uint8_t>> BuiltTexture(GlyphSet* built_for) {
  std::lock_guard lock(g_build_mutex);
  if (built_for) {
    *built_for = g_built_for;
  }
  return g_kbm_texture;
}

bool KnownPhysical(const std::vector<Copy>& copies, u32 physical) {
  return std::ranges::any_of(copies, [physical](const Copy& c) { return c.physical == physical; });
}

// One slice of the scan for copies of the sheet (the original or our sheet).
void ScanStep(const std::shared_ptr<const std::vector<uint8_t>>& kbm) {
  for (u32 n = 0; n < kPagesPerTick; ++n) {
    if (g_scan_cursor >= kScanRanges[g_scan_range].end) {
      if (++g_scan_range == std::size(kScanRanges)) {
        // A pass is complete: keep what it found plus what is still verified.
        for (Copy& found : g_pass_found) {
          if (!KnownPhysical(g_copies, found.physical)) {
            REXLOG_INFO("eatlead_glyphs: button sheet at {:08X} (physical {:08X})", found.address,
                        found.physical);
            g_copies.push_back(found);
          }
        }
        g_pass_found.clear();
        g_scan_range = 0;
        g_scan_cursor = kScanRanges[0].start;
        g_scanning = false;
        g_frames_since_pass = 0;
        if (g_copies.empty() && !g_logged_no_copy) {
          g_logged_no_copy = true;
          REXLOG_INFO("eatlead_glyphs: no copy of the button sheet in memory yet");
        }
        return;
      }
      g_scan_cursor = kScanRanges[g_scan_range].start;
    }
    const u32 address = g_scan_cursor;
    g_scan_cursor += kPage;
    const uint8_t* page = g_view->TryTranslateVirtual<const uint8_t*>(address);
    if (!page) {
      continue;
    }
    const bool original = std::memcmp(page, g_original.data(), 64) == 0;
    const bool ours = kbm && std::memcmp(page, kbm->data(), 64) == 0;
    if (!original && !ours) {
      continue;
    }
    const u32 physical = PhysicalOf(address);
    if (KnownPhysical(g_copies, physical) || KnownPhysical(g_pass_found, physical)) {
      continue;
    }
    const std::span<const uint8_t> current = Readable(address, kReplacedBytes);
    if (current.empty()) {
      continue;
    }
    Copy copy{address, physical, nullptr};
    if (Classify(current, g_original, kbm ? std::span<const uint8_t>(*kbm)
                                          : std::span<const uint8_t>()) == Content::kWritten) {
      copy.written = kbm;  // ours from before the copy was lost track of
    }
    if (copy.written || Classify(current, g_original, {}) == Content::kOriginal) {
      g_pass_found.push_back(std::move(copy));
    }
  }
}

// Right before a write: the first and last 4 KB still hold what the full compare found.
bool StillHolds(u32 address, Content content, const Copy& copy) {
  const std::vector<uint8_t>* expected =
      content == Content::kOriginal ? &g_original : copy.written.get();
  if (!expected) {
    return false;
  }
  constexpr u32 kEdge = 0x1000;
  const std::span<const uint8_t> head = Readable(address, kEdge);
  const std::span<const uint8_t> tail = Readable(address + kReplacedBytes - kEdge, kEdge);
  return head.size() == kEdge && tail.size() == kEdge &&
         std::memcmp(head.data(), expected->data(), kEdge) == 0 &&
         std::memcmp(tail.data(), expected->data() + kReplacedBytes - kEdge, kEdge) == 0;
}

// Keeps every known copy holding `desired`, forgetting copies that no longer hold the sheet.
void Apply(const std::shared_ptr<const std::vector<uint8_t>>& desired) {
  for (auto it = g_copies.begin(); it != g_copies.end();) {
    const std::span<const uint8_t> current = Readable(it->address, kReplacedBytes);
    const Content content =
        current.empty() ? Content::kOther
                        : Classify(current, g_original,
                                   it->written ? std::span<const uint8_t>(*it->written)
                                               : std::span<const uint8_t>());
    if (content == Content::kOther) {
      REXLOG_INFO("eatlead_glyphs: the button sheet at {:08X} is gone, scanning again",
                  it->address);
      it = g_copies.erase(it);
      g_scanning = true;
      continue;
    }
    if (ShouldWrite(content, current, *desired) && !StillHolds(it->address, content, *it)) {
      // Something started writing the memory between the compare and now: leave it.
      REXLOG_INFO("eatlead_glyphs: the button sheet at {:08X} changed under us, scanning again",
                  it->address);
      it = g_copies.erase(it);
      g_scanning = true;
      continue;
    }
    if (ShouldWrite(content, current, *desired)) {
      auto written = g_memory->CopyTo(
          it->address, std::as_bytes(std::span(desired->data(), kReplacedBytes)));
      if (!written) {
        REXLOG_WARN("eatlead_glyphs: cannot write the sheet at {:08X}: {}", it->address,
                    written.error().message);
        it = g_copies.erase(it);
        continue;
      }
      it->written = desired;
    }
    ++it;
  }
}

// ---------------------------------------------------------------------------------------------
// The Controller Layout screen: a keyboard and mouse controls panel over the pad picture.

std::atomic<bool> g_layout_shown{false};
std::atomic<bool> g_panel_wanted{false};
std::atomic<bool> g_panel_added{false};
rex::ui::IUISystem* g_ui = nullptr;
ImFont* g_panel_font = nullptr;

class LayoutPanel final : public rex::ui::DialogBase {
 public:
  bool Draw(ImGuiIO& io) override {
    if (!g_panel_wanted.load()) {
      return false;
    }
    const float w = io.DisplaySize.x;
    const float h = io.DisplaySize.y;
    // Over the controller picture on the right of the Controller Layout screen.
    ImGui::SetNextWindowPos(ImVec2(w * 0.465f, h * 0.215f));
    ImGui::SetNextWindowSize(ImVec2(w * 0.47f, h * 0.66f));
    ImGui::PushStyleColor(ImGuiCol_WindowBg, ImVec4(0.16f, 0.10f, 0.07f, 0.97f));
    ImGui::PushStyleColor(ImGuiCol_Border, ImVec4(0.72f, 0.45f, 0.27f, 1.0f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding, h * 0.012f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, std::max(1.0f, h * 0.002f));
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(w * 0.018f, h * 0.022f));
    constexpr ImGuiWindowFlags kFlags =
        ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoNav |
        ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing |
        ImGuiWindowFlags_NoBringToFrontOnFocus;
    if (ImGui::Begin("##eatlead_kbm_layout", nullptr, kFlags)) {
      const float size = std::max(12.0f, h * 0.026f);
      ImGui::PushFont(g_panel_font, size * 1.35f);
      ImGui::TextColored(ImVec4(0.95f, 0.86f, 0.74f, 1.0f), "Keyboard & Mouse");
      ImGui::PopFont();
      ImGui::Dummy(ImVec2(0, size * 0.4f));
      ImGui::PushFont(g_panel_font, size);
      if (ImGui::BeginTable("##controls", 2, ImGuiTableFlags_SizingStretchProp)) {
        ImGui::TableSetupColumn("action", ImGuiTableColumnFlags_WidthStretch, 1.25f);
        ImGui::TableSetupColumn("keys", ImGuiTableColumnFlags_WidthStretch, 1.0f);
        for (const auto& [action, keys] : kbm::ControlsList()) {
          ImGui::TableNextRow();
          ImGui::TableSetColumnIndex(0);
          ImGui::TextColored(ImVec4(0.93f, 0.90f, 0.86f, 1.0f), "%s", action.c_str());
          ImGui::TableSetColumnIndex(1);
          ImGui::TextColored(ImVec4(1.0f, 0.80f, 0.35f, 1.0f), "%s", keys.c_str());
        }
        ImGui::EndTable();
      }
      ImGui::PopFont();
    }
    ImGui::End();
    ImGui::PopStyleVar(3);
    ImGui::PopStyleColor(2);
    return true;
  }
  void OnClose() override { g_panel_added.store(false); }
};

void UpdatePanel(bool want_kbm) {
  const bool wanted = want_kbm && g_layout_shown.load();
  g_panel_wanted.store(wanted);
  if (wanted && g_ui && !g_panel_added.exchange(true)) {
    // The dialog only exists while the screen is up, so ImGui sees no input the rest of the time.
    g_ui->PostTask([] { g_ui->AddDialog(std::make_unique<LayoutPanel>()); });
  }
}

// A script op's own debug text (its ToString, vtable slot 0x60), called on the guest stack below
// the caller's frame. Used once per op to tell which dialog a Show/Hide op names.
std::string PrintOp(PPCContext& ctx, u8* base, u32 op) {
  auto load32 = [base](u32 addr) {
    return __builtin_bswap32(*reinterpret_cast<const u32*>(base + addr));
  };
  const u32 printer = load32(load32(op) + 0x60);
  PPCFunc* fn = rex::ppc::ResolveFunction(printer);
  if (!fn) {
    return {};
  }
  const PPCContext saved = ctx;
  const u32 sp = ctx.r1.u32;
  const u32 buffer = (sp - 0x500) & ~0xFu;
  constexpr u32 kBufferSize = 0x300;
  std::memset(base + buffer, 0, kBufferSize);
  ctx.r1.u32 = sp - 0xA00;
  ctx.r3.u32 = op;
  ctx.r4.u32 = buffer;
  fn(ctx, base);
  const char* text = reinterpret_cast<const char*>(base + buffer);
  std::string out(text, strnlen(text, kBufferSize - 1));
  ctx = saved;
  return out;
}

std::mutex g_op_mutex;
// Keyed by op address, valid only while the op's first 0x48 bytes are unchanged (an op freed and
// reused by a level load is looked at again).
constexpr u32 kOpKeyBytes = 0x48;
struct LayoutEntry {
  std::array<u8, kOpKeyBytes> bytes;
  bool layout;
};
std::unordered_map<u32, LayoutEntry> g_op_is_layout;

std::array<u8, kOpKeyBytes> OpBytes(u8* base, u32 op) {
  std::array<u8, kOpKeyBytes> bytes;
  std::memcpy(bytes.data(), base + op, bytes.size());
  return bytes;
}

bool IsLayoutOp(PPCContext& ctx, u8* base, u32 op, const char* what) {
  {
    std::lock_guard lock(g_op_mutex);
    if (const auto it = g_op_is_layout.find(op);
        it != g_op_is_layout.end() && it->second.bytes == OpBytes(base, op)) {
      return it->second.layout;
    }
  }
  const std::string text = PrintOp(ctx, base, op);
  const bool layout = text.find("ControllerLayout") != std::string::npos;
  if (kbm::Settings().debug_log.Get() || layout) {
    REXLOG_INFO("eatlead_glyphs: {} op {:08X} '{}'", what, op, text);
  }
  std::lock_guard lock(g_op_mutex);
  g_op_is_layout.insert_or_assign(op, LayoutEntry{OpBytes(base, op), layout});
  return layout;
}

}  // namespace

void InitUi(rex::ui::IUISystem& ui) {
  g_ui = &ui;
  const std::filesystem::path font = FindFont();
  if (!font.empty()) {
    g_panel_font = ui.GetFonts().AddFontFromFileTTF(font.string().c_str(), 24.0f);
  }
  REXLOG_INFO("eatlead_glyphs: panel font {}", g_panel_font ? font.string() : "(default)");
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  g_memory = &title.GetGuestMemory();
  g_view.emplace(g_memory->GetView());
  g_original = ReadOriginal(title.GetFileSystem());
  const std::filesystem::path font = FindFont();
  if (!font.empty()) {
    g_font_ttf = ReadHostFile(font);
    if (!Font(g_font_ttf).IsTrueType()) {
      REXLOG_WARN("eatlead_glyphs: {} is not a usable TrueType font", font.string());
      g_font_ttf.clear();
    }
  }
  REXLOG_INFO("eatlead_glyphs: key label font {}",
              g_font_ttf.empty() ? std::string("built-in pixel font") : font.string());
  g_original_shared = std::make_shared<const std::vector<uint8_t>>(g_original);
  g_ready = !g_original.empty();
  return {};
}

void Tick() {
  if (!g_ready) {
    return;
  }
  ++g_frame;
  const bool want = kbm::Settings().prompt_icons.Get() && kbm::PromptsWantKbm();
  UpdatePanel(want);

  // Keep a keyboard and mouse sheet built for the current bindings (checked twice a second).
  if (g_frame % 30 == 1) {
    const GlyphSet glyphs = kbm::CurrentGlyphSet();
    if (!g_requested_valid || glyphs != g_requested) {
      g_requested = glyphs;
      g_requested_valid = true;
    }
    GlyphSet built_for{};
    if (!BuiltTexture(&built_for) || built_for != g_requested) {
      StartBuild(g_requested);
    }
  }
  const auto kbm_texture = BuiltTexture(nullptr);

  // Find the copies: continuously until one is found, then a fresh pass every ~10 s so a texture
  // that a level load re-created somewhere else is picked up too.
  if (!g_scanning && ++g_frames_since_pass >= kRescanFrames) {
    g_scanning = true;
  }
  // Nothing to look for while prompts stay on the pad and nothing of ours is in memory.
  const bool any_written = std::ranges::any_of(g_copies, [](const Copy& c) { return c.written != nullptr; });
  if ((want || any_written) && (g_scanning || g_copies.empty())) {
    g_scanning = true;
    ScanStep(kbm_texture);
  }

  if (want != g_last_want || g_frame % kVerifyFrames == 0) {
    if (want && kbm_texture) {
      Apply(kbm_texture);
    } else if (!want) {
      Apply(g_original_shared);
    }
    if (want != g_last_want) {
      REXLOG_INFO("eatlead_glyphs: prompts show {} ({} copies)",
                  want ? "keyboard and mouse" : "the pad", g_copies.size());
    }
    g_last_want = want;
  }
}

}  // namespace eatlead::glyphs

using namespace eatlead::glyphs;

// gcDoUIShowDialog::Execute / gcDoUIHideDialog::Execute: notice the Controller Layout screen.
REX_HOOK_RAW(sub_82259630) {
  if (IsLayoutOp(ctx, base, ctx.r3.u32, "show")) {
    g_layout_shown.store(true);
  }
  __imp__sub_82259630(ctx, base);
}

REX_HOOK_RAW(sub_82259258) {
  if (IsLayoutOp(ctx, base, ctx.r3.u32, "hide")) {
    g_layout_shown.store(false);
  }
  __imp__sub_82259258(ctx, base);
}
