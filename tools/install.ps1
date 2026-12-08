# Installs EVO TV Playout where OBS Studio loads it (works for OBS 32 and 33).
#   default : C:\ProgramData\obs-studio\plugins\evotv-playout\{bin\64bit,data}
#   -Target : a portable OBS folder, uses its legacy path obs-plugins\64bit and data\obs-plugins\evotv-playout
# Close OBS first, the DLL is locked while OBS runs.
param(
	[string]$Target = "",
	[string]$Build = (Join-Path $PSScriptRoot "..\build_x64\RelWithDebInfo")
)
$ErrorActionPreference = "Stop"
$root = Resolve-Path (Join-Path $PSScriptRoot "..")
$dll = Join-Path $Build "evotv-playout.dll"
if (-not (Test-Path $dll)) { throw "Build the plugin first: $dll not found" }
$data = Join-Path $root "data"

if ($Target) {
	$binDir = Join-Path $Target "obs-plugins\64bit"
	$dataDir = Join-Path $Target "data\obs-plugins\evotv-playout"
} else {
	$base = "C:\ProgramData\obs-studio\plugins\evotv-playout"
	$binDir = Join-Path $base "bin\64bit"
	$dataDir = Join-Path $base "data"
}
New-Item -ItemType Directory -Force $binDir, $dataDir | Out-Null
Copy-Item $dll $binDir -Force
$pdb = Join-Path $Build "evotv-playout.pdb"
if (Test-Path $pdb) { Copy-Item $pdb $binDir -Force }
Copy-Item (Join-Path $data "*") $dataDir -Recurse -Force
# The Install update button's helper is a built file (not in data/ in git): it ships in the data folder.
$helper = Join-Path $Build "evotv-playout-updater.exe"
if (-not (Test-Path $helper)) { throw "Build the plugin first: $helper not found" }
Copy-Item $helper $dataDir -Force
Write-Host "Installed EVO TV Playout:"
Write-Host "  $binDir\evotv-playout.dll"
Write-Host "  $dataDir"
