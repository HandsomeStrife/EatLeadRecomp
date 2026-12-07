// eatlead - boot straight to the title screen (eatlead.skip_intro).
// See notes/qol-flow.md, section a.

#include "generated/default/eatlead_funcs.h"

#include <algorithm>
#include <array>
#include <string>
#include <string_view>

#include <rex/logging/log_category.h>
#include <rex/memory/mapped_ptr.h>
#include <rex/ppc/hook.h>

#include "eatlead_settings.h"

namespace eatlead::skip_intro {

namespace {

// The boot movies the "Intro Movies" script graph plays before the title screen. The attract loop
// and story movies (Attract, Intro) are not in the list.
constexpr std::array<std::string_view, 4> kIntroMovies = {"Legal", "D3_Logo", "VCS_VE_Logo",
                                                          "Dolby"};

// PlayMovie's result for a movie that played to the end. The script then moves to its next node.
constexpr u32 kMoviePlayed = 1;

std::string ReadGuestString(u8* base, u32 addr, size_t max_len = 64) {
  std::string out;
  const char* p = rex::memory::GuestPtr<const char*>(base, addr);
  for (size_t i = 0; i < max_len && p[i]; ++i) {
    out.push_back(p[i]);
  }
  return out;
}

bool IsIntroMovie(std::string_view name) {
  for (std::string_view movie : kIntroMovies) {
    if (name.size() == movie.size() &&
        std::equal(name.begin(), name.end(), movie.begin(), [](char a, char b) {
          return (a | 0x20) == (b | 0x20);
        })) {
      return true;
    }
  }
  return false;
}

}  // namespace

}  // namespace eatlead::skip_intro

using namespace eatlead::skip_intro;

// PlayMovie(world, name, skippable, ...): opens Movies\<name>.wmv and runs the movie loop. Returning
// before it starts leaves none of its paired begin/end calls half done.
REX_HOOK_RAW(sub_8225D958) {
  const std::string name = ctx.r4.u32 != 0 ? ReadGuestString(base, ctx.r4.u32) : std::string();
  if (eatlead::Settings().skip_intro.Get() && IsIntroMovie(name)) {
    REXLOG_INFO("eatlead: skip_intro: skipped movie {}", name);
    ctx.r3.u64 = kMoviePlayed;
    return;
  }
  REXLOG_INFO("eatlead: playing movie {}", name);
  __imp__sub_8225D958(ctx, base);
  REXLOG_INFO("eatlead: movie {} returned {}", name, ctx.r3.u32);
}
