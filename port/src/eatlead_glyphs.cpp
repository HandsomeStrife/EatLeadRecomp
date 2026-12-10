// eatlead - keyboard and mouse button prompts at run time. See eatlead_glyphs.h and notes/kbm.md 7.
//
// The game's button sprite sheet (UI_Buttons_X360) is a texture in guest physical memory. The port
// finds it through the game's own asset table: the texture object "ui_x360buttons" holds the
// texture's fetch constant (address, size, format), which the game hands to the GPU when it draws
// a prompt. The port takes the game's sheet from memory once, draws its keyboard and mouse sheet at
// twice the size into guest physical memory of its own, and while keyboard and mouse are in use
// points that fetch constant at it; for the pad it puts the game's words back. The game's texture
// is never written. The fetch constant is only ever changed when it holds exactly the game's words
// or exactly the port's, and it is read again every second, so a reload of the object is followed.
// Writes go through GuestMemory, so the GPU's write watch sees a redrawn sheet.

#include "eatlead_glyphs.h"

#include "eatlead_dialog_ops.h"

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

#include "eatlead_frame_capture.h"
#include "eatlead_glyph_sheet.h"
#include "eatlead_kbm.h"
#include "eatlead_kbm_logic.h"
#include "eatlead_pad.h"

namespace eatlead::glyphs {

namespace {

constexpr char kSheetName[] = "ui_x360buttons";  // the texture object's name
constexpr u32 kAssetTable = 0x82420300;           // u32[0x10000]: index = id & 0xFFFF (0x8209E068)
constexpr u32 kAssetCount = 0x10000;
constexpr u32 kAssetNameOffset = 8;               // the object's name, inline
constexpr u32 kAssetSearchBytes = 0x400;          // where to look for the fetch constant
constexpr u32 kFetchBytes = 24;
constexpr int kLookupFrames = 60;                 // find the fetch constant again once a second
constexpr int kVerifyFrames = 15;

rex::kernel::GuestMemory* g_memory = nullptr;
std::optional<rex::kernel::MemoryView> g_view;
std::vector<uint8_t> g_font_ttf;
bool g_ready = false;

// The game's sheet, from memory, and the fetch constant that showed it.
std::shared_ptr<const std::vector<uint8_t>> g_original;
FetchWords g_game_words{};

// The port's texture: guest physical memory, allocated once and kept (the fetch constant may point
// at it), and what was last written there.
u32 g_texture = 0;
bool g_alloc_failed = false;
std::shared_ptr<const std::vector<uint8_t>> g_texture_holds;

// The keyboard and mouse texture, built off the game thread.
std::mutex g_build_mutex;
std::shared_ptr<const std::vector<uint8_t>> g_kbm_texture;
GlyphSet g_built_for{};
const std::vector<uint8_t>* g_built_from = nullptr;
bool g_building = false;

// Game thread state.
std::optional<u32> g_header;  // guest address of the sheet's fetch constant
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

std::optional<FetchWords> ReadFetch(u32 address) {
  const std::span<const uint8_t> bytes = Readable(address, kFetchBytes);
  if (bytes.size() != kFetchBytes) {
    return std::nullopt;
  }
  FetchWords w;
  for (size_t i = 0; i < w.size(); ++i) {
    w[i] = Be32(bytes.data() + i * 4);
  }
  return w;
}

bool WriteFetch(u32 address, const FetchWords& w) {
  std::array<std::byte, kFetchBytes> bytes;
  for (size_t i = 0; i < w.size(); ++i) {
    const u32 be = __builtin_bswap32(w[i]);
    std::memcpy(bytes.data() + i * 4, &be, 4);
  }
  return static_cast<bool>(g_memory->CopyTo(address, bytes));
}

FetchWords OurFetch() {
  return g_texture ? HiResFetch(g_game_words, g_texture & 0x1FFFFFFFu) : FetchWords{};
}

// The fetch constant in the sheet's asset object (the game's or ours), or 0.
u32 HeaderIn(u32 object) {
  const uint8_t* p = g_view->TryTranslateVirtual<const uint8_t*>(object);
  if (!p || !g_view->TryTranslateVirtual<const uint8_t*>(object + kAssetSearchBytes - 1)) {
    return 0;
  }
  const char* name = reinterpret_cast<const char*>(p + kAssetNameOffset);
  if (strnlen(name, sizeof(kSheetName)) != sizeof(kSheetName) - 1 ||
      std::memcmp(name, kSheetName, sizeof(kSheetName) - 1) != 0) {
    return 0;
  }
  const FetchWords ours = OurFetch();
  for (u32 off = 0; off + kFetchBytes <= kAssetSearchBytes; off += 4) {
    FetchWords w;
    for (size_t i = 0; i < w.size(); ++i) {
      w[i] = Be32(p + off + i * 4);
    }
    if (IsGameSheetFetch(w) || (ours != FetchWords{} && w == ours)) {
      return object + off;
    }
  }
  return 0;
}

// Where the sheet's fetch constant is now, through the asset table; 0 while it is not loaded.
u32 LocateHeader() {
  const uint8_t* table = g_view->TryTranslateVirtual<const uint8_t*>(kAssetTable);
  if (!table || !g_view->TryTranslateVirtual<const uint8_t*>(kAssetTable + kAssetCount * 4 - 1)) {
    return 0;
  }
  if (g_asset_index) {
    if (const u32 header = HeaderIn(Be32(table + *g_asset_index * 4))) {
      return header;
    }
    g_asset_index.reset();
  }
  for (u32 i = 0; i < kAssetCount; ++i) {
    const u32 object = Be32(table + i * 4);
    if (object == 0) {
      continue;
    }
    if (const u32 header = HeaderIn(object)) {
      g_asset_index = i;
      return header;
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

std::string Describe(const GlyphSet& glyphs) {
  static constexpr const char* kNames[] = {"A",  "X",  "B",  "Y",  "BACK", "START", "LS",
                                           "RS", "LB", "RB", "RT", "LT",   "RIGHT", "LEFT",
                                           "DOWN", "UP", "L3", "R3", "LEFT/RIGHT", "UP/DOWN"};
  static_assert(std::size(kNames) == static_cast<size_t>(Sprite::kCount));
  std::string text;
  for (size_t i = 0; i < glyphs.size(); ++i) {
    const Glyph& g = glyphs[i];
    std::string what;
    switch (g.kind) {
      case Glyph::Kind::kKeep: what = "pad"; break;
      case Glyph::Kind::kKey: what = g.labels[0]; break;
      case Glyph::Kind::kMouse: what = std::format("mouse{}", g.mouse_button); break;
      case Glyph::Kind::kWheel: what = g.wheel_sign > 0 ? "wheel+" : "wheel-"; break;
      case Glyph::Kind::kTwoKeys: what = g.labels[0] + "+" + g.labels[1]; break;
      case Glyph::Kind::kMoveKeys: what = g.labels[0] + g.labels[1] + g.labels[2] + g.labels[3]; break;
      case Glyph::Kind::kMouseMove: what = "mousemove"; break;
    }
    text += std::format("{}{}={}", text.empty() ? "" : " ", kNames[i], what);
  }
  return text;
}

// Debug: the texture as the GPU gets it, decoded again and laid over grey, to <folder>/prompts-N.png.
void DumpSheet(const std::filesystem::path& folder, const std::vector<uint8_t>& texture) {
  static std::atomic<int> s_count{0};
  const Image sheet = DecodeHiResBaseLevel(texture);
  capture::Frame frame{static_cast<uint32_t>(sheet.width), static_cast<uint32_t>(sheet.height), 0,
                       false, std::vector<uint8_t>(static_cast<size_t>(sheet.width) * sheet.height * 3)};
  for (size_t i = 0, n = static_cast<size_t>(sheet.width) * sheet.height; i < n; ++i) {
    const uint8_t* p = &sheet.rgba[i * 4];
    for (int c = 0; c < 3; ++c) {
      frame.rgb[i * 3 + c] = static_cast<uint8_t>((p[c] * p[3] + 80 * (255 - p[3]) + 127) / 255);
    }
  }
  std::error_code ec;
  std::filesystem::create_directories(folder, ec);
  const auto path = folder / std::format("prompts-{}.png", ++s_count);
  if (capture::WritePng(path, frame)) {
    REXLOG_INFO("eatlead_glyphs: wrote {}", path.string());
  }
}

void StartBuild(const GlyphSet& glyphs, std::shared_ptr<const std::vector<uint8_t>> original) {
  {
    std::lock_guard lock(g_build_mutex);
    if (g_building) {
      return;  // the next check after it finishes starts another
    }
    g_building = true;
  }
  if (kbm::Settings().debug_log.Get()) {
    REXLOG_INFO("eatlead_glyphs: drawing the keyboard and mouse sheet: {}", Describe(glyphs));
  }
  // Pure CPU work on its own thread: no guest memory, so nothing to stop at exit.
  std::thread([glyphs, original = std::move(original), ttf = g_font_ttf,
               dump = kbm::Settings().debug_dump_prompts.Get()] {
    const Font font = ttf.empty() ? Font() : Font(ttf);
    const Image sheet = BuildSheet(DecodeBaseLevel(*original), glyphs, font, kHiResScale);
    auto texture = std::make_shared<const std::vector<uint8_t>>(EncodeHiResTexture(sheet));
    if (!dump.empty()) {
      DumpSheet(dump, *texture);
    }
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
  return stale ? nullptr : texture;
}

// Our texture memory holds `texture`. False when there is none to hold it.
bool Upload(const std::shared_ptr<const std::vector<uint8_t>>& texture) {
  if (!g_texture && !g_alloc_failed) {
    auto address = g_memory->Allocate(kHiResTextureBytes, 0x10000,
                                      rex::kernel::GuestProtect::kReadWrite,
                                      rex::kernel::GuestHeap::kPhysical);
    if (!address) {
      REXLOG_WARN("eatlead_glyphs: cannot allocate the keyboard and mouse sheet: {}",
                  address.error().message);
      g_alloc_failed = true;
      return false;
    }
    g_texture = *address;
    REXLOG_INFO("eatlead_glyphs: keyboard and mouse sheet ({}x{}) at {:08X}", kHiResSize,
                kHiResSize, g_texture);
  }
  if (!g_texture) {
    return false;
  }
  if (g_texture_holds != texture) {
    if (!g_memory->CopyTo(g_texture, std::as_bytes(std::span(*texture)))) {
      REXLOG_WARN("eatlead_glyphs: cannot write the keyboard and mouse sheet");
      return false;
    }
    g_texture_holds = texture;
  }
  return true;
}

// Finds the sheet's fetch constant; takes the game's sheet the first time (and again when the
// game's words change, a reload).
void Track() {
  const u32 header = LocateHeader();
  if (g_header && *g_header != header) {
    REXLOG_INFO("eatlead_glyphs: the button sheet moved from {:08X} to {:08X}", *g_header, header);
  }
  if (header == 0) {
    g_header.reset();
    if (!g_logged_missing) {
      g_logged_missing = true;
      REXLOG_INFO("eatlead_glyphs: the button sheet is not loaded yet");
    }
    return;
  }
  const std::optional<FetchWords> words = ReadFetch(header);
  if (!words) {
    g_header.reset();
    return;
  }
  if (IsGameSheetFetch(*words) && (*words != g_game_words || !g_original)) {
    const u32 base = (*words)[1] & 0xFFFFF000u;
    const std::span<const uint8_t> texture = Readable(base, kTextureBytes);
    std::vector<uint8_t> copy(texture.begin(), texture.end());
    if (copy.size() != kTextureBytes || !LooksLikeTheSheet(copy)) {
      REXLOG_WARN("eatlead_glyphs: the texture at {:08X} does not look like the button sheet", base);
      g_header.reset();
      return;
    }
    g_game_words = *words;
    g_original = std::make_shared<const std::vector<uint8_t>>(std::move(copy));
  }
  if (g_header != header) {
    g_header = header;
    REXLOG_INFO("eatlead_glyphs: button sheet at {:08X}, fetch constant at {:08X} (asset {:04X})",
                g_game_words[1] & 0xFFFFF000u, header, g_asset_index.value_or(0));
  }
}

// Points the fetch constant at our sheet (want) or the game's; only over one of the two.
void Apply(bool want, const std::shared_ptr<const std::vector<uint8_t>>& kbm_texture) {
  if (!g_header) {
    return;
  }
  const std::optional<FetchWords> current = ReadFetch(*g_header);
  const FetchWords ours = OurFetch();
  const Header state = current ? ClassifyHeader(*current, g_game_words, ours) : Header::kOther;
  if (state == Header::kOther) {
    REXLOG_INFO("eatlead_glyphs: the fetch constant at {:08X} no longer holds the sheet", *g_header);
    g_header.reset();
    return;
  }
  const bool to_ours = want && kbm_texture && Upload(kbm_texture) && state == Header::kGame;
  const bool to_game = !want && state == Header::kOurs;
  if (!to_ours && !to_game) {
    return;
  }
  if (!WriteFetch(*g_header, to_ours ? OurFetch() : g_game_words)) {
    REXLOG_WARN("eatlead_glyphs: cannot write the fetch constant at {:08X}", *g_header);
    g_header.reset();
    return;
  }
  if (kbm::Settings().debug_log.Get()) {
    REXLOG_INFO("eatlead_glyphs: fetch constant at {:08X} now shows {}", *g_header,
                to_ours ? "the keyboard and mouse sheet" : "the game's sheet");
  }
}

// ---------------------------------------------------------------------------------------------
// The Controller Layout screen: a keyboard and mouse controls panel over the pad picture.

std::atomic<bool> g_layout_shown{false};
// The title screen ("Press START", DG_Splash) was the last dialog shown.
std::atomic<bool> g_splash_shown{false};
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
enum class Dialog : u8 { kOther, kLayout, kSplash };
struct OpEntry {
  std::array<u8, kOpKeyBytes> bytes;
  Dialog dialog;
};
std::unordered_map<u32, OpEntry> g_op_dialog;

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

Dialog DialogOf(PPCContext& ctx, u8* base, u32 op, const char* what) {
  {
    std::lock_guard lock(g_op_mutex);
    if (const auto it = g_op_dialog.find(op);
        it != g_op_dialog.end() && it->second.bytes == OpBytes(base, op)) {
      return it->second.dialog;
    }
  }
  const std::string text = PrintOp(ctx, base, op);
  const Dialog dialog = text.find("ControllerLayout") != std::string::npos ? Dialog::kLayout
                        : kbm::ShowsTitleSplash(text)                       ? Dialog::kSplash
                                                                           : Dialog::kOther;
  if (kbm::Settings().debug_log.Get() || dialog != Dialog::kOther) {
    REXLOG_INFO("eatlead_glyphs: {} op {:08X} '{}'", what, op, text);
  }
  std::lock_guard lock(g_op_mutex);
  g_op_dialog.insert_or_assign(op, OpEntry{OpBytes(base, op), dialog});
  return dialog;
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

namespace {

// Dialog ops (eatlead_dialog_ops): notice the Controller Layout screen and the title screen.
// Showing the layout opens the panel; showing anything else closes it.
bool OnDialogOp(dialog_ops::Kind kind, u32 op, PPCContext& ctx, u8* base) {
  if (kind == dialog_ops::Kind::kShow) {
    const Dialog dialog = DialogOf(ctx, base, op, "show");
    g_layout_shown.store(dialog == Dialog::kLayout);
    g_splash_shown.store(dialog == Dialog::kSplash);
  } else if (DialogOf(ctx, base, op, "hide") == Dialog::kLayout) {
    g_layout_shown.store(false);
  }
  return false;
}

}  // namespace

bool SplashShown() {
  return g_splash_shown.load();
}

rex::Result<void> OnTitleLaunch(rex::kernel::TitleRuntime& title) {
  dialog_ops::AddListener(OnDialogOp);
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

  // Nothing to do while prompts stay on the pad and the game's sheet is showing.
  if (!want && !changed && g_frame % kLookupFrames != 0) {
    g_last_want = want;
    return;
  }
  if (changed || g_frame % kLookupFrames == 0) {
    Track();
  }
  std::shared_ptr<const std::vector<uint8_t>> kbm_texture;
  if (want && g_original) {
    kbm_texture = CurrentKbmTexture(kbm::CurrentGlyphSet());
  }
  const bool new_sheet = want && kbm_texture && kbm_texture != g_texture_holds;
  if (g_header && (changed || g_frame % kVerifyFrames == 0 || new_sheet)) {
    Apply(want, kbm_texture);
  }
  if (changed) {
    REXLOG_INFO("eatlead_glyphs: prompts show {}{}", want ? "keyboard and mouse" : "the pad",
                g_header ? "" : " (sheet not found yet)");
  }
  g_last_want = want;
}

}  // namespace eatlead::glyphs

using namespace eatlead::glyphs;

