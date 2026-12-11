// Tests for port/src/eatlead_script_rate_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).
//
// Every reference to UPDATES_PER_SEC in the game's data (25 in Games/0000000100000001.gam, one
// MGR_MusicFade in each level map), with the owner path and expression the hook sees at runtime,
// copied from the census log (eatlead_debug.script_rate_census, Windows, 2026-12-11), and what the
// reference does, decoded from the script data (notes/review-qte-speed.md, review-qte-speed-2.md). The seconds-to-updates ones must get the real rate,
// the frames-to-seconds ones must keep 30.

#include "eatlead_script_rate_logic.h"

#include <array>
#include <cstdio>
#include <string>

using namespace eatlead::script_rate;

namespace {

int g_failures = 0;

void Check(bool ok, const std::string& what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what.c_str());
    ++g_failures;
  }
}

struct Reference {
  const char* path;   // ScriptPath at runtime
  const char* shape;  // BinaryShape at runtime
  const char* gam;    // where it is in the data
};

// Seconds to updates (N seconds = N * UPS updates, a step per update = amount / UPS).
constexpr Reference kCountsUpdates[] = {
    {"CalcHeartbeatOpacity", "60 * UPS", "0xD93848 hit arc"},
    {"CalcHeartbeatOpacity", "60 * UPS", "0xD93A60 heartbeat"},
    {"FX_CodeOrb.Moving", "20 / UPS", "0xEAB104"},
    {"FX_ModMaterialVar", "x / UPS", "0xEC10A4 material fade"},
    {"CHAR__Base.CalcHealthRegenPerTick", "(/) / UPS", "0xFB81A0"},
    {"CHAR__Base", "UpgradeTimeLimit * UPS", "0xFC3CC4 upgrade meter"},
    {"OBJ__Base.CountdownToFading", "f(UPS)", "0x1F4CAE8 explosive fuse"},
    {"MGR_GameTime.EaseIn", "x * UPS", "0x24831C0 slow motion"},
    {"MGR_GameTime.Running", "x * UPS", "0x2484B34 slow motion"},
    {"MGR_GameTime.EaseOut", "x * UPS", "0x2485D08 slow motion"},
    {"MGR_Camera.UpdateAimAssist", "x / UPS", "0x2524984 aim assist"},
    {"MGR_Camera.UpdateAimAssist", "(*) / UPS", "0x2524C5C aim assist"},
    {"DG_BossMelee.Main.Group_FPrompt", "x * UPS", "0x25C3644 boss button-prompt meter"},
    {"01_JapaneseRestaurant1.MGR_MusicFade.Ready", "x * UPS", "level map music fade"},
};

// Frames to seconds (an authored 30 Hz frame count / UPS, for a timer on game time): keep 30.
// MGR_Camera.Reorient's three are here too: L1_1 = int(remap(|angle|) * UPS) is a function-local
// frame count nothing counts down; turnRate = angle / (L1_1 / UPS) and stateTimer = (L1_1 + 3) / UPS
// turn it back into seconds. With 30 in all three it is the console's timing at any frame rate; the
// real rate in the first two only would make the state last 2t + 0.1 s at 60 fps (review-qte-speed-2 F1).
constexpr Reference kFramesToSeconds[] = {
    {"CHAR_Biped.CoverIdle", "4 / UPS", "0x1D4227C"},
    {"CHAR_Biped.CoverLeanStart", "6 / UPS", "0x1D5009C"},
    {"CHAR_Biped.CoverLeanIdle", "5 / UPS", "0x1D536BC"},
    {"CHAR_Biped.CoverAtEdge", "4 / UPS", "0x1D64B68"},
    {"CHAR_Biped.CoverAtEdge", "0 / UPS", "0x1D64DD4"},
    {"CHAR_Biped.CoverAtEdge", "Cover_EdgeArriveLeanDelay_frames / UPS", "0x1D695F8"},
    {"CHAR_Biped.CoverMove2m", "6 / UPS", "0x1DB8144"},
    {"CHAR_Biped.CoverMove2m", "19 / UPS", "0x1DBA8A8"},
    {"MGR_Camera.Reorient", "x * UPS", "0x2504220 camera: frames = int(t * UPS)"},
    {"MGR_Camera.Reorient", "x / UPS", "0x25048B8 camera: turn rate = angle / (frames / UPS)"},
    {"MGR_Camera.Reorient", "(+) / UPS", "0x2504D1C camera: state timer = (frames + 3) / UPS"},
    {"MGR_Camera.UpdateAimAssist", "6 / UPS", "0x2527E00 aim assist deadstick check"},
};

std::string Name(const Reference& ref) {
  return std::string(ref.path) + " [" + ref.shape + "] " + ref.gam;
}

void TestAllowList() {
  for (const Reference& ref : kCountsUpdates) {
    Check(FindAllowed(ref.path, ref.shape) != nullptr, "allowed: " + Name(ref));
  }
  for (const Reference& ref : kFramesToSeconds) {
    Check(FindAllowed(ref.path, ref.shape) == nullptr, "not allowed: " + Name(ref));
  }
  // Every entry is used by some reference (no stale entries).
  for (const AllowedReference& entry : kAllowList) {
    bool used = false;
    for (const Reference& ref : kCountsUpdates) {
      used = used || FindAllowed(ref.path, ref.shape) == &entry;
    }
    Check(used, std::string("entry used: ") + std::string(entry.owner));
  }
}

void TestRates() {
  // 60 fps is 10 ticks a frame, 30 fps 20.
  const auto rate = [](const Reference& ref, uint32_t ticks_per_frame, bool fix_on = true) {
    return ScriptRate(FindAllowed(ref.path, ref.shape) != nullptr, fix_on, ticks_per_frame, 30.0);
  };
  const Reference lean_start = {"CHAR_Biped.CoverLeanStart", "6 / UPS", "0x1D5009C"};
  Check(rate(lean_start, 10) == 30.0, "CoverLeanStart's 6 / UPS still gets 30 at 60 fps (0.2 s)");
  Check(rate(lean_start, 20) == 30.0, "and 30 at 30 fps");
  const Reference deadstick = {"MGR_Camera.UpdateAimAssist", "6 / UPS", "0x2527E00"};
  Check(rate(deadstick, 10) == 30.0, "aim assist deadstick check keeps 30 at 60 fps");
  for (const Reference& ref : kFramesToSeconds) {
    Check(rate(ref, 10) == 30.0, "keeps 30 at 60 fps: " + Name(ref));
  }
  for (const Reference& ref : kCountsUpdates) {
    Check(rate(ref, 10) == 60.0, "gets 60 at 60 fps: " + Name(ref));
    Check(rate(ref, 20) == 30.0, "gets 30 at 30 fps: " + Name(ref));
    Check(rate(ref, 5) == 120.0, "gets 120 at 120 fps: " + Name(ref));
    Check(rate(ref, 10, false) == 30.0, "fix off keeps the disc's 30: " + Name(ref));
    Check(rate(ref, 0) == 30.0, "ticks per frame not set yet keeps the disc's 30: " + Name(ref));
  }
  // Unknown references keep the disc's value.
  Check(ScriptRate(FindAllowed("SomeNewScript.State", "x * UPS") != nullptr, true, 10, 30.0) == 30.0,
        "an unknown owner keeps 30");
  Check(FindAllowed("FX_ModMaterialVar", "6 / UPS") == nullptr, "a known owner, unknown shape");
  Check(FindAllowed("?", "?") == nullptr, "an unreadable reference");
}

// References whose values feed each other within one function must all get the same rate, or the
// conversions stop cancelling out. Derived from the owner alone, not from the lists above, so a new
// allow-list entry for one of them is caught even if the lists are edited to match it.
void TestSameFunctionAgrees() {
  struct Function {
    const char* owner;
    std::array<const char*, 3> shapes;
  };
  constexpr Function kFunctions[] = {
      {"MGR_Camera.Reorient", {"x * UPS", "x / UPS", "(+) / UPS"}},
  };
  for (const Function& function : kFunctions) {
    const bool first = FindAllowed(function.owner, function.shapes[0]) != nullptr;
    for (const char* shape : function.shapes) {
      Check((FindAllowed(function.owner, shape) != nullptr) == first,
            std::string("same answer for all of ") + function.owner + ": [" + shape + "]");
    }
  }
  // And Reorient's answer is the console's: 30 at 60 fps for all three.
  for (const char* shape : {"x * UPS", "x / UPS", "(+) / UPS"}) {
    Check(ScriptRate(FindAllowed("MGR_Camera.Reorient", shape) != nullptr, true, 10, 30.0) == 30.0,
          std::string("Reorient [") + shape + "] keeps 30 at 60 fps");
  }
}

// Names are read from a 0x24-byte field; only a clean, zero-filled identifier is a name (review F2).
void TestCleanName() {
  const auto field = [](std::string_view text, char fill = '\0') {
    std::string f(0x24, fill);
    f.replace(0, text.size(), text);
    return f;
  };
  Check(CleanName(field("MGR_MusicFade")) == "MGR_MusicFade", "a name");
  Check(CleanName(field("01_JapaneseRestaurant1")) == "01_JapaneseRestaurant1", "a level's name");
  Check(CleanName(field("A$b_9")) == "A$b_9", "every identifier character");
  Check(CleanName(field(std::string(0x23, 'a'))) == std::string(0x23, 'a'), "the longest name");
  Check(CleanName(field(std::string(0x24, 'a'))).empty(), "no NUL inside the field");
  Check(CleanName(field("")).empty(), "an empty field");
  Check(CleanName(field("XQ(")).empty(), "a pointer's bytes that look printable (the Windows miss)");
  Check(CleanName(field("XQ(\x10")).empty(), "printable then not");
  std::string junk = field("Ready");
  junk[0x10] = '\x7A';
  Check(CleanName(junk).empty(), "junk bytes after the NUL");
  junk = field("Ready");
  junk[0x23] = '\x01';
  Check(CleanName(junk).empty(), "junk in the field's last byte");
  Check(CleanName(field("Ready Set")).empty(), "a space");
  Check(CleanName(field("Ready.Set")).empty(), "a dot (it is the path separator)");
  Check(CleanName(field("\xC3\xA9t\xC3\xA9")).empty(), "non-ASCII");
  Check(CleanName(field("Ready", 'Q')).empty(), "not zero-filled");
}

void TestOwnerMatch() {
  Check(OwnerMatches("MGR_GameTime.Running", "MGR_GameTime.Running"), "whole path");
  Check(OwnerMatches("01_Level.MGR_MusicFade.Ready", "MGR_MusicFade.Ready"), "a level's prefix");
  Check(OwnerMatches("A.Reorient", "Reorient"), "last component");
  Check(!OwnerMatches("A.NotReorient", "Reorient"), "only at a component boundary");
  Check(!OwnerMatches("Reorient.Sub", "Reorient"), "the innermost owner must match");
  Check(!OwnerMatches("Running", "MGR_GameTime.Running"), "a longer owner needs all of it");
  Check(!OwnerMatches("x", ""), "an empty owner matches nothing");
}

void TestShape() {
  Check(BinaryShape(0xB, true, "6") == "6 / UPS", "frames / UPS");
  Check(BinaryShape(0xA, true, "x") == "x * UPS", "seconds * UPS");
  Check(BinaryShape(0xA, false, "x") == "UPS * x", "UPS on the left");
  Check(BinaryShape(2, true, "x") == "x == UPS", "comparison");
  Check(BinaryShape(99, true, "x") == "x ?op UPS", "unknown op");
  Check(OpName(8) == "+" && OpName(9) == "-" && OpName(0xC) == "min" && OpName(0xD) == "max", "ops");
}

}  // namespace

int main() {
  TestAllowList();
  TestRates();
  TestSameFunctionAgrees();
  TestCleanName();
  TestOwnerMatch();
  TestShape();
  std::printf("script_rate_logic_test: %s (%d failures)\n", g_failures ? "FAILED" : "ok", g_failures);
  return g_failures ? 1 : 0;
}
