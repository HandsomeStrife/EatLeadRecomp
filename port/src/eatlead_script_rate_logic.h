// eatlead - which script reads of UPDATES_PER_SEC get the real update rate, without the SDK, so it
// can be unit tested (port/tests/script_rate_logic_test.cpp). eatlead_script_rate.cpp applies it in
// the gcConstant::Evaluate hook. See notes/60fps.md section 9 and notes/review-qte-speed.md.
//
// The disc sets UPDATES_PER_SEC to 30, and the scripts use it two opposite ways:
// - seconds to updates ("N seconds" = N * UPS updates, or a per-update step = amount / UPS): these
//   need the real rate, 60 at 60 fps, or each countdown ends in half the time;
// - frames to seconds (an authored 30 Hz frame count / UPS = seconds, fed to a timer that already
//   runs on game time): these must keep 30, or the delay halves at 60 fps.
// So the real rate is given only to the references on the allow-list below, each identified by its
// owner (the named script objects above it, ScriptPath) and the shape of the expression it is in.
// Anything else, including any reference this list does not know, keeps the disc's value.

#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <string_view>

namespace eatlead::script_rate {

// A script binary op's operator (the u32 at +0x08 of a binary op node, class 0x6F).
inline std::string_view OpName(uint32_t op) {
  static constexpr std::array<std::string_view, 14> kNames = {
      "and", "or", "==", "!=", "<", "<=", ">", ">=", "+", "-", "*", "/", "min", "max"};
  return op < kNames.size() ? kNames[op] : std::string_view("?op");
}

// The expression a reference is in, as text: "6 / UPS", "x * UPS", "(+) / UPS". The other operand
// is a literal's value, a constant's name, "(op)" for a nested binary op, or "x" for anything else
// (a variable, a call). The hook uses "f(UPS)" when the parent is not a binary op, and "?" when it
// can't be read.
inline std::string BinaryShape(uint32_t op, bool ups_on_right, std::string_view other) {
  std::string shape;
  if (ups_on_right) {
    shape.append(other).append(" ").append(OpName(op)).append(" UPS");
  } else {
    shape.append("UPS ").append(OpName(op)).append(" ").append(other);
  }
  return shape;
}

// Owner: the last components of the reference's ScriptPath (a prefix before them is ignored, so
// each level map's copy of MGR_MusicFade matches). Shape: BinaryShape's text.
struct AllowedReference {
  std::string_view owner;
  std::string_view shape;
  std::string_view what;
};

// The seconds-to-updates references: 14 of the 26 in the game's data (25 in
// Games/0000000100000001.gam, and MGR_MusicFade in each level map), classified from the script data
// (notes/review-qte-speed.md, notes/review-qte-speed-2.md). Owners and shapes are as the runtime
// census logs them (eatlead_debug.script_rate_census); "CalcHeartbeatOpacity" covers two references.
// MGR_Camera.Reorient is not here on purpose: its "x * UPS" and "x / UPS" make a function-local
// frame count that only goes back into seconds (turn rate, and the state timer's "(+) / UPS"), so
// all three of its references keep 30, as on the console (review F1).
inline constexpr AllowedReference kAllowList[] = {
    {"CalcHeartbeatOpacity", "60 * UPS", "HUD hit arc and heartbeat: step = n / (60 * UPS)"},
    {"FX_CodeOrb.Moving", "20 / UPS", "code orb: max speed per update"},
    {"FX_ModMaterialVar", "x / UPS", "material fade: step per update"},
    {"CHAR__Base.CalcHealthRegenPerTick", "(/) / UPS", "health regen per update"},
    {"CHAR__Base", "UpgradeTimeLimit * UPS", "upgrade meter: drain per update"},
    {"OBJ__Base.CountdownToFading", "f(UPS)", "explosive fuse: frames == int(UPS) * t"},
    {"MGR_GameTime.EaseIn", "x * UPS", "slow motion: ease-in steps"},
    {"MGR_GameTime.Running", "x * UPS", "slow motion: length in updates"},
    {"MGR_GameTime.EaseOut", "x * UPS", "slow motion: ease-out steps"},
    {"MGR_Camera.UpdateAimAssist", "x / UPS", "aim assist: rate per update"},
    {"MGR_Camera.UpdateAimAssist", "(*) / UPS", "aim assist: rate per update"},
    {"DG_BossMelee.Main.Group_FPrompt", "x * UPS", "boss button-prompt meter: step per update"},
    {"MGR_MusicFade.Ready", "x * UPS", "music fade: step per update (each level map's copy)"},
};

// A script object's name from its 0x24-byte inline field, or "" when the field does not hold one:
// a name is 1+ identifier characters [A-Za-z0-9_$], NUL-terminated inside the field, and the rest of
// the field is zero, as the game's data writes it. Anything else (a pointer whose bytes happen to be
// printable, say) is not a name, so the owner path is the same whatever the memory layout (review F2).
inline bool IsNameChar(char c) {
  return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' ||
         c == '$';
}
inline std::string_view CleanName(std::string_view field) {
  size_t length = 0;
  while (length < field.size() && IsNameChar(field[length])) {
    ++length;
  }
  if (length == 0 || length >= field.size()) {
    return {};
  }
  for (size_t i = length; i < field.size(); ++i) {
    if (field[i] != '\0') {
      return {};
    }
  }
  return field.substr(0, length);
}

// path ends with owner at a component boundary: "A.B.C" matches "C", "B.C" and "A.B.C".
inline bool OwnerMatches(std::string_view path, std::string_view owner) {
  if (owner.empty() || !path.ends_with(owner)) {
    return false;
  }
  return path.size() == owner.size() || path[path.size() - owner.size() - 1] == '.';
}

inline const AllowedReference* FindAllowed(std::string_view path, std::string_view shape) {
  for (const AllowedReference& entry : kAllowList) {
    if (entry.shape == shape && OwnerMatches(path, entry.owner)) {
      return &entry;
    }
  }
  return nullptr;
}

inline constexpr uint32_t kTicksPerSecond = 600;

// The value a script reads: the real rate (600 / ticks per frame) for an allow-listed reference
// while the fix is on; the disc's value otherwise, and when ticks per frame isn't set yet.
inline double ScriptRate(bool allowed, bool fix_on, uint32_t ticks_per_frame, double disc_value) {
  if (!allowed || !fix_on || ticks_per_frame == 0) {
    return disc_value;
  }
  return static_cast<double>(kTicksPerSecond) / ticks_per_frame;
}

}  // namespace eatlead::script_rate
