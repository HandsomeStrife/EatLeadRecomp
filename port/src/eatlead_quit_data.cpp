// eatlead - builds the patched menu data behind "Quit Game" / "Quit to Desktop".
//
// Vicious Engine data files (.map/.gam/.loc) are a stream of blocks: BBBBBBBB <absolute end>
// <version> ... BEBEBEBE at <end>. Inserting or removing bytes means moving every block end at or
// past the edit. Edits are checked against the exact retail bytes first; on any mismatch nothing is
// served and the menus stay retail. See notes/menu-quit.md.

#include "eatlead_quit_data.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <format>
#include <optional>
#include <tuple>
#include <fstream>
#include <span>
#include <sstream>
#include <string_view>
#include <vector>

#include <rex/filesystem/file_system.h>
#include <rex/logging/log_category.h>

namespace eatlead::quit::data {

namespace {

using Bytes = std::vector<u8>;

constexpr u32 kBegin = 0xBBBBBBBB;
constexpr u32 kEnd = 0xBEBEBEBE;
// Bump when any patch below changes, so cached copies are rebuilt.
constexpr char kPatchVersion[] = "eatlead-quit-8";

struct PatchError {
  std::string what;
};

u32 Get32(const Bytes& d, size_t o) {
  return (u32{d[o]} << 24) | (u32{d[o + 1]} << 16) | (u32{d[o + 2]} << 8) | d[o + 3];
}
void Put32(Bytes& d, size_t o, u32 v) {
  d[o] = static_cast<u8>(v >> 24);
  d[o + 1] = static_cast<u8>(v >> 16);
  d[o + 2] = static_cast<u8>(v >> 8);
  d[o + 3] = static_cast<u8>(v);
}
void Append32(Bytes& d, u32 v) {
  d.resize(d.size() + 4);
  Put32(d, d.size() - 4, v);
}
Bytes Hex(std::string_view hex) {
  Bytes out;
  for (size_t i = 0; i + 1 < hex.size(); i += 2) {
    out.push_back(static_cast<u8>(std::stoi(std::string(hex.substr(i, 2)), nullptr, 16)));
  }
  return out;
}
void Expect(bool ok, std::string_view what) {
  if (!ok) {
    throw PatchError{std::string(what)};
  }
}

size_t Find(const Bytes& d, std::span<const u8> needle, size_t lo, size_t hi) {
  hi = std::min(hi, d.size());
  if (needle.empty() || hi < lo + needle.size()) {
    return std::string_view::npos;
  }
  auto it = std::search(d.begin() + lo, d.begin() + hi, needle.begin(), needle.end());
  return it == d.begin() + hi ? std::string_view::npos : static_cast<size_t>(it - d.begin());
}

// Replaces the one occurrence of old_bytes in [lo, hi) with new_bytes (same length).
size_t ReplaceUnique(Bytes& d, size_t lo, size_t hi, const Bytes& old_bytes,
                     const Bytes& new_bytes, std::string_view what) {
  Expect(old_bytes.size() == new_bytes.size(), what);
  const size_t i = Find(d, old_bytes, lo, hi);
  Expect(i != std::string_view::npos, std::format("{}: retail bytes not found", what));
  Expect(Find(d, old_bytes, i + 1, hi) == std::string_view::npos,
         std::format("{}: retail bytes not unique", what));
  std::copy(new_bytes.begin(), new_bytes.end(), d.begin() + i);
  return i;
}

bool IsBlock(const Bytes& d, size_t i) {
  if (i + 12 > d.size() || Get32(d, i) != kBegin) {
    return false;
  }
  const u32 end = Get32(d, i + 4);
  return end > i && end + 4 <= d.size() && Get32(d, end) == kEnd;
}

std::vector<size_t> Blocks(const Bytes& d) {
  std::vector<size_t> out;
  for (size_t i = 0; i + 12 <= d.size(); ++i) {
    if (d[i] == 0xBB && IsBlock(d, i)) {
      out.push_back(i);
    }
  }
  return out;
}

void Insert(Bytes& d, size_t at, const Bytes& blob) {
  const u32 delta = static_cast<u32>(blob.size());
  for (size_t i : Blocks(d)) {
    const u32 end = Get32(d, i + 4);
    if (end >= at) {
      Put32(d, i + 4, end + delta);
    }
  }
  d.insert(d.begin() + at, blob.begin(), blob.end());
}

void Erase(Bytes& d, size_t at, size_t length) {
  for (size_t i : Blocks(d)) {
    if (i >= at && i < at + length) {
      continue;
    }
    const u32 end = Get32(d, i + 4);
    if (end >= at + length) {
      Put32(d, i + 4, end - static_cast<u32>(length));
    }
  }
  d.erase(d.begin() + at, d.begin() + at + length);
}

// Copies d[from, to) for placement at new_start, moving the block ends inside it.
Bytes Rebase(const Bytes& d, size_t from, size_t to, size_t new_start) {
  Bytes out(d.begin() + from, d.begin() + to);
  for (size_t i = 0; i + 12 <= out.size(); ++i) {
    if (Get32(out, i) != kBegin) {
      continue;
    }
    const u32 end = Get32(out, i + 4);
    if (end >= from && end + 4 <= to && Get32(d, end) == kEnd) {
      Put32(out, i + 4, static_cast<u32>(end - from + new_start));
    }
  }
  return out;
}

// A reference to string table entry (hash, index): type 0x11C, table GUID, table size, 0, hash, index.
Bytes StringRef(const Bytes& guid, u32 size, u16 hash, u16 index) {
  Bytes out;
  Append32(out, 0x11C);
  out.insert(out.end(), guid.begin(), guid.end());
  Append32(out, size);
  out.push_back(0);
  out.push_back(static_cast<u8>(hash >> 8));
  out.push_back(static_cast<u8>(hash));
  out.push_back(static_cast<u8>(index >> 8));
  out.push_back(static_cast<u8>(index));
  return out;
}

const Bytes kMainMenuTable = Hex("667525cbed84e60c");  // DG_MainMenu string table
const Bytes kPauseTable = Hex("4fc9e19d5578c81d");     // DG_Pause string table
const Bytes kOptionsDialog = Hex("d8953afaa872de3e");  // DG_Options
const Bytes kYesNoDialog = Hex("fde6d6727c8e6727");    // DG_YesNo
const Bytes kOptionsTable = Hex("d030f794d26f8d39");   // DG_Options string table

// New string table entries: (hash, index). The hashes only need to be unused in their table.
constexpr u16 kMainMenuLabelHash = 0x5171, kMainMenuLabelIndex = 12;
constexpr u16 kConfirmHash = 0x5173, kConfirmIndex = 13;  // in DG_MainMenu, used by both menus
constexpr u16 kPauseLabelHash = 0x5175, kPauseLabelIndex = 7;
constexpr u16 kSettingsLabelHash = 0x5177, kSettingsLabelIndex = 14;  // in DG_MainMenu

struct LanguageStrings {
  const char* folder;
  const char* main_menu_label;
  const char* pause_label;
  const char* confirm;  // the question both items ask (DG_YesNo shows one default text)
  const char* settings_label;  // "PC Settings" in the game's Options
};

// {nbsp} is the engine's own markup (the French tables use it).
constexpr std::array<LanguageStrings, 5> kStrings{{
    {"eng", "Quit Game", "Quit to Desktop",
     "Are you sure you want to quit to the desktop?  All unsaved data will be lost.", "PC Settings"},
    {"fre", "Quitter le jeu", "Quitter vers le bureau",
     "Voulez-vous vraiment quitter vers le bureau{nbsp}? Toute donnée non sauvegardée sera "
     "perdue.",
     "Paramètres PC"},
    {"ger", "Spiel beenden", "Spiel beenden",
     "Spiel wirklich beenden? Alle ungespeicherten Daten gehen verloren.", "PC-Einstellungen"},
    {"ita", "Esci dal gioco", "Esci al desktop",
     "Uscire dal gioco? Tutti i dati non salvati andranno perduti.", "Impostazioni PC"},
    {"spa", "Salir del juego", "Salir al escritorio",
     "¿Seguro que deseas salir al escritorio?  Se perderán los datos no guardados.",
     "Ajustes de PC"},
}};

std::u16string Utf16(std::string_view s) {
  std::u16string out;
  for (size_t i = 0; i < s.size();) {
    const u8 c = static_cast<u8>(s[i]);
    if (c < 0x80) {
      out.push_back(c);
      i += 1;
    } else if ((c & 0xE0) == 0xC0) {
      out.push_back(static_cast<char16_t>(((c & 0x1F) << 6) | (s[i + 1] & 0x3F)));
      i += 2;
    } else {
      out.push_back(static_cast<char16_t>(((c & 0x0F) << 12) | ((s[i + 1] & 0x3F) << 6) |
                                          (s[i + 2] & 0x3F)));
      i += 3;
    }
  }
  return out;
}

// One string table entry: type 0x87, then a block holding the character count n, n UTF-16BE
// characters (the text, then NULs), hash, index and 20 fixed bytes, padded so the block terminator
// sits on a 4-byte boundary. Extra NULs (counted, never drawn) make the entry a multiple of 8 bytes,
// so everything after it keeps its alignment. Placed at a 4-aligned position, block end absolute.
Bytes LocEntry(std::string_view text, u16 hash, u16 index, size_t at) {
  const std::u16string u = Utf16(text);
  size_t n = u.size() + 1;
  while ((2 * n) % 8) {
    ++n;
  }
  Bytes body;
  Append32(body, static_cast<u32>(n));
  for (size_t k = 0; k < n; ++k) {
    const char16_t c = k < u.size() ? u[k] : 0;
    body.push_back(static_cast<u8>(c >> 8));
    body.push_back(static_cast<u8>(c));
  }
  body.push_back(static_cast<u8>(hash >> 8));
  body.push_back(static_cast<u8>(hash));
  body.push_back(static_cast<u8>(index >> 8));
  body.push_back(static_cast<u8>(index));
  const Bytes tail = Hex("ffffffff00000000ffffffff0000000000000000");
  body.insert(body.end(), tail.begin(), tail.end());
  body.resize(body.size() + ((4 - body.size() % 4) % 4), 0);
  Bytes e;
  Append32(e, 0x87);
  Append32(e, kBegin);
  Append32(e, 0);
  Append32(e, 5);
  e.insert(e.end(), body.begin(), body.end());
  Append32(e, kEnd);
  Put32(e, 8, static_cast<u32>(at + e.size() - 4));
  Expect(e.size() % 8 == 0, "loc entry size");
  return e;
}

// Appends an entry to the string table with this GUID: after its last entry, before the table's
// trailing flag byte; bumps the entry count and the table's byte size in its header.
void AddLocEntry(Bytes& d, const Bytes& guid, std::string_view text, u16 hash, u16 index) {
  const size_t g = Find(d, guid, 0, d.size());
  Expect(g != std::string_view::npos && Find(d, guid, g + 1, d.size()) == std::string_view::npos,
         "string table header");
  const size_t block = Find(d, Bytes{0xBB, 0xBB, 0xBB, 0xBB}, g + 12, g + 20);
  Expect(block != std::string_view::npos && IsBlock(d, block), "string table block");
  const u32 table_end = Get32(d, block + 4);
  const size_t header = block + 12;
  Expect(IsBlock(d, header), "string table name block");
  const size_t count_at = Get32(d, header + 4) + 4;
  Expect(Get32(d, count_at) == index, "string table entry count");
  const size_t at = table_end - 4;
  Expect(Get32(d, at) == 0x01000000 || Get32(d, at) == 0, "string table trailing flag");
  const Bytes entry = LocEntry(text, hash, index, at);
  Insert(d, at, entry);
  Put32(d, count_at, index + 1);
  const size_t g2 = Find(d, guid, 0, d.size());
  Put32(d, g2 + 8, Get32(d, g2 + 8) + static_cast<u32>(entry.size()));
}

void PatchLoc(Bytes& d, const LanguageStrings& s) {
  AddLocEntry(d, kMainMenuTable, s.main_menu_label, kMainMenuLabelHash, kMainMenuLabelIndex);
  AddLocEntry(d, kMainMenuTable, s.confirm, kConfirmHash, kConfirmIndex);
  AddLocEntry(d, kPauseTable, s.pause_label, kPauseLabelHash, kPauseLabelIndex);
  AddLocEntry(d, kMainMenuTable, s.settings_label, kSettingsLabelHash, kSettingsLabelIndex);
}

// Menu items are template widgets. After the base fields each holds four navigation handles
// (left, right, up, down), two layout anchors (the items it is placed against), two u16 flags,
// then a u8 (5), the position (x offset, draw order, vertical gap below its anchor), rotation,
// scale, pivot and opacity. Handles are (salt << 16 | slot); slots index a per-dialog table sized
// by a count in the data, so a new item reuses the slot of a removed debug-only widget.
// "links" below are the 16 bytes up, down, anchor, anchor; they are unique within an item.
struct Layout {
  std::optional<float> x, order, gap, scale_y;
};

float GetF(const Bytes& d, size_t o) {
  const u32 bits = Get32(d, o);
  float f;
  std::memcpy(&f, &bits, 4);
  return f;
}
void PutF(Bytes& d, size_t o, float f) {
  u32 bits;
  std::memcpy(&bits, &f, 4);
  Put32(d, o, bits);
}

// Finds the item's links in [lo, hi), optionally replaces them, and edits its layout.
void EditItem(Bytes& d, size_t lo, size_t hi, const Bytes& links, const Bytes& new_links,
              const Layout& layout, std::string_view what) {
  const size_t at = ReplaceUnique(d, lo, hi, links, new_links.empty() ? links : new_links, what);
  const size_t l = at + 20;  // u8 5, x, order, gap, rotation (12), scale x, y, z, pivot, opacity
  Expect(d[l] == 5 && GetF(d, l + 25) == 1.0f && GetF(d, l + 29) == 1.0f,
         std::format("{}: layout", what));
  if (layout.x) PutF(d, l + 1, *layout.x);
  if (layout.order) PutF(d, l + 5, *layout.order);
  if (layout.gap) PutF(d, l + 9, *layout.gap);
  if (layout.scale_y) PutF(d, l + 29, *layout.scale_y);
}

struct ItemClone {
  size_t start, end;   // source item: type id .. block terminator + 4
  size_t insert_at;    // destination: a child list position (before the next child's type id)
  const char* old_name;
  const char* new_name;
  u32 old_handle, new_handle;
  Bytes old_links, new_links;
  Bytes old_label, new_label;  // string refs
  Layout layout;
  bool retarget_options = true;  // ShowDialog(DG_Options) -> DG_YesNo
};

Bytes DialogRef(const Bytes& guid, u32 size) {
  Bytes out{0, 0, 0, 0x81};
  out.insert(out.end(), guid.begin(), guid.end());
  Append32(out, size);
  return out;
}

// Copies the item (block ends relative to the copy; place it with Rebase): renamed, re-linked, relabelled, laid out, and with
// its ShowDialog retargeted from DG_Options to DG_YesNo (no nested handlers: the answer is read in
// eatlead_quit.cpp). Returns the copy and the offset of its ShowDialog record inside it.
std::pair<Bytes, size_t> CloneItem(const Bytes& d, const ItemClone& c) {
  Bytes item = Rebase(d, c.start, c.end, 0);  // block ends relative until it is placed
  Expect(Get32(item, 0) == 0x6111CCDB, std::format("{}: not a template widget", c.old_name));
  Bytes old_name{0, 0, 0, 0x24};
  old_name.insert(old_name.end(), c.old_name, c.old_name + std::strlen(c.old_name) + 1);
  const size_t name = Find(item, old_name, 0, item.size());
  Expect(name == 0x28, std::format("{}: name", c.old_name));
  const size_t len = std::strlen(c.new_name);
  Expect(len < 0x24, "new item name");
  std::fill(item.begin() + name + 4, item.begin() + name + 0x28, 0);
  std::memcpy(item.data() + name + 4, c.new_name, len);
  Put32(item, name + 0x28, (static_cast<u32>(len) << 16) | (Get32(item, name + 0x28) & 0xFFFF));
  Expect(Get32(item, name + 0x2C) == kEnd && Get32(item, name + 0x34) == c.old_handle,
         std::format("{}: handle", c.old_name));
  Put32(item, name + 0x34, c.new_handle);
  EditItem(item, 0, item.size(), c.old_links, c.new_links, c.layout, c.new_name);
  ReplaceUnique(item, 0, item.size(), c.old_label, c.new_label, "item label");
  if (c.retarget_options) {
    ReplaceUnique(item, 0, item.size(), DialogRef(kOptionsDialog, 0x5CE8),
                  DialogRef(kYesNoDialog, 0xB34), "item dialog");
  }
  const size_t show_dialog =
      Find(item, Bytes{0, 0, 0, 0x8A, 0xBB, 0xBB, 0xBB, 0xBB}, 0, item.size());
  Expect(show_dialog != std::string_view::npos, "item ShowDialog");
  return {std::move(item), show_dialog};
}

// Removes a hidden, debug-only template widget whose handle slot the new item reuses, and
// decrements its parent's child count (main menu only).
void RemoveDebugWidget(Bytes& d, size_t start, size_t end, const char* name, size_t count_at,
                       u32 count) {
  Bytes tag{0, 0, 0, 0x24};
  tag.insert(tag.end(), name, name + std::strlen(name) + 1);
  Expect(Get32(d, start) == 0x6111CCDB &&
             Find(d, tag, start, start + 0x40) != std::string_view::npos &&
             Get32(d, end - 4) == kEnd && Get32(d, count_at) == count,
         std::format("{} widget", name));
  Erase(d, start, end - start);
  Put32(d, count_at, count - 1);
}

// The frame behind the main menu rows is sized for four rows: stretch it down so the fifth fits
// (its third scale component is vertical, retail 1.1) and move the footer bar ("A Select") down
// with it. Values tuned by screenshot.
constexpr float kFrameScale = 1.7f;
// Extra instance bytes for a dialog that gains a row (see PatchGame).
constexpr u32 kInstanceHeadroom = 0x1000;
constexpr float kFooterDrop = 72.0f;

// Front end map: "Quit Game" below "Credits", cloned from "Options". Returns the position of its
// ShowDialog record.
u32 PatchFrontEnd(Bytes& d) {
  Expect(d.size() == 38374376, "front end map size");
  constexpr size_t kGroupMainCount = 0x5E0451, kRootCount = 0x51E5CD, kWidgetCount = 0x51E515;
  Expect(Get32(d, kGroupMainCount) == 4 && Get32(d, kWidgetCount) == 12, "front end counts");
  const ItemClone c{
      .start = 0x6459B8, .end = 0x645D18, .insert_at = 0x647880,
      .old_name = "Options", .new_name = "QuitGame",
      .old_handle = 0x5C3D0006, .new_handle = 0x618F000A,      // Btn_Debug's slot
      .old_links = Hex("25c3000130d3000025c3000125c30001"),   // up New, down Select Map, anchor New
      .new_links = Hex("6a69000b25c300016a69000b6a69000b"),   // up Credits, down New, anchor Credits
      .old_label = StringRef(kMainMenuTable, 0x358, 0x01A5, 2),
      .new_label = StringRef(kMainMenuTable, 0x358, kMainMenuLabelHash, kMainMenuLabelIndex),
      .layout = {.x = 0.0f, .order = -1.0f},
  };
  auto [item, show_dialog] = CloneItem(d, c);
  // Rows draw in depth order, each in front of the row below it so their plates overlap the right
  // way: retail New -6, Options -4, Select Map -2, Credits -1, frame 0. A row's plates sit just
  // behind its text, so a row less than 1 in front of the frame loses its plates to the frame on
  // some renderers (the focus plate vanished on D3D12 at -0.5). Make room: Select Map -3,
  // Credits -2, Quit Game -1.
  EditItem(d, 0x645D1C, 0x64787C, Hex("6a69000b5c3d00060000000000000000"),
           Hex("618f000a5c3d00060000000000000000"), {}, "New");
  EditItem(d, 0x5E0C20, 0x6459B4, Hex("5c3d00066a69000b5c3d00065c3d0006"), {}, {.order = -3.0f},
           "Select Map");
  EditItem(d, 0x5E045C, 0x5E0C18, Hex("30d3000025c3000130d3000030d30000"),
           Hex("30d30000618f000a30d3000030d30000"), {.order = -2.0f}, "Credits");
  // Frame (sprite) transform at 0x57F6CC, footer bar (FooterB) at 0x51E654: u8 5, then
  // position x, depth, vertical; rotation; scale x, depth, vertical.
  Expect(d[0x57F6CC] == 5 && GetF(d, 0x57F6CC + 33) == 1.1f, "frame scale");
  PutF(d, 0x57F6CC + 33, kFrameScale);
  Expect(d[0x51E654] == 5 && GetF(d, 0x51E654 + 9) < -196.0f && GetF(d, 0x51E654 + 9) > -197.0f,
         "footer position");
  PutF(d, 0x51E654 + 9, GetF(d, 0x51E654 + 9) - kFooterDrop);
  Expect(Get32(d, 0x48E450) == 0x3554, "main menu instance size");
  Put32(d, 0x48E450, 0x3554 + kInstanceHeadroom);
  RemoveDebugWidget(d, 0x647B04, 0x647F18, "Btn_Debug", kRootCount, 8);
  Put32(d, kGroupMainCount, 5);
  Insert(d, c.insert_at, Rebase(item, 0, item.size(), c.insert_at));
  return static_cast<u32>(c.insert_at + show_dialog);
}

// Game data: "Quit to Desktop" below the pause menu's own "Quit" (which still quits to the main
// menu), cloned from the pause "Restart". Returns the position of its ShowDialog record.
u32 PatchGame(Bytes& d) {
  Expect(d.size() == 68676540, "game data size");
  // DG_YesNo's default text (every retail caller sets its own) becomes our question.
  ReplaceUnique(d, 0xA92720, 0xA9282C, StringRef(kPauseTable, 0x2F4, 0x3733, 4),
                StringRef(kMainMenuTable, 0x358, kConfirmHash, kConfirmIndex),
                "DG_YesNo default text");
  Expect(Get32(d, kGameYesNoYesHide) == 0xC9895DEF && Get32(d, kGameYesNoNoHide) == 0xC9895DEF,
         "DG_YesNo answers");

  // The pause dialog's own Debug widget cannot be removed (its load then fails), so the new row
  // gets a new handle slot and the dialog's slot count grows by one.
  constexpr size_t kGroupMainCount = 0x25C643D, kWidgetCount = 0x25C4E4C;
  Expect(Get32(d, kGroupMainCount) == 6 && Get32(d, kWidgetCount) == 12, "pause counts");
  // Pause rows, top to bottom: Options, Restart, Quit (Resume sits apart).
  const Bytes quit_links = Hex("1b3b0008047b0009000000001b3b0008");  // up Restart, down Options
  // The new row continues the column: same x offset and gap as Quit has below Restart.
  const size_t quit_at = Find(d, quit_links, 0x2627198, 0x265E50C);
  Expect(quit_at != std::string_view::npos && d[quit_at + 20] == 5, "Quit layout");
  const float quit_x = GetF(d, quit_at + 21), quit_gap = GetF(d, quit_at + 29);
  // Cloned from "Restart": in game, DG_YesNo needs the caller's own handlers (text, focus,
  // answer), which Restart has. Its text becomes our question and its YES actions (restart the
  // level) are dropped; the answer is read in eatlead_quit.cpp.
  const ItemClone c{
      .start = 0x265E510, .end = 0x265F268, .insert_at = 0x265F5C8,
      .old_name = "Restart", .new_name = "QuitToDesktop",
      .old_handle = 0x1B3B0008, .new_handle = 0x5175000C,       // a new slot (12)
      .old_links = Hex("047b00092cd1000a047b0009047b0009"),    // up Options, down Quit, below Options
      .new_links = Hex("2cd1000a047b0009000000002cd1000a"),    // up Quit, down Options, below Quit
      .old_label = StringRef(kPauseTable, 0x2F4, 0x26A7, 1),
      .new_label = StringRef(kPauseTable, 0x2F4, kPauseLabelHash, kPauseLabelIndex),
      .layout = {.x = quit_x, .gap = quit_gap},
      .retarget_options = false,
  };
  auto [item, show_dialog] = CloneItem(d, c);
  ReplaceUnique(item, 0, item.size(), StringRef(kPauseTable, 0x2F4, 0x3733, 4),
                StringRef(kMainMenuTable, 0x358, kConfirmHash, kConfirmIndex), "question");
  {
    // The YES branch's fade-complete actions: a list of five (gcDoFunction first). Keep the list,
    // drop its contents.
    Bytes pattern;
    Append32(pattern, 5);
    Append32(pattern, 0x73);
    Append32(pattern, kBegin);
    const size_t count = Find(item, pattern, 0, item.size());
    Expect(count != std::string_view::npos && IsBlock(item, count - 12), "YES actions");
    const size_t list_end = Get32(item, count - 8);
    Expect(Get32(item, list_end) == kEnd, "YES actions end");
    Erase(item, count + 4, list_end - (count + 4));
    Put32(item, count, 0);
  }
  EditItem(d, 0x2627198, 0x265E50C, quit_links, Hex("1b3b00085175000c000000001b3b0008"), {},
           "Quit");
  EditItem(d, 0x265F268, 0x265F5C8, Hex("2cd1000a1b3b00080000000000000000"),
           Hex("5175000c1b3b00080000000000000000"), {}, "Options");
  Put32(d, kWidgetCount, 13);
  // A dialog's instance is allocated with a size stored in its record (+0x58 of the template);
  // without room for the extra row, the pause menu corrupts memory when it opens a sub-dialog.
  Expect(Get32(d, 0x9B1B18) == 0x37C8, "pause instance size");
  Put32(d, 0x9B1B18, 0x37C8 + kInstanceHeadroom);
  Insert(d, c.insert_at, Rebase(item, 0, item.size(), c.insert_at));
  Put32(d, kGroupMainCount, 7);
  // eatlead_quit.cpp follows DG_YesNo's focus on these confirmations (B answers NO).
  const Bytes show = Hex("0000008abbbbbbbb");
  for (const u32 at : {kGamePauseQuitShowDialog, kGamePauseRestartShowDialog}) {
    Expect(std::equal(show.begin(), show.end(), d.begin() + at) &&
               Find(d, kYesNoDialog, at, at + 0x110) == at + 0x104,
           "pause Quit / Restart ShowDialog(DG_YesNo)");
  }
  Expect(Get32(d, kGameYesNoSwitchReturn) == 0x77 && Get32(d, kGameYesNoSwitchReturn + 4) == kBegin,
         "DG_YesNo switch handler");
  Expect(c.insert_at + show_dialog == kGamePauseShowDialogUnshifted, "Quit to Desktop position");
  return static_cast<u32>(c.insert_at + show_dialog);
}

// Game data: "PC Settings" at the end of the game's Options (DG_Options, which the main menu and
// the pause menu both show), cloned from "Controller Layout", the only button row there. The
// clone keeps the row's look, focus handlers and select sound; its A handler's evaluation (which
// opens the controller picture, inline, about 1.9 MB) becomes a ShowDialog(DG_Options) taken from
// the pause menu's Options row. eatlead_settings_menu consumes that op and opens the PC Settings
// panel, so DG_Options is never shown twice. Runs after PatchGame, whose edits all lie elsewhere
// and whose insert comes later in the file. Returns the position of the clone's ShowDialog.
u32 PatchOptions(Bytes& d) {
  constexpr size_t kRowStart = 0xAB4FB4, kRowEnd = 0xC8CAB8;  // Controller Layout
  constexpr size_t kEvaluation = 0xAB55BC, kEvaluationEnd = 0xC85E78;
  constexpr size_t kShowDialog = 0x265F320, kShowDialogEnd = 0x265F4DC;  // pause "Options"
  constexpr size_t kGroupMainCount = 0xAA9A09, kWidgetCount = 0xAA7EB4, kInstanceSize = 0xA87BBC;
  Expect(Get32(d, kGroupMainCount) == 10 && Get32(d, kWidgetCount) == 28 &&
             Get32(d, kInstanceSize) == 0x9384,
         "options counts");
  Expect(Get32(d, kEvaluation) == 0x76 && Get32(d, kEvaluation + 4) == kBegin &&
             Get32(d, kEvaluation + 8) == kEvaluationEnd - 4 && Get32(d, kEvaluationEnd - 4) == kEnd,
         "Controller Layout evaluation");
  Bytes show_ref = DialogRef(kOptionsDialog, 0x5CE8);
  show_ref.push_back(0);  // a reference, not inline
  Expect(Get32(d, kShowDialog) == 0x8A && Get32(d, kShowDialog + 4) == kBegin &&
             Get32(d, kShowDialogEnd - 4) == kEnd &&
             Find(d, show_ref, kShowDialog, kShowDialogEnd) != std::string_view::npos,
         "pause Options ShowDialog");
  const ItemClone c{
      .start = kRowStart, .end = kRowEnd, .insert_at = kRowEnd,
      .old_name = "ControllerLayout", .new_name = "PcSettings",
      .old_handle = 0x14AD000D, .new_handle = 0x5177001C,      // a new slot (28)
      .old_links = Hex("6a3b0007000000006a3b00076a3b0007"),   // up Display Gamma, below it
      .new_links = Hex("14ad000d0000000014ad000d14ad000d"),   // up Controller Layout, below it
      .old_label = StringRef(kOptionsTable, 0x4AC, 0x03D1, 14),
      .new_label = StringRef(kMainMenuTable, 0x358, kSettingsLabelHash, kSettingsLabelIndex),
      .layout = {},
      .retarget_options = false,
  };
  auto [item, unused] = CloneItem(d, c);
  (void)unused;  // a ShowDialog inside the evaluation, which goes
  const size_t at = kEvaluation - kRowStart;
  Erase(item, at, kEvaluationEnd - kEvaluation);
  Insert(item, at, Rebase(d, kShowDialog, kShowDialogEnd, at));
  Expect(Find(item, Bytes{0, 0, 0, 0x8A, 0xBB, 0xBB, 0xBB, 0xBB}, 0, item.size()) == at,
         "PC Settings ShowDialog");
  EditItem(d, kRowStart, kRowEnd, c.old_links, Hex("6a3b00075177001c6a3b00076a3b0007"), {},
           "Controller Layout");
  // The bottom filler of the scrolling list follows the last row.
  EditItem(d, 0xAA9A14, 0xAA9B48, Hex("14ad000d19e3000a572f001419e3000a"),
           Hex("5177001c19e3000a572f001419e3000a"), {}, "Options filler");
  Put32(d, kWidgetCount, 29);
  Put32(d, kInstanceSize, 0x9384 + kInstanceHeadroom);
  Insert(d, c.insert_at, Rebase(item, 0, item.size(), c.insert_at));
  Put32(d, kGroupMainCount, 11);
  return static_cast<u32>(c.insert_at + at);
}

rex::Result<Bytes> ReadDisc(rex::filesystem::IFileSystem& fs, const std::string& rel) {
  const std::string path = "game:\\" + rel;
  auto opened = fs.Open(path, {});
  if (!opened) {
    return rex::Err<Bytes>(rex::ErrorCategory::kIO,
                           std::format("cannot open {}: {}", path, opened.error().message));
  }
  Bytes d(opened->file->GetInfo().size);
  auto read = opened->file->Read(d, 0);
  if (!read || *read != d.size()) {
    return rex::Err<Bytes>(rex::ErrorCategory::kIO, std::format("cannot read {}", path));
  }
  return d;
}

bool WriteFile(const std::filesystem::path& path, const Bytes& d) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out.write(reinterpret_cast<const char*>(d.data()), static_cast<std::streamsize>(d.size()));
  return out.good();
}

std::string ReadText(const std::filesystem::path& path) {
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

// A cheap fingerprint of a disc file: its size and an FNV-1a hash of 16 blocks of 64 KB spread
// over it (the whole file when smaller). About 7 MB for the 7 sources instead of 107 MB, so a
// start with the patched copies already written skips reading and patching them.
rex::Result<std::string> Fingerprint(rex::filesystem::IFileSystem& fs, const std::string& rel) {
  const std::string path = "game:\\" + rel;
  auto opened = fs.Open(path, {});
  if (!opened) {
    return rex::Err<std::string>(rex::ErrorCategory::kIO,
                                 std::format("cannot open {}: {}", path, opened.error().message));
  }
  const u64 size = opened->file->GetInfo().size;
  constexpr u64 kBlock = 64 * 1024;
  constexpr u64 kBlocks = 16;
  u64 hash = 0xCBF29CE484222325ull;
  Bytes block;
  for (u64 i = 0; i < kBlocks; ++i) {
    const u64 at = size <= kBlock * kBlocks ? i * kBlock : (size - kBlock) * i / (kBlocks - 1);
    if (at >= size) break;
    block.resize(static_cast<size_t>(std::min(kBlock, size - at)));
    auto read = opened->file->Read(block, at);
    if (!read || *read != block.size()) {
      return rex::Err<std::string>(rex::ErrorCategory::kIO, std::format("cannot read {}", path));
    }
    for (u8 byte : block) {
      hash = (hash ^ byte) * 0x100000001B3ull;
    }
  }
  return std::format("{}:{:016x}", size, hash);
}

}  // namespace

rex::Result<Built> Build(rex::filesystem::IFileSystem& fs, const std::filesystem::path& cache_dir,
                         bool quit_rows) {
  const std::string version = std::string(kPatchVersion) + (quit_rows ? "" : "-noquit");
  Built built{.dir = cache_dir / version, .front_end_patched = quit_rows};
  const auto fail = [](std::string message) {
    return rex::Err<Built>(rex::ErrorCategory::kValidation, std::move(message));
  };

  struct Source {
    std::string rel;
    Bytes data;
  };
  // Without the quit rows only the game data and the strings change (PC Settings in Options).
  std::vector<Source> sources;
  if (quit_rows) {
    sources.push_back({"Maps\\CE314EA5F3F1F99E.map", {}});
  }
  sources.push_back({"Games\\0000000100000001.gam", {}});
  const size_t game = quit_rows ? 1 : 0;
  for (const LanguageStrings& s : kStrings) {
    sources.push_back({std::format("Games\\{}\\0000000100000001.loc", s.folder), {}});
  }
  // The stamp names the sources' fingerprints; the stamp file adds the outputs' sizes and the two
  // object positions the runtime watches, so a matching stamp with every output present needs no
  // reading or patching at all.
  std::string stamp = version;
  for (Source& src : sources) {
    auto print = Fingerprint(fs, src.rel);
    if (!print) {
      return fail(print.error().message);
    }
    stamp += std::format(" {}={}", src.rel, *print);
  }
  const std::filesystem::path stamp_path = built.dir / "stamp.txt";
  auto output_path = [&built](const std::string& rel) {
    std::string path = rel;
    std::replace(path.begin(), path.end(), '\\', '/');
    return built.dir / path;
  };
  {
    std::istringstream stored(ReadText(stamp_path));
    std::string line;
    u32 main_menu = 0, pause = 0, options = 0;
    bool reusable = std::getline(stored, line) && line == stamp &&
                    (stored >> main_menu >> pause >> options) && options != 0 &&
                    (!quit_rows || (main_menu != 0 && pause != 0));
    for (const Source& src : sources) {
      u64 size = 0;
      std::error_code ec;
      reusable = reusable && (stored >> size) &&
                 std::filesystem::file_size(output_path(src.rel), ec) == size && !ec;
    }
    if (reusable) {
      built.main_menu_show_dialog = main_menu;
      built.pause_show_dialog = pause;
      built.options_show_dialog = options;
      REXLOG_INFO("eatlead_quit: patched menu data already written ({})", built.dir.string());
      return built;
    }
  }

  for (Source& src : sources) {
    auto read = ReadDisc(fs, src.rel);
    if (!read) {
      return fail(read.error().message);
    }
    src.data = std::move(*read);
  }
  try {
    if (quit_rows) {
      built.main_menu_show_dialog = PatchFrontEnd(sources[0].data);
      built.pause_show_dialog = PatchGame(sources[game].data);
    }
    const size_t before = sources[game].data.size();
    built.options_show_dialog = PatchOptions(sources[game].data);
    if (quit_rows) {
      // The Options row goes in before the pause row, which moves by its size.
      built.pause_show_dialog += static_cast<u32>(sources[game].data.size() - before);
    }
    for (size_t i = 0; i < kStrings.size(); ++i) {
      PatchLoc(sources[game + 1 + i].data, kStrings[i]);
    }
  } catch (const PatchError& e) {
    return fail(std::format("the disc data is not the expected retail version ({})", e.what));
  }

  for (const Source& src : sources) {
    if (!WriteFile(output_path(src.rel), src.data)) {
      return fail(std::format("cannot write {}", output_path(src.rel).string()));
    }
  }
  std::ofstream out(stamp_path, std::ios::binary | std::ios::trunc);
  out << stamp << "\n" << built.main_menu_show_dialog << " " << built.pause_show_dialog << " "
      << built.options_show_dialog << "\n";
  for (const Source& src : sources) {
    out << src.data.size() << "\n";
  }
  REXLOG_INFO("eatlead_quit: wrote patched menu data to {}", built.dir.string());
  return built;
}

}  // namespace eatlead::quit::data
