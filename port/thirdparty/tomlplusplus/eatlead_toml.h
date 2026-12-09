// The port's only way into toml++ (ours, not part of toml++). toml++ is header only, so every file
// that includes it must see the same configuration: two modes in one program let the linker mix
// inline code built for different layouts, which corrupted warm.toml writes and aborted the game
// (notes/bugs.md, I1). The mode comes from the build, TOML_EXCEPTIONS=0 on each target that gets this
// folder, and this refuses to compile without it.
// port/tests/toml_config_test.sh forbids including toml.hpp anywhere else and defining any TOML_
// macro outside this file; port/tests/toml_binary_check.sh checks the built binaries.
#pragma once

#if !defined(TOML_EXCEPTIONS) || TOML_EXCEPTIONS != 0
#error "toml++ needs TOML_EXCEPTIONS=0 here: add target_compile_definitions(<target> PRIVATE TOML_EXCEPTIONS=0) (notes/bugs.md, I1)"
#endif

#include "toml.hpp"
