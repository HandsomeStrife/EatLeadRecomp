<#
.SYNOPSIS
  Builds, checks, packages and signs an EatLeadRecomp release. Publishes it only with -Publish.

.DESCRIPTION
  Run on the Windows build PC, from a copy of the repository that has the game disc extracted to
  game\disc (the XEX never leaves this PC). Everything ends up in release\out\<version>\:

    EatLeadSetup.exe                     the installer players download
    EatLeadRecomp-<version>-win-x64.zip  the portable copy, also the updater's package
    update.toml, update.toml.minisig     the signed update manifest
    SHA256SUMS, SHA256SUMS.minisig       checksums for people verifying by hand
    notes.md                             this version's CHANGELOG section
    private\                             PDBs and logs for crash reports: NEVER uploaded

  Without -Publish nothing leaves the PC. -Publish never rebuilds: it checks the files in
  out\<version> (checksums, signatures, the version built into eatlead.exe) and uploads exactly
  those. It creates the GitHub release (marked
  pre-release for versions like 0.1.0-playtest.1) and refreshes the "beta-channel" feed that
  playtest builds check for updates. It asks you to type the version first.

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File release\release.ps1 -Version 0.1.0-playtest.1
  powershell -ExecutionPolicy Bypass -File release\release.ps1 -Version 0.1.0-playtest.1 -Publish -Commit <sha>
#>
param(
  [Parameter(Mandatory = $true)] [string]$Version,
  [string]$MinFrom = '0.0.0',
  [int]$Jobs = 12,
  [switch]$SkipBuild,
  [switch]$Publish,
  [switch]$AllowUnsigned,
  [string]$Commit = '',
  [string]$Repo = 'HandsomeStrife/EatLeadRecomp'
)

$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Out = Join-Path $PSScriptRoot "out\$Version"
$Stage = Join-Path $Out 'stage'
$Private = Join-Path $Out 'private'
$BuildDir = Join-Path $Root 'port\out\build\release'
# SHA-256 of the default.xex the port is recompiled from (USA/Europe, title 445007EB).
$ExpectedXex = 'db6d54b1524c1b8ed0555afae750f1eedf5f6f903489ec49ac701ecdf66b8a66'

function Step([string]$Text) { Write-Host ''; Write-Host "== $Text" -ForegroundColor Cyan }
function Fail([string]$Text) { Write-Host "RELEASE STOPPED: $Text" -ForegroundColor Red; exit 1 }
function Ok([string]$Text) { Write-Host "   $Text" -ForegroundColor Green }

# --- Preflight -----------------------------------------------------------------------------------
Step "Checking $Version"
if ($Version -notmatch '^\d+\.\d+\.\d+(-[0-9A-Za-z.-]+)?$') { Fail "'$Version' is not a version like 0.1.0 or 0.1.0-playtest.1" }
$Prerelease = $Version.Contains('-')
$Channel = if ($Prerelease) { 'beta' } else { 'stable' }
if ($Publish -and $AllowUnsigned) { Fail '-AllowUnsigned is for dry runs; a published release must be signed' }

# Release output, keys, PDBs and map files must never be in git (see .gitignore).
if (Test-Path (Join-Path $Root '.git')) {
  if (-not (Get-Command git -ErrorAction SilentlyContinue)) { Fail 'git is needed to check nothing secret is tracked' }
  $ErrorActionPreference = 'Continue'
  $tracked = & git -C $Root ls-files -- 'release/out' '*.key' '*.pdb' '*.map' '*.minisig' 2>$null
  $ErrorActionPreference = 'Stop'
  if ($LASTEXITCODE -ne 0) { Fail "can't list the files git tracks in $Root" }
  $tracked = $tracked | Where-Object { $_ -notlike 'port/launcher/tests/vectors/*' }
  if ($tracked) { $tracked | ForEach-Object { Write-Host "   tracked: $_" }; Fail 'release output, keys or debug files are tracked in git; remove them first' }
}

$Changelog = Join-Path $Root 'CHANGELOG.md'
if (-not (Test-Path $Changelog)) { Fail 'CHANGELOG.md is missing' }
$lines = Get-Content $Changelog -Encoding UTF8
$start = -1
for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -like "## `[$Version`]*") { $start = $i; break } }
if ($start -lt 0) { Fail "CHANGELOG.md has no '## [$Version]' section" }
$notes = New-Object System.Collections.Generic.List[string]
for ($i = $start + 1; $i -lt $lines.Count -and $lines[$i] -notlike '## `[*'; $i++) { $notes.Add($lines[$i]) }
$NotesText = ($notes -join "`n").Trim()
if (-not $NotesText) { Fail "The CHANGELOG section for $Version is empty" }
Ok 'CHANGELOG section found'

$Xex = Join-Path $Root 'game\disc\default.xex'
if (-not (Test-Path $Xex)) { Fail "No game\disc\default.xex (extract your disc there first)" }
if ((Get-FileHash $Xex -Algorithm SHA256).Hash.ToLower() -ne $ExpectedXex) { Fail 'game\disc\default.xex is not the supported version' }
Ok 'default.xex is the supported version'

$PublicKey = Join-Path $PSScriptRoot 'minisign.pub'
if (Test-Path $PublicKey) {
  $keyLine = (Get-Content $PublicKey | Where-Object { $_ -and $_ -notlike 'untrusted comment:*' } | Select-Object -First 1).Trim()
  $keyBytes = [Convert]::FromBase64String($keyLine)
  if ($keyBytes.Length -ne 42 -or $keyBytes[0] -ne 0x45 -or $keyBytes[1] -ne 0x64) {
    Fail 'release\minisign.pub is not an Ed25519 minisign key. Make it with: minisign -G -E (minisign 2.x defaults to a key type the updater does not read)'
  }
  Ok 'release key present (Ed25519)'
} elseif (-not $AllowUnsigned) {
  Fail 'release\minisign.pub is missing. Without it the build cannot check for updates. See release\RELEASING.md'
} else {
  Write-Host '   WARNING: no release key; this build will not be able to update itself' -ForegroundColor Yellow
}

# --- Toolchain -----------------------------------------------------------------------------------
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -version '[18.0,19.0)' -products * -requires Microsoft.VisualStudio.Component.VC.Llvm.Clang -property installationPath | Select-Object -First 1
if (-not $vs) { Fail 'Visual Studio 2026 (Build Tools) with the Clang component is needed' }
$iscc = @((Join-Path $Root 'tools\innosetup\ISCC.exe'), "${env:ProgramFiles(x86)}\Inno Setup 6\ISCC.exe", "$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe") |
  Where-Object { Test-Path $_ } | Select-Object -First 1
if (-not $iscc) { Fail 'Inno Setup 6 (ISCC.exe) not found; see release\RELEASING.md' }
$minisign = @((Join-Path $Root 'tools\minisign\minisign.exe')) + @((Get-Command minisign -ErrorAction SilentlyContinue | ForEach-Object Source)) |
  Where-Object { $_ -and (Test-Path $_) } | Select-Object -First 1
if (-not $minisign -and -not $AllowUnsigned) { Fail 'minisign not found; see release\RELEASING.md' }

& "$vs\Common7\Tools\Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation | Out-Null
# Windows PowerShell 5.1 turns redirected stderr from native tools into terminating errors under
# 'Stop'. Every native step below checks $LASTEXITCODE instead.
$ErrorActionPreference = 'Continue'

$DiscTool = Join-Path $BuildDir 'launcher\Release\eatlead-disc-tool.exe'
$ZipName = "EatLeadRecomp-$Version-win-x64.zip"
$NotesFile = Join-Path $Out 'notes.md'

# Windows PowerShell 5.1's 'Set-Content -Encoding UTF8' writes a byte-order mark. In notes.md it
# would reach update.toml's notes string, and the updater would show it to players.
function Write-Utf8NoBom([string]$Path, [string]$Text) {
  [IO.File]::WriteAllText($Path, $Text, (New-Object Text.UTF8Encoding $false))
}
function Assert-NoBom([string]$Path) {
  $bytes = [IO.File]::ReadAllBytes($Path)
  for ($i = 0; $i + 2 -lt $bytes.Length; $i++) {
    if ($bytes[$i] -eq 0xEF -and $bytes[$i + 1] -eq 0xBB -and $bytes[$i + 2] -eq 0xBF) {
      Fail "$(Split-Path $Path -Leaf) contains a UTF-8 byte-order mark (at byte $i); players would see it in the update notes"
    }
  }
}

function Get-ExeVersion([string]$Exe) {
  $v = & $DiscTool exe-version $Exe
  if ($LASTEXITCODE -ne 0) { return '' }
  return "$v".Trim()
}

function Publish-Release {
  Step "Publishing $Version to github.com/$Repo"
  if (-not (Get-Command gh -ErrorAction SilentlyContinue)) { Fail 'the GitHub CLI (gh) is needed to publish' }
  if (-not $Commit) {
    $Commit = (& git -C $Root rev-parse HEAD 2>$null)
    if (-not $Commit) { Fail 'pass -Commit <sha>: this folder is not a git checkout' }
  }
  foreach ($f in 'update.toml.minisig', 'SHA256SUMS.minisig') { if (-not (Test-Path (Join-Path $Out $f))) { Fail "$f is missing" } }
  $answer = Read-Host "Type $Version to publish it (commit $Commit)"
  if ($answer -ne $Version) { Fail 'not confirmed' }
  $assets = 'EatLeadSetup.exe', $ZipName, 'update.toml', 'update.toml.minisig', 'SHA256SUMS', 'SHA256SUMS.minisig' | ForEach-Object { Join-Path $Out $_ }
  $title = if ($Prerelease) { "Eat Lead PC port $Version (playtest)" } else { "Eat Lead PC port $Version" }
  $flags = @('--repo', $Repo, '--target', $Commit, '--title', $title, '--notes-file', $NotesFile)
  if ($Prerelease) { $flags += '--prerelease' }
  & gh release create "v$Version" @assets @flags
  if ($LASTEXITCODE -ne 0) { Fail 'gh release create failed' }
  if ($Prerelease) {
    # Playtest builds look for updates here (GitHub's "latest" link skips pre-releases).
    & gh release view beta-channel --repo $Repo *> $null
    if ($LASTEXITCODE -ne 0) {
      & gh release create beta-channel --repo $Repo --target $Commit --prerelease --title 'Playtest update feed' `
        --notes 'Used by playtest builds to find updates. Download the installer from the newest playtest release, not from here.'
      if ($LASTEXITCODE -ne 0) { Fail 'could not create the beta-channel release' }
    }
    & gh release upload beta-channel (Join-Path $Out 'update.toml') (Join-Path $Out 'update.toml.minisig') --repo $Repo --clobber
    if ($LASTEXITCODE -ne 0) { Fail 'could not update the beta-channel feed' }
  }
  Ok "published: https://github.com/$Repo/releases/tag/v$Version"
}

if ($Publish) {
  # --- Publish exactly what was built and tested (no rebuild) ------------------------------------
  Step "Checking the tested files in $Out"
  if (-not (Test-Path $DiscTool)) { Fail "no $DiscTool (build this version first, without -Publish)" }
  $assetNames = 'EatLeadSetup.exe', $ZipName, 'update.toml', 'update.toml.minisig', 'SHA256SUMS', 'SHA256SUMS.minisig'
  foreach ($f in $assetNames + 'notes.md') { if (-not (Test-Path (Join-Path $Out $f))) { Fail "$f is missing; run without -Publish first" } }
  foreach ($line in Get-Content (Join-Path $Out 'SHA256SUMS')) {
    $hash, $name = $line -split '\s+', 2
    if ((Get-FileHash (Join-Path $Out $name) -Algorithm SHA256).Hash.ToLower() -ne $hash) { Fail "$name changed since it was signed" }
  }
  foreach ($f in 'update.toml', 'SHA256SUMS') {
    & $DiscTool verify-sig $PublicKey (Join-Path $Out $f) (Join-Path $Out "$f.minisig")
    if ($LASTEXITCODE -ne 0) { Fail "$f.minisig doesn't verify against release\minisign.pub" }
  }
  foreach ($f in 'notes.md', 'update.toml') { Assert-NoBom (Join-Path $Out $f) }
  $toml = Get-Content (Join-Path $Out 'update.toml') -Raw
  if ($toml -notmatch "version = '$([regex]::Escape($Version))'") { Fail "update.toml is not for $Version" }
  $exe = Join-Path $Stage 'eatlead.exe'
  if ((Get-ExeVersion $exe) -ne $Version) { Fail "the staged eatlead.exe was built as '$(Get-ExeVersion $exe)', not $Version" }
  if ($toml -notmatch (Get-FileHash $exe -Algorithm SHA256).Hash.ToLower()) { Fail 'the staged eatlead.exe is not the one in update.toml' }
  Ok 'the files match what was built, signed and tested'
  Publish-Release
  exit 0
}

# --- Build ---------------------------------------------------------------------------------------
New-Item -ItemType Directory -Force -Path $Out, $Private | Out-Null
if (-not $SkipBuild) {
  Step "Building $Version (a few minutes)"
  Push-Location (Join-Path $Root 'port')
  try {
    if (Test-Path $BuildDir) { Remove-Item -Recurse -Force $BuildDir }
    & cmake --preset win-amd64 -B $BuildDir "-DEATLEAD_VERSION=$Version" *> (Join-Path $Private 'configure.log')
    if ($LASTEXITCODE -ne 0) { Fail "configure failed; see $Private\configure.log" }
    & cmake --build $BuildDir --config Release -j $Jobs *> (Join-Path $Private 'build.log')
    if ($LASTEXITCODE -ne 0) { Fail "build failed; see $Private\build.log" }
  } finally { Pop-Location }
  Ok 'built'
}
$Bin = Join-Path $BuildDir 'Release'
if (-not (Test-Path "$Bin\eatlead.exe")) { Fail "no $Bin\eatlead.exe" }
if (-not (Test-Path $DiscTool)) { Fail "no $DiscTool" }

# --- Stage ---------------------------------------------------------------------------------------
Step 'Staging the program files'
if (Test-Path $Stage) { Remove-Item -Recurse -Force $Stage }
New-Item -ItemType Directory -Force -Path $Stage | Out-Null
Copy-Item "$Bin\eatlead.exe" $Stage
Get-ChildItem $Bin -Filter *.dll | Copy-Item -Destination $Stage
if (Test-Path "$Bin\gamecontrollerdb.txt") { Copy-Item "$Bin\gamecontrollerdb.txt" $Stage }
Get-ChildItem $Bin -Filter *.pdb | Copy-Item -Destination $Private
# The VC++ runtime, app-local: no separate (admin) redistributable install for players.
$redist = Get-ChildItem "$vs\VC\Redist\MSVC" -Directory | Where-Object { $_.Name -match '^\d' } | Sort-Object Name -Descending | Select-Object -First 1
$crt = Get-ChildItem "$($redist.FullName)\x64" -Directory -Filter 'Microsoft.VC*.CRT' | Select-Object -First 1
if (-not $crt) { Fail 'VC++ redistributable files not found in Visual Studio' }
Get-ChildItem $crt.FullName -Filter *.dll | Copy-Item -Destination $Stage
Copy-Item (Join-Path $Root 'LICENSE') (Join-Path $Stage 'LICENSE.txt')
Copy-Item (Join-Path $Root 'THIRD_PARTY_NOTICES.txt') $Stage
Copy-Item (Join-Path $PSScriptRoot 'README.txt') $Stage
# The shipped pipeline lists and shader recipes (release\shaders\README.md): descriptions and offsets
# only. The wizard rebuilds the shader microcode from the player's own disc.
$ShippedShaders = Join-Path $Stage 'data\shaders'
New-Item -ItemType Directory -Force -Path $ShippedShaders | Out-Null
Get-ChildItem (Join-Path $PSScriptRoot 'shaders') -File | Where-Object { $_.Extension -eq '.xpso' -or $_.Name -eq 'recipes.bin' } |
  Copy-Item -Destination $ShippedShaders
if (-not (Test-Path (Join-Path $ShippedShaders 'recipes.bin'))) { Fail 'release\shaders has no recipes.bin' }
Ok "$((Get-ChildItem $Stage).Count) files, $((Get-ChildItem $ShippedShaders).Count) in data\shaders"

if ((Get-ExeVersion (Join-Path $Stage 'eatlead.exe')) -ne $Version) {
  Fail "eatlead.exe was built as '$(Get-ExeVersion (Join-Path $Stage 'eatlead.exe'))', not $Version (build without -SkipBuild)"
}
Ok "eatlead.exe reports $Version"

# --- Audits --------------------------------------------------------------------------------------
Step 'Checking the shipped pipeline lists match the SDK being shipped'
# Each list's header version must be the storage version of the SDK in third_party\rexglue-sdk:
# max(PipelineDescription::kVersion, the shader translator's Modification::kVersion). A list of
# another version would be discarded by the SDK, and the wizard refuses it.
function Get-SdkVersionAfter([string]$File, [string]$Marker) {
  $text = Get-Content -Raw $File
  $at = $text.IndexOf($Marker)
  if ($at -lt 0) { Fail "no '$Marker' in $File" }
  $m = [regex]::Match($text.Substring($at), 'kVersion\s*=\s*(0x[0-9A-Fa-f]+|\d+)')
  if (-not $m.Success) { Fail "no kVersion after '$Marker' in $File" }
  return [uint32]$m.Groups[1].Value
}
$Gpu = Join-Path $Root 'third_party\rexglue-sdk\src\gpu\xenos'
$SdkVersions = @{
  'd3d12' = [Math]::Max((Get-SdkVersionAfter "$Gpu\d3d12\pipeline_cache.h" 'PipelineDescription, {'),
                        (Get-SdkVersionAfter "$Gpu\pipeline\shader\dxbc_translator.h" 'union Modification {'))
  'vk'    = [Math]::Max((Get-SdkVersionAfter "$Gpu\vulkan\pipeline_cache.h" 'PipelineDescription, {'),
                        (Get-SdkVersionAfter "$Gpu\pipeline\shader\spirv_translator.h" 'union Modification {'))
}
foreach ($list in Get-ChildItem $ShippedShaders -Filter *.xpso) {
  $api = $list.BaseName.Split('.')[-1]
  if (-not $SdkVersions.ContainsKey($api)) { Fail "$($list.Name): unknown API '$api'" }
  # Not $version: PowerShell names ignore case, and that would overwrite the release's $Version.
  $head = [IO.File]::ReadAllBytes($list.FullName)[8..11]
  $listVersion = ([uint32]$head[0] -shl 24) -bor ([uint32]$head[1] -shl 16) -bor ([uint32]$head[2] -shl 8) -bor [uint32]$head[3]
  if ($listVersion -ne $SdkVersions[$api]) {
    Fail ("$($list.Name) is version {0:X8}, the SDK's is {1:X8}: regenerate release\shaders (README.md there)" -f $listVersion, $SdkVersions[$api])
  }
  Ok ("$($list.Name): {0:X8}" -f $listVersion)
}

Step 'Checking nothing from the game is included (shader recipes rebuilt from game\disc)'
# With --game the audit also rebuilds every shipped recipe from the disc and refuses any staged run
# of shader microcode, and checks data\shaders is exactly lists and recipes the port reads.
& $DiscTool audit-stage $Stage --game (Join-Path $Root 'game\disc')
if ($LASTEXITCODE -ne 0) { Fail 'the staged files contain game data, shader microcode or debug files, or the shader lists are wrong (see above)' }

Step 'Checking every DLL the game needs is included or part of Windows'
$readobj = Join-Path $vs 'VC\Tools\Llvm\x64\bin\llvm-readobj.exe'
$shipped = @{}
Get-ChildItem $Stage -Filter *.dll | ForEach-Object { $shipped[$_.Name.ToLower()] = $true }
$missing = New-Object System.Collections.Generic.List[string]
Get-ChildItem $Stage | Where-Object { $_.Extension -in '.exe', '.dll' } | ForEach-Object {
  $file = $_.Name
  & $readobj --coff-imports $_.FullName | Select-String -Pattern '^\s*Name:\s*(\S+\.dll)' | ForEach-Object {
    $dll = $_.Matches[0].Groups[1].Value.ToLower()
    $system = Test-Path (Join-Path $env:SystemRoot "System32\$dll")
    if ($dll -like 'api-ms-win-*' -or $dll -like 'ext-ms-*') { $system = $true }
    if (-not $shipped.ContainsKey($dll) -and -not $system) { $missing.Add("$file needs $dll") }
  }
}
if ($missing.Count) { $missing | Sort-Object -Unique | ForEach-Object { Write-Host "   $_" }; Fail 'some DLLs would be missing on a player PC' }
Ok 'all imports resolved'

# --- Package -------------------------------------------------------------------------------------
Step 'Packaging'
$Zip = Join-Path $Out $ZipName
if (Test-Path $Zip) { Remove-Item $Zip }
Set-Content -Path (Join-Path $Stage 'portable.txt') -Value 'Keeps settings, saves and the game next to eatlead.exe. Delete this file to use AppData instead.' -Encoding ASCII
# Entry names must use '/' (the updater matches them exactly); Compress-Archive on Windows
# PowerShell 5.1 writes '\'.
Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
$archive = [IO.Compression.ZipFile]::Open($Zip, [IO.Compression.ZipArchiveMode]::Create)
try {
  Get-ChildItem $Stage -Recurse -File | ForEach-Object {
    $name = $_.FullName.Substring($Stage.Length + 1).Replace('\', '/')
    [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $_.FullName, $name, [IO.Compression.CompressionLevel]::Optimal) | Out-Null
  }
} finally { $archive.Dispose() }
Remove-Item (Join-Path $Stage 'portable.txt')
Ok $ZipName

& $iscc /Q "/DAppVersion=$Version" "/DStageDir=$Stage" "/DOutputDir=$Out" (Join-Path $PSScriptRoot 'setup.iss')
if ($LASTEXITCODE -ne 0) { Fail 'Inno Setup failed' }
Ok 'EatLeadSetup.exe'

Write-Utf8NoBom $NotesFile $NotesText
$UpdateToml = Join-Path $Out 'update.toml'
$url = "https://github.com/$Repo/releases/download/v$Version/$ZipName"
& $DiscTool make-update $Stage $Zip $Version $MinFrom $Channel $NotesFile $UpdateToml "--url=$url"
if ($LASTEXITCODE -ne 0) { Fail 'update.toml could not be written' }
foreach ($f in $NotesFile, $UpdateToml) { Assert-NoBom $f }
Ok 'notes.md and update.toml have no byte-order mark'

$sums = foreach ($f in 'EatLeadSetup.exe', $ZipName, 'update.toml') {
  "$((Get-FileHash (Join-Path $Out $f) -Algorithm SHA256).Hash.ToLower())  $f"
}
Set-Content -Path (Join-Path $Out 'SHA256SUMS') -Value $sums -Encoding ASCII

# --- Sign ----------------------------------------------------------------------------------------
if ($minisign -and (Test-Path $PublicKey)) {
  # The release key has no password (Dan's choice, RELEASING.md), so this runs unattended.
  Step 'Signing (the release key has no password)'
  $secret = if ($env:EATLEAD_MINISIGN_KEY) { $env:EATLEAD_MINISIGN_KEY } else { Join-Path $env:USERPROFILE '.minisign\minisign.key' }
  foreach ($f in 'update.toml', 'SHA256SUMS') {
    & $minisign -S -s $secret -m (Join-Path $Out $f) -t "EatLeadRecomp $Version $f"
    if ($LASTEXITCODE -ne 0) { Fail "signing $f failed" }
    & $DiscTool verify-sig $PublicKey (Join-Path $Out $f) (Join-Path $Out "$f.minisig")
    if ($LASTEXITCODE -ne 0) { Fail "$f.minisig does not match release\minisign.pub (wrong secret key?)" }
  }
  Ok 'signed and checked against release\minisign.pub'
}

Step 'Done'
Get-ChildItem $Out -File | Format-Table Name, Length -AutoSize | Out-String | Write-Host
Write-Host "   Private files (never upload): $Private"
if (-not $Publish) {
  Write-Host ''
  Write-Host 'Nothing was published. Test EatLeadSetup.exe on a clean Windows user, then publish with:' -ForegroundColor Yellow
  Write-Host "   powershell -ExecutionPolicy Bypass -File release\release.ps1 -Version $Version -Publish -Commit <the commit you built>"
  Write-Host '   (-Publish uploads exactly these files after checking them; it never rebuilds.)'
  exit 0
}

