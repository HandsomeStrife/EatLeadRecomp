// Tests for port/src/eatlead_script_rate_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).
//
// Every reference to UPDATES_PER_SEC in the game's data (25 in Games/0000000100000001.gam, one
// MGR_MusicFade in each level map), with the owner path and expression the hook sees at runtime,
// copied from the census log (eatlead_debug.script_rate_census, Windows, 2026-12-11), and what the
// reference does (notes/review-qte-speed.md). The seconds-to-updates ones must get the real rate,
// the frames-to-seconds ones must keep 30.

#include "eatlead_script_rate_logic.h"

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
    {"MGR_Camera.Reorient", "x * UPS", "0x2504220 camera"},
    {"MGR_Camera.Reorient", "x / UPS", "0x25048B8 camera"},
    {"MGR_Camera.UpdateAimAssist", "x / UPS", "0x2524984 aim assist"},
    {"MGR_Camera.UpdateAimAssist", "(*) / UPS", "0x2524C5C aim assist"},
    {"DG_BossMelee.Main.Group_FPrompt", "x * UPS", "0x25C3644 boss button-prompt meter"},
    {"01_JapaneseRestaurant1.MGR_MusicFade.Ready", "x * UPS", "level map music fade"},
};

// Frames to seconds (an authored 30 Hz frame count / UPS, for a timer on game time): keep 30.
constexpr Reference kFramesToSeconds[] = {
    {"CHAR_Biped.CoverIdle", "4 / UPS", "0x1D4227C"},
    {"CHAR_Biped.CoverLeanStart", "6 / UPS", "0x1D5009C"},
    {"CHAR_Biped.CoverLeanIdle", "5 / UPS", "0x1D536BC"},
    {"CHAR_Biped.CoverAtEdge", "4 / UPS", "0x1D64B68"},
    {"CHAR_Biped.CoverAtEdge", "0 / UPS", "0x1D64DD4"},
    {"CHAR_Biped.CoverAtEdge", "Cover_EdgeArriveLeanDelay_frames / UPS", "0x1D695F8"},
    {"CHAR_Biped.CoverMove2m", "6 / UPS", "0x1DB8144"},
    {"CHAR_Biped.CoverMove2m", "19 / UPS", "0x1DBA8A8"},
    {"MGR_Camera.Reorient", "(+) / UPS", "0x2504D1C camera pad"},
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
  TestOwnerMatch();
  TestShape();
  std::printf("script_rate_logic_test: %s (%d failures)\n", g_failures ? "FAILED" : "ok", g_failures);
  return g_failures ? 1 : 0;
}
