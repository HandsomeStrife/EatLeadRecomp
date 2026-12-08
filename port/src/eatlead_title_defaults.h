// eatlead - the port's shipping values for SDK settings, set at the title layer by main.cpp and
// used by the PC Settings menu as "Default" (the SDK's own Reset goes to the SDK's default, see
// notes/review-sdk.md D3).

#pragma once

#include <string_view>
#include <utility>

namespace eatlead {

// Shipping graphics defaults, chosen by the depth-bias A/B (notes/depthbias.md). They are set at
// the title layer, so the player's config file, the environment and the command line still
// override them, and a saved config leaves them out. Settings of a driver that is not loaded
// (gpu.d3d12 on Linux) wait unused. eatlead.fps already defaults to 60.
inline constexpr std::pair<std::string_view, std::string_view> kTitleSettingDefaults[] = {
    // Host render targets with the decal polygon offset in the pixel shader: fixes the label
    // flicker like ROV does, with fast pipeline creation and fixed-function blending.
    {"gpu.d3d12.render_target_path", "rtv"},
    {"gpu.xenos.depth_bias_shader_offset", "true"},
    // 2x2 internal resolution (supersampled 1080p), 16x anisotropic filtering.
    {"gpu.resolution_scale_x", "2"},
    {"gpu.resolution_scale_y", "2"},
    {"gpu.anisotropic_override", "5"},
    // Room for the resolution-scaled render-to-texture resolves.
    {"gpu.xenos.texture_cache_memory_limit_render_to_texture", "128"},
    // Hold the title while its stored pipelines are created, behind the "Optimising shaders"
    // screen (notes/precompile-interface.md).
    {"gpu.xenos.precompile_hold_title", "true"},
};

}  // namespace eatlead
