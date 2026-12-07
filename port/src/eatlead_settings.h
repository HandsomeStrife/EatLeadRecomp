// eatlead - port settings (scope "eatlead")

#pragma once

#include <string>

#include <rex/setting.h>

namespace rex::gpu {
class IGraphicsSystem;
}

namespace eatlead {

class EatleadSettings final : public rex::SettingOwner {
 public:
  EatleadSettings() : SettingOwner("eatlead") {}

  // The engine's own 60Hz mode (settings field +0x10, read by ApplyFrameRate 0x820A19F0 and by
  // CreateDevice at 0x8214EC00). 30 is the retail behaviour, kept for A/B comparison.
  REX_SETTING(i32, fps, 60, "Game frame rate: 60 (engine's 60Hz mode) or 30 (retail)",
              rex::Allowed("30", "60"), rex::kLockedInGame);
  REX_SETTING(bool, log_frame_stats, false,
              "Log ticks per frame, the guest present interval and fps about once a second");
  // Test harness, notes/autoplay.md. Off (and inert) when empty.
  REX_SETTING(std::string, autoplay, "",
              "Test harness: path of an autoplay script to run at launch (empty: off)",
              rex::kLockedInGame);
};

EatleadSettings& Settings();
void SetGraphics(rex::gpu::IGraphicsSystem* graphics);

}  // namespace eatlead
