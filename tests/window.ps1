param([ValidateRange(0,100)][int]$Cycles=0,[switch]$Show,[switch]$Capture,[int]$Wait=1350)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public class StartWindow {
 [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr FindWindow(string cls,string name);
 [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
 [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
 [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out System.Drawing.Rectangle rect);
 [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
 [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h,IntPtr z,int x,int y,int w,int height,uint f);
}
'@ -ReferencedAssemblies System.Drawing.Primitives
$win=[StartWindow]::FindWindow('Windows.UI.Core.CoreWindow','开始')
[uint32]$owner=0
[void][StartWindow]::GetWindowThreadProcessId($win,[ref]$owner)
if (!$win -or (Get-Process -Id $owner).Name -ne 'StartMenuExperienceHost') { throw 'Start window not found' }
function Get-StartBounds {
    $r = [System.Drawing.Rectangle]::Empty
    [void][StartWindow]::GetWindowRect($win,[ref]$r)
    return [System.Drawing.Rectangle]::FromLTRB($r.X,$r.Y,$r.Width,$r.Height)
}

Add-Type -AssemblyName UIAutomationClient
$el=[System.Windows.Automation.AutomationElement]::FromHandle($win)
function Find-StartElement([string]$id) {
    $el.FindFirst([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::AutomationIdProperty,$id))
}
function Test-StartActive {
    [uint32]$fg=0
    [void][StartWindow]::GetWindowThreadProcessId([StartWindow]::GetForegroundWindow(),[ref]$fg)
    return ((Get-Process -Id $fg -ErrorAction SilentlyContinue).Name -in @("SearchHost","StartMenuExperienceHost") -and !(Find-StartElement "SearchBoxToggleButton").Current.BoundingRectangle.IsEmpty)
}
if($Cycles -gt 0) {
    if(Test-StartActive) { throw "Close Start before running the cycle test." }
    $brand = "WinStartPlus v" + (Get-Item "$PSScriptRoot\..\dist\WinStartPlus.exe").VersionInfo.ProductVersion
    $base=(Get-Process -Id $owner).WorkingSet64
    for($run=1; $run -le $Cycles; $run++) {
        [System.Windows.Forms.SendKeys]::SendWait('^{ESC}')
        try {
            Start-Sleep -Milliseconds 630
            if(!(Test-StartActive)) { throw "Start did not open at iteration $run" }
            $label=$el.FindFirst([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::NameProperty,$brand))
            if (!$label -or $label.Current.BoundingRectangle.IsEmpty) { throw "Enhancement missing at iteration $run" }
        } finally {
            if(Test-StartActive){[System.Windows.Forms.SendKeys]::SendWait('{ESC}')}
        }
        Start-Sleep -Milliseconds 460
        if(Test-StartActive){throw "Start did not close at iteration $run"}
        $process=Get-Process -Id $owner
        if(($run % 10) -eq 0 -or $run -eq $Cycles) {
            Write-Host "Cycles $run / $Cycles  PID $owner  Working-set delta (MiB)" ([Math]::Round(($process.WorkingSet64-$base)/1MB,2))
        }
    }
    return
}
$opened=$false
try {
    if($Show -and !(Test-StartActive)) {
        [System.Windows.Forms.SendKeys]::SendWait('^{ESC}')
        $opened=$true
        Start-Sleep -Milliseconds $Wait
    }
    $bounds=Get-StartBounds
    Write-Host "Window $win visible $([StartWindow]::IsWindowVisible($win)) foreground $([StartWindow]::GetForegroundWindow()) bounds $bounds"
    if($Capture -and (Test-StartActive)) {
        $menu=(Find-StartElement "SearchBoxToggleButton").Current.BoundingRectangle
        $bottom=(Find-StartElement "PowerButton").Current.BoundingRectangle
        $rect=[System.Drawing.Rectangle]::FromLTRB([int]$menu.Left-33,[int]$menu.Top-17,[int]$menu.Right+33,[int]$bottom.Bottom+13)
        if ($menu.Width -eq 48) {
            # Compact mode centers the search icon and keeps the power button three pixels from the left edge.
            $left = [int]$bottom.Left - 3
            $right = [int]($menu.Left+$menu.Right) - $left
            $rect = [System.Drawing.Rectangle]::FromLTRB($left,[int]$menu.Top-17,$right,[int]$bottom.Bottom+13)
        }
        $rect = [System.Drawing.Rectangle]::Intersect($rect,[System.Windows.Forms.Screen]::PrimaryScreen.WorkingArea)
        Write-Host "Panel $rect"
        if($rect.Width -lt 116 -or $rect.Height -lt 200){throw "Menu bounds unavailable"}
        $bitmap=[System.Drawing.Bitmap]::new($rect.Width,$rect.Height)
        $g=[System.Drawing.Graphics]::FromImage($bitmap)
        $g.CopyFromScreen($rect.Location,[System.Drawing.Point]::Empty,$rect.Size)
        $bitmap.Save("$PSScriptRoot\..\build\start.png")
        $g.Dispose()
        $bitmap.Dispose()
    }
} finally {
    if($opened -and (Test-StartActive)){[System.Windows.Forms.SendKeys]::SendWait('{ESC}')}
}
