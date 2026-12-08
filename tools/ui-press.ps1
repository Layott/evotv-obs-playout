# Presses buttons, picks radios and fills edits in a window by UI Automation, so no mouse click can land
# in another window. Used to drive the installer in tests.
#   powershell -File tools\ui-press.ps1 -Window "Setup - EVO TV Playout" -Do "button:Next","radio:I accept the agreement","edit:C:\path"
# Each -Do item is  button:<name>  radio:<name>  check:<name>  edit:<text for the first enabled edit>  restore  list
param(
	[Parameter(Mandatory = $true)][string]$Window,
	[string[]]$Do = @(),
	[switch]$Exact
)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class Win {
  [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int c);
  [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
}
"@
$root = [System.Windows.Automation.AutomationElement]::RootElement
$cond = New-Object System.Windows.Automation.PropertyCondition ([System.Windows.Automation.AutomationElement]::ControlTypeProperty), ([System.Windows.Automation.ControlType]::Window)
$win = $null
foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Children, $cond)) {
	$n = $w.Current.Name
	if (($Exact -and $n -eq $Window) -or (-not $Exact -and $n -eq $Window)) { $win = $w; break }
}
if (-not $win) {
	# owned dialogs (message boxes) hang below their parent window
	foreach ($w in $root.FindAll([System.Windows.Automation.TreeScope]::Descendants, $cond)) { if ($w.Current.Name -eq $Window) { $win = $w; break } }
}
if (-not $win) { Write-Error "no window named '$Window'"; exit 1 }
function Find-Named($type, $name) {
	$c = New-Object System.Windows.Automation.PropertyCondition ([System.Windows.Automation.AutomationElement]::NameProperty), $name
	foreach ($e in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)) { if (-not $e.Current.IsOffscreen) { return $e } }
	return $null
}
function Press($e) {
	try { $e.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke(); return } catch {}
	try { $e.GetCurrentPattern([System.Windows.Automation.SelectionItemPattern]::Pattern).Select(); return } catch {}
	try { $e.GetCurrentPattern([System.Windows.Automation.TogglePattern]::Pattern).Toggle(); return } catch {}
	$h = [IntPtr]$e.Current.NativeWindowHandle
	if ($h -eq [IntPtr]::Zero) { throw "cannot press '$($e.Current.Name)'" }
	[Win]::PostMessage($h, 0x00F5, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null  # BM_CLICK posted to that control only: no focus needed, and a modal box it opens cannot block us
}
foreach ($d in $Do) {
	$kind, $arg = $d -split ":", 2
	switch ($kind) {
		"restore" { [Win]::ShowWindow([IntPtr]$win.Current.NativeWindowHandle, 9) | Out-Null; Write-Host "restored" }
		"list" {
			foreach ($e in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, [System.Windows.Automation.Condition]::TrueCondition)) {
				Write-Host ("{0,-12} {1}" -f $e.Current.ControlType.ProgrammaticName.Replace("ControlType.", ""), $e.Current.Name)
			}
		}
		"button" {
			$e = Find-Named ([System.Windows.Automation.ControlType]::Button) $arg
			if (-not $e) { Write-Error "no button '$arg'"; exit 1 }
			Press $e; Write-Host "pressed $arg"
		}
		{ $_ -in "radio", "check" } {
			$t = if ($kind -eq "radio") { [System.Windows.Automation.ControlType]::RadioButton } else { [System.Windows.Automation.ControlType]::CheckBox }
			$e = Find-Named $t $arg
			if (-not $e) { Write-Error "no $kind '$arg'"; exit 1 }
			Press $e
			Write-Host "$kind $arg"
		}
		"edit" {
			$c = New-Object System.Windows.Automation.PropertyCondition ([System.Windows.Automation.AutomationElement]::ControlTypeProperty), ([System.Windows.Automation.ControlType]::Edit)
			$e = $null
			foreach ($x in $win.FindAll([System.Windows.Automation.TreeScope]::Descendants, $c)) { if ($x.Current.IsEnabled -and -not $x.Current.IsOffscreen) { try { $null = $x.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern); if (-not $x.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).Current.IsReadOnly) { $e = $x; break } } catch {} } }
			if (-not $e) { Write-Error "no editable edit"; exit 1 }
			$e.GetCurrentPattern([System.Windows.Automation.ValuePattern]::Pattern).SetValue($arg); Write-Host "edit set"
		}
	}
	Start-Sleep -Milliseconds 700
}
