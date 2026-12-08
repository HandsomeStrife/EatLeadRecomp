// eatlead launcher - preflight checks

#include "preflight.h"

#include <algorithm>
#include <format>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <d3d12.h>
#include <dxgi1_4.h>
#else
#include <fstream>
#include <sys/utsname.h>
#include <unistd.h>
#endif

namespace eatlead::launcher {

namespace {

constexpr uint32_t kNvidia = 0x10DE;
constexpr uint32_t kAmd = 0x1002;
constexpr uint32_t kIntel = 0x8086;
constexpr uint32_t kMicrosoft = 0x1414;
// Windows 10 1909. Older builds lack D3D12 features the renderer relies on.
constexpr uint32_t kMinimumBuild = 18363;

uint16_t Part(uint64_t version, int index) { return static_cast<uint16_t>(version >> (48 - 16 * index)); }

/** NVIDIA's public number: 32.0.15.6094 -> 560.94 (last digit of part 3, then part 4). */
uint32_t NvidiaVersionTimes100(uint64_t version) {
  return (Part(version, 2) % 10) * 10000 + Part(version, 3);
}

std::string DriverPage(uint32_t vendor) {
  switch (vendor) {
    case kNvidia: return "https://www.nvidia.com/en-us/drivers/";
    case kAmd: return "https://www.amd.com/en/support/download/drivers.html";
    case kIntel: return "https://www.intel.com/content/www/us/en/support/detect.html";
    default: return "";
  }
}

std::string VendorName(uint32_t vendor) {
  switch (vendor) {
    case kNvidia: return "NVIDIA";
    case kAmd: return "AMD";
    case kIntel: return "Intel";
    default: return "your graphics card maker";
  }
}

#ifdef _WIN32
std::string Narrow(const wchar_t* text) {
  const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
  std::string out(static_cast<size_t>(std::max(length, 1)) - 1, '\0');
  WideCharToMultiByte(CP_UTF8, 0, text, -1, out.data(), length, nullptr, nullptr);
  return out;
}

void CollectWindows(SystemInfo& info) {
  using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOW*);
  OSVERSIONINFOW version{};
  version.dwOSVersionInfoSize = sizeof(version);
  if (auto rtl = reinterpret_cast<RtlGetVersionFn>(
          GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion"))) {
    rtl(&version);
  }
  info.os_build = version.dwBuildNumber;
  const bool eleven = version.dwMajorVersion >= 10 && version.dwBuildNumber >= 22000;
  info.os = version.dwMajorVersion >= 10
                ? std::format("Windows {} (build {})", eleven ? 11 : 10, version.dwBuildNumber)
                : std::format("Windows {}.{} (build {})", version.dwMajorVersion, version.dwMinorVersion,
                              version.dwBuildNumber);
  info.os_supported = version.dwMajorVersion >= 10 && version.dwBuildNumber >= kMinimumBuild;

  MEMORYSTATUSEX memory{};
  memory.dwLength = sizeof(memory);
  if (GlobalMemoryStatusEx(&memory)) info.memory = memory.ullTotalPhys;

  HKEY key;
  if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", 0,
                    KEY_READ, &key) == ERROR_SUCCESS) {
    wchar_t name[256] = {};
    DWORD size = sizeof(name) - sizeof(wchar_t);
    if (RegQueryValueExW(key, L"ProcessorNameString", nullptr, nullptr,
                         reinterpret_cast<BYTE*>(name), &size) == ERROR_SUCCESS) {
      info.cpu = Narrow(name);
    }
    RegCloseKey(key);
  }

  // DXGI and D3D12 are loaded at run time, so a PC without them still gets a clear message.
  HMODULE dxgi = LoadLibraryW(L"dxgi.dll");
  HMODULE d3d12 = LoadLibraryW(L"d3d12.dll");
  using CreateFactoryFn = HRESULT(WINAPI*)(REFIID, void**);
  auto create_factory =
      dxgi ? reinterpret_cast<CreateFactoryFn>(GetProcAddress(dxgi, "CreateDXGIFactory1")) : nullptr;
  auto create_device = d3d12 ? reinterpret_cast<PFN_D3D12_CREATE_DEVICE>(
                                   GetProcAddress(d3d12, "D3D12CreateDevice"))
                             : nullptr;
  IDXGIFactory1* factory = nullptr;
  if (create_factory && SUCCEEDED(create_factory(__uuidof(IDXGIFactory1), reinterpret_cast<void**>(&factory)))) {
    IDXGIAdapter1* adapter = nullptr;
    for (UINT i = 0; factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
      DXGI_ADAPTER_DESC1 desc{};
      adapter->GetDesc1(&desc);
      GpuInfo gpu;
      gpu.name = Narrow(desc.Description);
      gpu.vendor_id = desc.VendorId;
      gpu.video_memory = desc.DedicatedVideoMemory;
      gpu.software = (desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) || desc.VendorId == kMicrosoft;
      LARGE_INTEGER umd{};
      if (SUCCEEDED(adapter->CheckInterfaceSupport(__uuidof(IDXGIDevice), &umd))) {
        gpu.driver_version = static_cast<uint64_t>(umd.QuadPart);
      }
      if (create_device) {
        gpu.d3d12 = SUCCEEDED(create_device(adapter, D3D_FEATURE_LEVEL_11_0, __uuidof(ID3D12Device), nullptr));
      }
      adapter->Release();
      info.gpus.push_back(std::move(gpu));
    }
    factory->Release();
    info.gpus_checked = true;
  }
  if (d3d12) FreeLibrary(d3d12);
  if (dxgi) FreeLibrary(dxgi);
}
#else
void CollectPosix(SystemInfo& info) {
  utsname name{};
  if (uname(&name) == 0) info.os = std::format("{} {}", name.sysname, name.release);
  info.memory = static_cast<uint64_t>(sysconf(_SC_PHYS_PAGES)) * static_cast<uint64_t>(sysconf(_SC_PAGE_SIZE));
  std::ifstream cpuinfo("/proc/cpuinfo");
  for (std::string line; std::getline(cpuinfo, line);) {
    if (line.starts_with("model name")) {
      info.cpu = line.substr(line.find(':') + 2);
      break;
    }
  }
}
#endif

}  // namespace

std::string GpuInfo::DriverText() const {
  if (driver_version == 0) return "unknown";
  if (vendor_id == kNvidia) {
    const uint32_t v = NvidiaVersionTimes100(driver_version);
    return std::format("{}.{:02}", v / 100, v % 100);
  }
  return std::format("{}.{}.{}.{}", Part(driver_version, 0), Part(driver_version, 1),
                     Part(driver_version, 2), Part(driver_version, 3));
}

bool IsDriverOutdated(const GpuInfo& gpu) {
  if (gpu.driver_version == 0) return false;
  switch (gpu.vendor_id) {
    // Heuristics: roughly two years old or more. A wrong guess only shows a warning with a link.
    case kNvidia: return NvidiaVersionTimes100(gpu.driver_version) < 53100;  // 531.xx, March 2023.
    case kAmd: return Part(gpu.driver_version, 0) < 31;                      // 31.0.x since 2022.
    case kIntel: return Part(gpu.driver_version, 0) < 31;                    // 31.0.101.x since 2022.
    default: return false;
  }
}

SystemInfo CollectSystemInfo() {
  SystemInfo info;
#ifdef _WIN32
  CollectWindows(info);
#else
  CollectPosix(info);
#endif
  return info;
}

std::vector<PreflightIssue> Preflight(const SystemInfo& info) {
  std::vector<PreflightIssue> issues;
  if (!info.os_supported) {
    issues.push_back({Severity::kBlocking, "This version of Windows is too old.",
                      std::format("You have {}. The game needs Windows 10 (version 1909 or newer) or "
                                  "Windows 11, 64-bit. Run Windows Update, then try again.",
                                  info.os),
                      "", ""});
  }
  if (!info.gpus_checked) return issues;
  const GpuInfo* best = nullptr;
  for (const GpuInfo& gpu : info.gpus) {
    if (gpu.d3d12 && !gpu.software && (!best || gpu.video_memory > best->video_memory)) best = &gpu;
  }
  if (!best) {
    const bool only_software =
        !info.gpus.empty() && std::all_of(info.gpus.begin(), info.gpus.end(), [](const GpuInfo& g) { return g.software; });
    issues.push_back(
        {Severity::kBlocking,
         only_software ? "Your graphics driver isn't installed." : "Your graphics card can't run this game.",
         only_software ? "Windows is using its basic display driver. Install the driver for your graphics "
                         "card from its maker's website, restart, then try again."
                       : "The game needs a graphics card that supports DirectX 12. If you have one, "
                         "update its driver and try again.",
         "https://support.microsoft.com/en-us/windows/update-drivers-manually-in-windows-ec62f46c-ff14-c91d-eead-d7126dc1f7b6",
         "How to update drivers"});
  } else if (IsDriverOutdated(*best)) {
    issues.push_back({Severity::kWarning, "Your graphics driver is out of date.",
                      std::format("{} is using driver {}. Old drivers can cause crashes or missing "
                                  "graphics. Download the latest one from {}, install it, then "
                                  "restart.",
                                  best->name, best->DriverText(), VendorName(best->vendor_id)),
                      DriverPage(best->vendor_id), "Get the latest driver"});
  }
  return issues;
}

}  // namespace eatlead::launcher
