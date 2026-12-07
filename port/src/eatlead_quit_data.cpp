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
#include <fstream>
#include <span>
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
constexpr char kPatchVersion[] = "eatlead-quit-1";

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

// New string table entries: (hash, index). The hashes only need to be unused in their table.
constexpr u16 kMainMenuLabelHash = 0x5171, kMainMenuLabelIndex = 12;
constexpr u16 kMainMenuConfirmHash = 0x5173, kMainMenuConfirmIndex = 13;
constexpr u16 kPauseLabelHash = 0x5175, kPauseLabelIndex = 7;
constexpr u16 kPauseConfirmHash = 0x5177, kPauseConfirmIndex = 8;

struct LanguageStrings {
  const char* folder;
  const char* main_menu_label;
  const char* main_menu_confirm;
  const char* pause_label;
  const char* pause_confirm;
};

// {nbsp} is the engine's own markup (the French tables use it).
constexpr std::array<LanguageStrings, 5> kStrings{{
    {"eng", "Quit Game", "Are you sure you want to quit the game?", "Quit to Desktop",
     "Are you sure you wish to quit to the desktop?  All unsaved data will be lost."},
    {"fre", "Quitter le jeu", "Voulez-vous vraiment quitter le jeu{nbsp}?", "Quitter vers le bureau",
     "Voulez-vous vraiment quitter vers le bureau{nbsp}? Toute donnée non sauvegardée sera "
     "perdue."},
    {"ger", "Spiel beenden", "Spiel wirklich beenden?", "Spiel beenden",
     "Spiel wirklich beenden? Alle ungespeicherten Daten gehen verloren."},
    {"ita", "Esci dal gioco", "Vuoi davvero uscire dal gioco?", "Esci al desktop",
     "Uscire al desktop? Tutti i dati non salvati andranno perduti."},
    {"spa", "Salir del juego", "¿Seguro que deseas salir del juego?", "Salir al escritorio",
     "¿Seguro que deseas salir al escritorio?  Se perderán los datos no guardados."},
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
  AddLocEntry(d, kMainMenuTable, s.main_menu_confirm, kMainMenuConfirmHash,
              kMainMenuConfirmIndex);
  AddLocEntry(d, kPauseTable, s.pause_label, kPauseLabelHash, kPauseLabelIndex);
  AddLocEntry(d, kPauseTable, s.pause_confirm, kPauseConfirmHash, kPauseConfirmIndex);
}

// Front end map: a "Quit Game" item cloned from "Options", below "Credits". It takes the handle
// slot of the hidden, debug-only Btn_Debug (removed), because the dialog's handle table is sized by
// a count elsewhere in the data. Its Select handler opens DG_YesNo instead of DG_Options; the
// result is handled in code (eatlead_quit.cpp). Returns the position of its ShowDialog record.
u32 PatchFrontEnd(Bytes& d) {
  Expect(d.size() == 38374376, "front end map size");
  constexpr size_t kOptionsStart = 0x6459B8, kOptionsEnd = 0x645D18;  // type id .. terminator + 4
  constexpr size_t kInsertAt = 0x647880;  // Group_Main child list terminator
  constexpr size_t kDebugStart = 0x647B04, kDebugEnd = 0x647F18;  // Btn_Debug, last root child
  constexpr size_t kGroupMainCount = 0x5E0451, kRootCount = 0x51E5CD, kWidgetCount = 0x51E515;
  Expect(Get32(d, kGroupMainCount) == 4 && Get32(d, kRootCount) == 8 &&
             Get32(d, kWidgetCount) == 12,
         "front end counts");

  Bytes item = Rebase(d, kOptionsStart, kOptionsEnd, kInsertAt);
  const Bytes options_name = {0, 0, 0, 0x24, 'O', 'p', 't', 'i', 'o', 'n', 's', 0};
  const size_t name = Find(item, options_name, 0, item.size());
  Expect(name == 0x28, "Options name");
  std::fill(item.begin() + name + 4, item.begin() + name + 0x28, 0);
  std::memcpy(item.data() + name + 4, "QuitGame", 8);
  Put32(item, name + 0x28, (8u << 16) | (Get32(item, name + 0x28) & 0xFFFF));
  Expect(Get32(item, name + 0x2C) == kEnd && Get32(item, name + 0x34) == 0x5C3D0006,
         "Options handle");
  Put32(item, name + 0x34, 0x618F000A);  // Btn_Debug's (salt, slot)
  // Navigation: up Credits, down New (wraps), left/right as up.
  ReplaceUnique(item, 0, item.size(), Hex("25c3000130d3000025c3000125c30001"),
                Hex("6a69000b25c300016a69000b6a69000b"), "Options navigation");
  ReplaceUnique(item, 0, item.size(), Hex("c080000042400000"), Hex("0000000042400000"),
                "Options draw order");
  ReplaceUnique(item, 0, item.size(), StringRef(kMainMenuTable, 0x358, 0x01A5, 2),
                StringRef(kMainMenuTable, 0x358, kMainMenuLabelHash, kMainMenuLabelIndex),
                "Options label");
  Bytes old_target{0, 0, 0, 0x81}, new_target{0, 0, 0, 0x81};
  old_target.insert(old_target.end(), kOptionsDialog.begin(), kOptionsDialog.end());
  new_target.insert(new_target.end(), kYesNoDialog.begin(), kYesNoDialog.end());
  Append32(old_target, 0x5CE8);
  Append32(new_target, 0xB34);
  ReplaceUnique(item, 0, item.size(), old_target, new_target, "Options dialog");
  const size_t show_dialog = Find(item, Bytes{0, 0, 0, 0x8A, 0xBB, 0xBB, 0xBB, 0xBB}, 0, item.size());
  Expect(show_dialog == 0xB8, "Options ShowDialog");

  // Credits: down -> Quit Game. New/Play: up -> Quit Game.
  ReplaceUnique(d, 0x5E045C, 0x5E0C18, Hex("30d3000025c3000130d3000030d30000"),
                Hex("30d30000618f000a30d3000030d30000"), "Credits navigation");
  ReplaceUnique(d, 0x645D1C, 0x64787C, Hex("6a69000b5c3d0006"), Hex("618f000a5c3d0006"),
                "New navigation");

  const Bytes debug_name = {0, 0, 0, 0x24, 'B', 't', 'n', '_', 'D', 'e', 'b', 'u', 'g', 0};
  Expect(Get32(d, kDebugStart) == 0x6111CCDB &&
             Find(d, debug_name, kDebugStart, kDebugStart + 0x40) != std::string_view::npos &&
             Get32(d, kDebugEnd - 4) == kEnd && Get32(d, kDebugEnd) == kEnd,
         "Btn_Debug");
  Erase(d, kDebugStart, kDebugEnd - kDebugStart);
  Put32(d, kRootCount, 7);
  Put32(d, kGroupMainCount, 5);
  Insert(d, kInsertAt, item);
  return static_cast<u32>(kInsertAt + show_dialog);
}

// Game data: same-length edits only, so every record keeps its position.
void PatchGame(Bytes& d) {
  Expect(d.size() == 68676540, "game data size");
  // DG_YesNo's default text (every retail caller sets its own) becomes the main menu question.
  ReplaceUnique(d, 0xA92720, 0xA9282C, StringRef(kPauseTable, 0x2F4, 0x3733, 4),
                StringRef(kMainMenuTable, 0x358, kMainMenuConfirmHash, kMainMenuConfirmIndex),
                "DG_YesNo default text");
  // Pause menu "Quit" becomes "Quit to Desktop": label and confirmation text.
  ReplaceUnique(d, 0x265E4B4, 0x265E508, StringRef(kPauseTable, 0x2F4, 0x1925, 3),
                StringRef(kPauseTable, 0x2F4, kPauseLabelHash, kPauseLabelIndex),
                "pause Quit label");
  ReplaceUnique(d, 0x2627408, 0x2627670, StringRef(kPauseTable, 0x2F4, 0x7B5F, 5),
                StringRef(kPauseTable, 0x2F4, kPauseConfirmHash, kPauseConfirmIndex),
                "pause Quit confirmation");
  Expect(Get32(d, kGamePauseQuitShowDialog) == 0x8A && Get32(d, kGameYesNoYesHide) == 0xC9895DEF &&
             Get32(d, kGameYesNoNoHide) == 0xC9895DEF,
         "watched records");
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

}  // namespace

rex::Result<Built> Build(rex::filesystem::IFileSystem& fs, const std::filesystem::path& cache_dir) {
  Built built{.dir = cache_dir / kPatchVersion};
  const auto fail = [](std::string message) {
    return rex::Err<Built>(rex::ErrorCategory::kValidation, std::move(message));
  };

  struct Source {
    std::string rel;
    Bytes data;
  };
  std::vector<Source> sources;
  sources.push_back({"Maps\\CE314EA5F3F1F99E.map", {}});
  sources.push_back({"Games\\0000000100000001.gam", {}});
  for (const LanguageStrings& s : kStrings) {
    sources.push_back({std::format("Games\\{}\\0000000100000001.loc", s.folder), {}});
  }
  std::string stamp = kPatchVersion;
  for (Source& src : sources) {
    auto read = ReadDisc(fs, src.rel);
    if (!read) {
      return fail(read.error().message);
    }
    src.data = std::move(*read);
    stamp += std::format(" {}={}", src.rel, src.data.size());
  }

  try {
    built.main_menu_show_dialog = PatchFrontEnd(sources[0].data);
    PatchGame(sources[1].data);
    for (size_t i = 0; i < kStrings.size(); ++i) {
      PatchLoc(sources[2 + i].data, kStrings[i]);
    }
  } catch (const PatchError& e) {
    return fail(std::format("the disc data is not the expected retail version ({})", e.what));
  }

  const std::filesystem::path stamp_path = built.dir / "stamp.txt";
  if (ReadText(stamp_path) == stamp) {
    return built;
  }
  for (const Source& src : sources) {
    std::string rel = src.rel;
    std::replace(rel.begin(), rel.end(), '\\', '/');
    if (!WriteFile(built.dir / rel, src.data)) {
      return fail(std::format("cannot write {}", (built.dir / rel).string()));
    }
  }
  std::ofstream(stamp_path, std::ios::binary | std::ios::trunc) << stamp;
  REXLOG_INFO("eatlead_quit: wrote patched menu data to {}", built.dir.string());
  return built;
}

}  // namespace eatlead::quit::data
