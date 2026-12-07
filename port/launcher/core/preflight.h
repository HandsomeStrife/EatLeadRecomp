// eatlead launcher - can this PC run the game? Windows version, graphics card, driver, disk space

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace eatlead::launcher {

struct GpuInfo {
  std::string name;
  uint32_t vendor_id = 0;
  uint64_t driver_version = 0;  ///< The four-part UMD version packed 16:16:16:16.
  uint64_t video_memory = 0;
  bool d3d12 = false;           ///< A D3D12 device (feature level 11_0) could be created.
  bool software = false;        ///< Microsoft Basic Render Driver: no real driver installed.

  std::string DriverText() const;  ///< "32.0.15.6094", or NVIDIA style "560.94".
};

struct SystemInfo {
  std::string os;            ///< "Windows 11 (build 22631)".
  uint32_t os_build = 0;
  bool os_supported = true;
  std::string cpu;
  uint64_t memory = 0;
  std::vector<GpuInfo> gpus;
  bool gpus_checked = false;  ///< False where graphics aren't probed (Linux): no GPU verdict.
};

SystemInfo CollectSystemInfo();

enum class Severity { kOk, kWarning, kBlocking };

struct PreflightIssue {
  Severity severity = Severity::kOk;
  std::string headline;  ///< Plain English.
  std::string detail;    ///< What to do next.
  std::string link;      ///< An https page that helps (driver download), or empty.
  std::string link_label;
};

/** Plain-English problems found in the system info. Empty when all is well. */
std::vector<PreflightIssue> Preflight(const SystemInfo& info);

/** True when a vendor's driver looks old enough to cause trouble (heuristic, see .cpp). */
bool IsDriverOutdated(const GpuInfo& gpu);

}  // namespace eatlead::launcher
