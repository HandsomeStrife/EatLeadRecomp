# Builds the pinned ReXGlue SDK submodule (third_party\rexglue-sdk) and installs it to
# third_party\rexglue-sdk\out\install\<preset>, the prefix port\CMakeLists.txt looks in.
#
# Usage: powershell -ExecutionPolicy Bypass -File scripts\build-sdk.ps1 [-Preset win-amd64] [-Jobs 12]
# Needs Visual Studio 2026 (Build Tools are enough) with the C++ workload and the Clang components.
param([string]$Preset = 'win-amd64', [int]$Jobs = [Environment]::ProcessorCount)
$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent $PSScriptRoot
$sdk = Join-Path $root 'third_party\rexglue-sdk'

$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -version '[18.0,19.0)' `
  -products * -requires Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath |
  Select-Object -First 1
if (-not $vs) { throw 'No Visual Studio 2026 instance with the Clang component' }
& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null

function Invoke-Checked([scriptblock]$Command) {
  & $Command
  if ($LASTEXITCODE -ne 0) { throw "failed (exit $LASTEXITCODE): $Command" }
}

Invoke-Checked { git -C $root submodule update --init --recursive third_party/rexglue-sdk }
Push-Location $sdk
try {
  Invoke-Checked { cmake --preset $Preset }
  Invoke-Checked { cmake --build "out/build/$Preset" --config Release --target install -j $Jobs }
} finally {
  Pop-Location
}

# The SDK install registers its prefix in the CMake user package registry. The port never reads the
# registry, so remove the entry instead of leaving another SDK for unrelated builds to pick up.
$prefix = (Resolve-Path (Join-Path $sdk "out\install\$Preset")).Path
$key = 'HKCU:\Software\Kitware\CMake\Packages\rexglue'
if (Test-Path $key) {
  foreach ($name in (Get-Item $key).Property) {
    $value = (Get-ItemPropertyValue $key $name) -replace '/', '\'
    if ($value.TrimEnd('\') -ieq $prefix.TrimEnd('\')) {
      Remove-ItemProperty $key $name
      "Removed the CMake package registry entry for $prefix"
    }
  }
}
"ReXGlue SDK $(git -C $sdk describe --tags --long) installed to $prefix"
