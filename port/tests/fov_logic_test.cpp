// Tests for port/src/eatlead_fov_logic.h. Header only, no SDK (port/tests/run_unit_tests.sh).

#include "eatlead_fov_logic.h"

#include <cmath>
#include <cstdio>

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
  in.in_level = true;
  in.gameplay_camera = true;
  return in;
}

void TestGate() {
  Check(ShouldScale(Gameplay()), "gameplay scales");
  FovInputs in = Gameplay();
  in.in_level = false;
  Check(!ShouldScale(in), "the front end keeps its FOV (75)");
  in = Gameplay();
  in.gameplay_camera = false;
  Check(!ShouldScale(in), "no player camera (a cutscene): the cutscene's FOV");
  in.paused = true;
  Check(ShouldScale(in), "a pause or popup over gameplay keeps the scaled view");
  in.cutscene = true;
  Check(!ShouldScale(in), "but a pause during a cutscene keeps the cutscene's FOV");
  in = Gameplay();
  in.cutscene = true;
  Check(ShouldScale(in), "the player camera wins while a cutscene manager lingers after its end");
  in = Gameplay();
  in.game_fov = 70.0;
  Check(!ShouldScale(in), "the cutscene's 70 is never scaled, even on the frame it starts");
  in.game_fov = 75.0;
  Check(!ShouldScale(in), "nor the front end's 75");
  in.game_fov = 48.0;
  Check(ShouldScale(in), "zoom (narrower) is scaled");
}

}  // namespace

int main() {
  TestScale();
  TestGate();
  if (g_failures == 0) {
    std::printf("fov_logic_test: all passed\n");
  }
  return g_failures == 0 ? 0 : 1;
}
