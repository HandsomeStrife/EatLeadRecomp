// eatlead - keyboard and mouse button prompts at run time. See eatlead_glyphs.h and notes/kbm.md 7.
//
// The game's button sprite sheet (UI_Buttons_X360) is a texture in guest physical memory. The port
// finds it through the game's own asset table (the texture object "ui_x360buttons" and the texture
// fetch constant inside it, which gives the texture's address, size and format), takes the original
// from memory the first time it sees it, and keeps the texture holding the keyboard and mouse sheet
// while those are in use, the original otherwise. The fetch constant is read again every second, so
// a level load that moves or re-uploads the texture is followed. It only ever writes over memory
// that holds exactly the game's sheet or exactly what it last wrote there. Writes go through
// GuestMemory, so the GPU's write watch sees them and re-uploads the texture.

#include "eatlead_glyphs.h"

#include "generated/default/eatlead_funcs.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdlib>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <format>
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

#include <rex/kernel/guest_memory.h>
#include <rex/kernel/memory_view.h>
#include <rex/kernel/title_runtime.h>
#include <rex/logging/log_category.h>
#include <rex/ppc/hook.h>
#include <rex/ppc/recompiled_code.h>
#include <rex/ui/ui_system.h>

#include "eatlead_glyph_sheet.h"
#include "eatlead_kbm.h"
#include "eatlead_pad.h"

namespace eatlead::glyphs {

namespace {

constexpr char kSheetName[] = "ui_x360buttons";  // the texture object's name
constexpr u32 kAssetTable = 0x82420300;           // u32[0x10000]: index = id & 0xFFFF (0x8209E068)
constexpr u32 kAssetCount = 0x10000;
constexpr u32 kAssetNameOffset = 8;               // the object's name, inline
constexpr u32 kAssetSearchBytes = 0x400;          // where to look for the fetch constant
constexpr int kLookupFrames = 60;                 // read the fetch constant again once a second
constexpr int kVerifyFrames = 15;

struct Copy {
  u32 address = 0;
  std::shared_ptr<const std::vector<uint8_t>> written;  // what the port last wrote, or null
};

rex::kernel::GuestMemory* g_memory = nullptr;
std::optional<rex::kernel::MemoryView> g_view;
std::shared_ptr<const std::vector<uint8_t>> g_original;  // the game's sheet, from memory
std::vector<uint8_t> g_font_ttf;
bool g_ready = false;

// The keyboard and mouse texture, built off the game thread.
std::mutex g_build_mutex;
std::shared_ptr<const std::vector<uint8_t>> g_kbm_texture;
GlyphSet g_built_for{};
const std::vector<uint8_t>* g_built_from = nullptr;
bool g_building = false;

// Game thread state.
std::optional<Copy> g_copy;
std::optional<u32> g_asset_index;
int g_frame = 0;
bool g_last_want = false;
bool g_logged_missing = false;

u32 Be32(const uint8_t* p) {
  return (u32(p[0]) << 24) | (u32(p[1]) << 16) | (u32(p[2]) << 8) | p[3];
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

// The texture address from the sheet's asset object, or 0. A texture fetch constant: dword 0 type 2
// (texture) and tiled, dword 1 format 6 (8:8:8:8) and the base address, dword 2 256 x 256.
u32 SheetAddressIn(u32 object) {
  const uint8_t* p = g_view->TryTranslateVirtual<const uint8_t*>(object);
  if (!p || !g_view->TryTranslateVirtual<const uint8_t*>(object + kAssetSearchBytes - 1)) {
    return 0;
  }
  const char* name = reinterpret_cast<const char*>(p + kAssetNameOffset);
  if (strnlen(name, sizeof(kSheetName)) != sizeof(kSheetName) - 1 ||
      std::memcmp(name, kSheetName, sizeof(kSheetName) - 1) != 0) {
    return 0;
  }
  for (u32 off = 0; off + 12 <= kAssetSearchBytes; off += 4) {
    const u32 w0 = Be32(p + off), w1 = Be32(p + off + 4), w2 = Be32(p + off + 8);
    const bool texture = (w0 & 3) == 2 && (w0 >> 31) == 1 && (w1 & 0x3F) == 6;
    const bool size = (w2 & 0x1FFF) == kSheetSize - 1 && ((w2 >> 13) & 0x1FFF) == kSheetSize - 1;
    if (texture && size && (w1 & 0xFFFFF000u) != 0) {
      return w1 & 0xFFFFF000u;
    }
  }
  return 0;
}

// Where the sheet texture is now, through the asset table; 0 while it is not loaded.
u32 LocateSheet() {
  const uint8_t* table = g_view->TryTranslateVirtual<const uint8_t*>(kAssetTable);
  if (!table || !g_view->TryTranslateVirtual<const uint8_t*>(kAssetTable + kAssetCount * 4 - 1)) {
    return 0;
  }
  if (g_asset_index) {
    if (const u32 address = SheetAddressIn(Be32(table + *g_asset_index * 4))) {
      return address;
    }
    g_asset_index.reset();
  }
  for (u32 i = 0; i < kAssetCount; ++i) {
    const u32 object = Be32(table + i * 4);
    if (object == 0) {
      continue;
    }
    if (const u32 address = SheetAddressIn(object)) {
      g_asset_index = i;
      return address;
    }
  }
  return 0;
}

bool LooksLikeTheSheet(std::span<const uint8_t> texture) {
  // The A button is opaque in the middle, the bottom right corner is empty.
  const Image sheet = DecodeBaseLevel(texture);
  auto alpha = [&](int x, int y) { return sheet.rgba[(y * kSheetSize + x) * 4 + 3]; };
  return alpha(23, 22) > 200 && alpha(250, 250) == 0;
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

void StartBuild(const GlyphSet& glyphs, std::shared_ptr<const std::vector<uint8_t>> original) {
  {
    std::lock_guard lock(g_build_mutex);
    if (g_building) {
      return;  // the next check after it finishes starts another
    }
    g_building = true;
  }
  // Pure CPU work on its own thread: no guest memory, so nothing to stop at exit.
  std::thread([glyphs, original = std::move(original), ttf = g_font_ttf] {
    const Font font = ttf.empty() ? Font() : Font(ttf);
    const Image sheet = BuildSheet(DecodeBaseLevel(*original), glyphs, font);
    auto texture = std::make_shared<const std::vector<uint8_t>>(EncodeTexture(sheet, *original));
    std::lock_guard lock(g_build_mutex);
    g_kbm_texture = std::move(texture);
    g_built_for = glyphs;
    g_built_from = original.get();
    g_building = false;
  }).detach();
}

// The built sheet when it matches the bindings and the original, else null (and a build starts).
std::shared_ptr<const std::vector<uint8_t>> CurrentKbmTexture(const GlyphSet& glyphs) {
  bool stale = false;
  std::shared_ptr<const std::vector<uint8_t>> texture;
  {
    std::lock_guard lock(g_build_mutex);
    stale = !g_kbm_texture || g_built_for != glyphs || g_built_from != g_original.get();
    texture = g_kbm_texture;
  }
  if (stale) {
    StartBuild(glyphs, g_original);
  }
  return texture;
}

// Right before a write: the first and last 4 KB still hold what the full compare found.
bool StillHolds(const Copy& copy, Content content) {
  const std::vector<uint8_t>* expected =
      content == Content::kOriginal ? g_original.get() : copy.written.get();
  if (!expected) {
    return false;
  }
  constexpr u32 kEdge = 0x1000;
  const std::span<const uint8_t> head = Readable(copy.address, kEdge);
  const std::span<const uint8_t> tail = Readable(copy.address + kReplacedBytes - kEdge, kEdge);
  return head.size() == kEdge && tail.size() == kEdge &&
         std::memcmp(head.data(), expected->data(), kEdge) == 0 &&
         std::memcmp(tail.data(), expected->data() + kReplacedBytes - kEdge, kEdge) == 0;
}

// Keeps the texture holding `desired`; forgets it when it no longer holds the sheet.
void Apply(const std::shared_ptr<const std::vector<uint8_t>>& desired) {
  if (!g_copy || !desired) {
    return;
  }
  Copy& copy = *g_copy;
  const std::span<const uint8_t> current = Readable(copy.address, kReplacedBytes);
  const Content content =
      current.empty() ? Content::kOther
                      : Classify(current, *g_original,
                                 copy.written ? std::span<const uint8_t>(*copy.written)
                                              : std::span<const uint8_t>());
  if (content == Content::kOther) {
    REXLOG_INFO("eatlead_glyphs: the button sheet at {:08X} no longer holds the sheet", copy.address);
    g_copy.reset();
    return;
  }
  if (!ShouldWrite(content, current, *desired)) {
    return;
  }
  if (!StillHolds(copy, content)) {
    REXLOG_INFO("eatlead_glyphs: the button sheet at {:08X} changed under us", copy.address);
    g_copy.reset();
    return;
  }
  auto written =
      g_memory->CopyTo(copy.address, std::as_bytes(std::span(desired->data(), kReplacedBytes)));
  if (!written) {
    REXLOG_WARN("eatlead_glyphs: cannot write the sheet at {:08X}: {}", copy.address,
                written.error().message);
    g_copy.reset();
    return;
  }
  copy.written = desired;
}

// Follows the texture through the asset table; takes the original the first time.
void Track(const std::shared_ptr<const std::vector<uint8_t>>& kbm) {
  const u32 address = LocateSheet();
  if (g_copy && g_copy->address == address) {
    return;
  }
  if (g_copy) {
    REXLOG_INFO("eatlead_glyphs: the button sheet moved from {:08X} to {:08X}", g_copy->address,
                address);
    g_copy.reset();
  }
  if (address == 0) {
    if (!g_logged_missing) {
      g_logged_missing = true;
      REXLOG_INFO("eatlead_glyphs: the button sheet is not loaded yet");
    }
    return;
  }
  const std::span<const uint8_t> current = Readable(address, kTextureBytes);
  if (current.empty()) {
    return;
  }
  Copy copy{address, nullptr};
  if (kbm && Classify(current, g_original ? *g_original : std::vector<uint8_t>(), *kbm) ==
                 Content::kWritten) {
    copy.written = kbm;  // ours from before (the address changed back)
  } else if (!g_original || Classify(current, *g_original, {}) != Content::kOriginal) {
    // The game's sheet, first seen (or reloaded with other bytes): it becomes the original.
    std::vector<uint8_t> texture(current.begin(), current.end());
    if (!LooksLikeTheSheet(texture)) {
      REXLOG_WARN("eatlead_glyphs: the texture at {:08X} does not look like the button sheet",
                  address);
      return;
    }
    g_original = std::make_shared<const std::vector<uint8_t>>(std::move(texture));
  }
  g_copy = copy;
  REXLOG_INFO("eatlead_glyphs: button sheet at {:08X} (asset {:04X})", address,
              g_asset_index.value_or(0));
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
    if (!logged_) {
      logged_ = true;
      REXLOG_INFO("eatlead_glyphs: keyboard and mouse controls panel shown");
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

 private:
  bool logged_ = false;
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

// The game's Hide ops do not name their dialog ("<Initiator>.Hide("), so the Controller Layout screen
// counts as closed on the inputs that leave it (B, BACK, START, as the game sees them after the
// keyboard is merged in) or when another dialog is shown.
uint16_t g_previous_buttons = 0;  // polling thread

void LayoutPadFilter(uint32_t user, pad::Gamepad& pad, bool& connected) {
  if (user != 0 || !connected) {
    return;
  }
  constexpr uint16_t kLeave = 0x2000 /* B */ | 0x0020 /* BACK */ | 0x0010 /* START */;
  const uint16_t pressed = static_cast<uint16_t>(pad.buttons & ~g_previous_buttons);
  g_previous_buttons = pad.buttons;
  if ((pressed & kLeave) && g_layout_shown.exchange(false)) {
    REXLOG_INFO("eatlead_glyphs: Controller Layout left (button {:04X})", pressed & kLeave);
  }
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
  // After the keyboard and mouse filter (added in OnInit), so Esc / Backspace count as START / BACK.
  pad::AddFilter(LayoutPadFilter);
  g_memory = &title.GetGuestMemory();
  g_view.emplace(g_memory->GetView());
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
  g_ready = true;
  return {};
}

void Tick() {
  if (!g_ready) {
    return;
  }
  ++g_frame;
  const bool want = kbm::Settings().prompt_icons.Get() && kbm::PromptsWantKbm();
  UpdatePanel(want);
  const bool changed = want != g_last_want;

  // Nothing to do while prompts stay on the pad and nothing of ours is in memory.
  if (!want && !(g_copy && g_copy->written)) {
    g_last_want = want;
    return;
  }
  std::shared_ptr<const std::vector<uint8_t>> kbm_texture;
  if (g_original) {
    kbm_texture = CurrentKbmTexture(kbm::CurrentGlyphSet());
  }
  if (changed || g_frame % kLookupFrames == 0 || !g_copy) {
    if (changed || g_frame % kLookupFrames == 0) {
      Track(kbm_texture);
    }
  }
  if (g_copy && (changed || g_frame % kVerifyFrames == 0)) {
    Apply(want ? kbm_texture : g_original);
  }
  if (changed) {
    REXLOG_INFO("eatlead_glyphs: prompts show {}{}", want ? "keyboard and mouse" : "the pad",
                g_copy ? "" : " (sheet not found yet)");
  }
  g_last_want = want;
}

}  // namespace eatlead::glyphs

using namespace eatlead::glyphs;

// gcDoUIShowDialog::Execute / gcDoUIHideDialog::Execute: notice the Controller Layout screen.
REX_HOOK_RAW(sub_82259630) {
  // Showing the layout opens the panel; showing anything else closes it.
  g_layout_shown.store(IsLayoutOp(ctx, base, ctx.r3.u32, "show"));
  __imp__sub_82259630(ctx, base);
}

REX_HOOK_RAW(sub_82259258) {
  if (IsLayoutOp(ctx, base, ctx.r3.u32, "hide")) {
    g_layout_shown.store(false);
  }
  __imp__sub_82259258(ctx, base);
}
