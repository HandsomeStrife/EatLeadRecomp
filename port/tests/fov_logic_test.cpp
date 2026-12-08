// Tests for port/src/eatlead_fov_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).

#include "eatlead_fov_logic.h"

#include <cmath>
#include <cstdio>
#include <initializer_list>

using namespace eatlead::fov;

namespace {

int g_failures = 0;

void Check(bool ok, const char* what) {
  if (!ok) {
    std::printf("FAIL: %s\n", what);
    ++g_failures;
  }
}

bool Near(double a, double b, double eps = 1e-6) {
  return std::fabs(a - b) < eps;
}

double Magnification(double base, double zoomed) {
  constexpr double kHalfRad = 3.14159265358979323846 / 360.0;
  return std::tan(base * kHalfRad) / std::tan(zoomed * kHalfRad);
}

void TestScale() {
  Check(Near(ScaleFov(60.0, 60.0), 60.0), "60 stays 60 at the default");
  Check(Near(ScaleFov(48.0, 60.0), 48.0), "zoom untouched at the default");
  Check(Near(ScaleFov(60.0, 90.0), 90.0), "the gameplay 60 becomes the setting exactly");
  Check(Near(ScaleFov(60.0, 50.0), 50.0), "also below 60");
  Check(Near(ScaleFov(60.0, kMaxFov), kMaxFov), "and at the maximum");
  // Zoom keeps its magnification relative to the base view.
  const double zoomed = ScaleFov(48.0, 90.0);
  Check(Near(Magnification(90.0, zoomed), Magnification(60.0, 48.0), 1e-9),
        "zoom magnification is the game's at any setting");
  Check(zoomed > 48.0 && zoomed < 90.0, "a zoomed view stays narrower than the base");
  Check(ScaleFov(30.0, 90.0) < ScaleFov(48.0, 90.0), "the mapping keeps order");
}

FovInputs Gameplay() {
  FovInputs in;
  in.main_camera = true;
  in.in_level = true;
  in.gameplay_camera = true;
  return in;
}

void TestGate() {
  Check(PlayerOwnsView(Gameplay()), "gameplay scales");
  FovInputs in = Gameplay();
  in.in_level = false;
  Check(!PlayerOwnsView(in), "the front end keeps its FOV (75)");
  in = Gameplay();
  in.main_camera = false;
  Check(!PlayerOwnsView(in), "another camera's projection is never scaled, even in gameplay");
  in.paused = true;
  in.gameplay_camera = false;
  Check(!PlayerOwnsView(in), "nor while paused");
  in = Gameplay();
  in.gameplay_camera = false;
  Check(!PlayerOwnsView(in), "no player camera (a cutscene): the cutscene's FOV");
  in.paused = true;
  Check(PlayerOwnsView(in), "a pause or popup over gameplay keeps the scaled view");
  in.cutscene = true;
  Check(!PlayerOwnsView(in), "but a pause during a cutscene keeps the cutscene's FOV");
  in = Gameplay();
  in.cutscene = true;
  Check(PlayerOwnsView(in), "the player camera wins while a cutscene manager lingers after its end");
}

void TestMap() {
  FovInputs in = Gameplay();
  in.game_fov = 70.0;
  Check(Near(MapFov(in, 90.0), 70.0), "the cutscene's 70 is never scaled, even on the frame it starts");
  in.game_fov = 75.0;
  Check(Near(MapFov(in, 90.0), 75.0), "nor the front end's 75");
  in.game_fov = 48.0;
  Check(Near(MapFov(in, 90.0), ScaleFov(48.0, 90.0)), "zoom (narrower) is scaled");
  in.game_fov = 60.0;
  Check(Near(MapFov(in, 90.0), 90.0), "the gameplay 60 is the setting");
  in.main_camera = false;
  Check(Near(MapFov(in, 90.0), 60.0), "another camera keeps the game's FOV");
  // A blend from the cutscene's 70 back to 60 moves without a jump, at either end of the range.
  for (const double wanted : {50.0, 90.0, kMaxFov}) {
    double worst = 0.0;
    double prev = PlayerFov(kOwnFov, wanted);
    for (double f = kOwnFov - 0.01; f >= 40.0; f -= 0.01) {
      const double cur = PlayerFov(f, wanted);
      worst = std::fmax(worst, std::fabs(cur - prev));
      prev = cur;
    }
    Check(worst < 0.05, "the mapping is continuous from 40 to 70");
  }
  Check(Near(PlayerFov(60.0, 90.0), 90.0) && Near(PlayerFov(70.0, 90.0), 70.0),
        "the band runs from the setting at 60 to the game's own at 70");
}

}  // namespace

int main() {
  TestScale();
  TestGate();
  TestMap();
  if (g_failures == 0) {
    std::printf("fov_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
