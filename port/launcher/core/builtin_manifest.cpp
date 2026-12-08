// eatlead launcher - the manifest compiled into the exe

#include <cstdlib>
#include <string_view>

#include "disc_manifest.h"

namespace eatlead::launcher {

namespace {

constexpr unsigned char kManifestBytes[] = {
#include "disc_manifest_data.inc"
};

}  // namespace

const DiscManifest& BuiltinManifest() {
  static const DiscManifest manifest = [] {
    auto parsed = DiscManifest::Parse(std::string_view(
        reinterpret_cast<const char*>(kManifestBytes), sizeof(kManifestBytes)));
    if (!parsed) std::abort();  // A build error: the release tests parse it too.
    return std::move(*parsed);
  }();
  return manifest;
}

}  // namespace eatlead::launcher
