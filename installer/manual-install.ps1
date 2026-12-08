# EVO TV Playout: manual install (the fallback when Setup cannot be used).
# Run it with "Install manually.cmd", or:  powershell -ExecutionPolicy Bypass -File install.ps1
#   normal OBS    : copies to C:\ProgramData\obs-studio\plugins\evotv-playout (asks Windows for administrator permission)
#   -Target <dir> : a portable or custom OBS folder, copies to <dir>\obs-plugins\64bit and <dir>\data\obs-plugins\evotv-playout
# Close OBS first. Your schedule and settings are never touched.
param(
	[string]$Target = "",
	[switch]$NoPause
)
$ErrorActionPreference = "Stop"
$here = Split-Path -Parent $MyInvocation.MyCommand.Path
$dll = Join-Path $here "evotv-playout.dll"
$data = Join-Path $here "data"
if (-not (Test-Path $dll)) { throw "evotv-playout.dll is not next to this script ($dll)" }
if (-not (Test-Path $data)) { throw "The data folder is not next to this script ($data)" }

function Wait-Exit($msg) {
	Write-Host ""
	Write-Host $msg
	if (-not $NoPause -and $Host.Name -eq "ConsoleHost") { Read-Host "Press Enter to close this window" | Out-Null }
}

try {
	if (Get-Process obs64 -ErrorAction SilentlyContinue) {
		throw "OBS Studio is running. Close OBS (also the small icon near the clock), then run this again."
	}

	if ($Target) {
		if (-not (Test-Path (Join-Path $Target "bin\64bit\obs64.exe"))) {
			throw "There is no OBS Studio in '$Target' (bin\64bit\obs64.exe was not found)."
		}
		$binDir = Join-Path $Target "obs-plugins\64bit"
		$dataDir = Join-Path $Target "data\obs-plugins\evotv-playout"
	} else {
		$admin = ([Security.Principal.WindowsPrincipal][Security.Principal.WindowsIdentity]::GetCurrent()).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
		if (-not $admin) {
			Write-Host "Windows will now ask for administrator permission (the plugin folder is shared by all users)."
			$self = $MyInvocation.MyCommand.Path
			Start-Process powershell -Verb RunAs -ArgumentList @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", "`"$self`"") -Wait
			return
		}
		$base = "C:\ProgramData\obs-studio\plugins\evotv-playout"
		$binDir = Join-Path $base "bin\64bit"
		$dataDir = Join-Path $base "data"
	}

	New-Item -ItemType Directory -Force $binDir, $dataDir | Out-Null
	Copy-Item $dll $binDir -Force
	Copy-Item (Join-Path $data "*") $dataDir -Recurse -Force
	Write-Host "Installed EVO TV Playout:"
	Write-Host "  $binDir\evotv-playout.dll"
	Write-Host "  $dataDir"
	Write-Host ""
	Write-Host "Your schedule and settings were not touched."
	Write-Host "If this PC has no recent Microsoft Visual C++ runtime, also run Prerequisites\vc_redist.x64.exe."
	Wait-Exit "Done. Open OBS Studio and choose Docks > EVO TV Playout."
} catch {
	Wait-Exit ("Could not install: " + $_.Exception.Message)
	exit 1
}
