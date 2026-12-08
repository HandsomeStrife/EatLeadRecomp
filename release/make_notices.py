#!/usr/bin/env python3
"""Builds THIRD_PARTY_NOTICES.txt from the licence files of the ReXGlue SDK checkout and port/thirdparty.

Usage: make_notices.py <rexglue-sdk checkout> <repo root>
"""
import pathlib
import sys

sdk = pathlib.Path(sys.argv[1])
repo = pathlib.Path(sys.argv[2])

# (name, what it is, licence file). Order: the runtime first, then what the port vendors.
ENTRIES = [
    ("ReXGlue SDK v0.13.1 with this project's patches (includes code derived from Xenia)",
     "Recompilation runtime", sdk / "LICENSE"),
    ("Dear ImGui", "UI", sdk / "thirdparty/imgui/LICENSE.txt"),
    ("SDL 3", "Window, input, audio", sdk / "thirdparty/sdl3/LICENSE.txt"),
    ("spdlog", "Logging", sdk / "thirdparty/spdlog/LICENSE"),
    ("FFmpeg (XMA audio decoding)", "Audio decoding", sdk / "thirdparty/FFmpeg/LICENSE.md"),
    ("FFmpeg: GNU LGPL v2.1", "Licence text referenced above", sdk / "thirdparty/FFmpeg/COPYING.LGPLv2.1"),
    ("libmspack (LZX)", "Decompression", sdk / "docs/licenses/../../thirdparty/libmspack/libmspack/COPYING.LIB"),
    ("excrypt", "XEX crypto", sdk / "thirdparty/excrypt/LICENSE"),
    ("SIMDe", "SIMD portability", sdk / "thirdparty/simde/COPYING"),
    ("TLSF", "Allocator", sdk / "docs/licenses/tlsf/LICENSE"),
    ("stb", "Image decoding", sdk / "docs/licenses/stb/LICENSE"),
    ("DXBC (from Microsoft DirectX Shader Compiler)", "Shader container", sdk / "docs/licenses/dxbc/LICENSE"),
    ("DirectX Shader Compiler", "Shader tools", sdk / "docs/licenses/dxc/LICENSE.TXT"),
    ("RenderDoc API header", "Debugging hook", sdk / "docs/licenses/renderdoc/LICENSE"),
    ("Vulkan Memory Allocator", "Vulkan backend", sdk / "thirdparty/VulkanMemoryAllocator/LICENSE.txt"),
    ("glslang", "Vulkan backend", sdk / "thirdparty/glslang/LICENSE.txt"),
    ("Vulkan Loader headers", "Vulkan backend", sdk / "docs/licenses/Vulkan-Loader/LICENSE.txt"),
    ("AMD FidelityFX Contrast Adaptive Sharpening (CAS)", "Presenter sharpening, compiled shaders in the SDK",
     sdk / "docs/licenses/FidelityFX-CAS/LICENSE.txt"),
    ("AMD FidelityFX Super Resolution 1 (FSR 1: EASU and RCAS)", "Presenter upscaling, compiled shaders in the SDK",
     sdk / "docs/licenses/FidelityFX-FSR/license.txt"),
    ("Tracy (client)", "Profiler hooks", sdk / "thirdparty/tracy/LICENSE"),
    ("CLI11", "Command line", sdk / "thirdparty/cli11/LICENSE"),
    ("ProggyClean font", "UI font", sdk / "docs/licenses/ProggyFonts/LICENSE"),
    ("xxHash", "Hashing (port)", repo / "port/thirdparty/xxhash/LICENSE"),
    ("toml++", "Config files (port)", repo / "port/thirdparty/tomlplusplus/LICENSE"),
    ("Monocypher", "Update signature checks (port)", repo / "port/thirdparty/monocypher/LICENCE.md"),
    ("miniz", "Reading update packages (port)", repo / "port/thirdparty/miniz/LICENSE"),
]

out = [
    "Third-party notices for EatLeadRecomp",
    "=" * 38,
    "",
    "EatLeadRecomp itself is MIT licensed (see LICENSE). It includes or links the components below.",
    "Eat Lead: The Return of Matt Hazard is not included; players supply their own disc.",
    "",
]
missing = []
for name, what, path in ENTRIES:
    path = path.resolve()
    if not path.is_file():
        missing.append(f"{name}: {path}")
        continue
    out += ["-" * 78, f"{name} ({what})", "-" * 78, "", path.read_text(encoding="utf-8", errors="replace").rstrip(), ""]
if missing:
    sys.exit("missing licence files:\n  " + "\n  ".join(missing))
(repo / "THIRD_PARTY_NOTICES.txt").write_text("\n".join(out) + "\n", encoding="utf-8")
print(f"wrote {len(ENTRIES)} notices")
