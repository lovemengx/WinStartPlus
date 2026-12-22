. "$PSScriptRoot\menu-input.ps1"
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class TrayTest {
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint msg,int w,int l);
    [DllImport("user32.dll")] public static extern uint GetMenuItemID(IntPtr menu,int index);
    [DllImport("user32.dll")] public static extern bool GetMenuItemRect(IntPtr h,IntPtr menu,int index,out Rect rect);
    public struct Rect {public int Left,Top,Right,Bottom;}
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint msg,int w,int l);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern IntPtr GetProp(IntPtr h,string key);
}
'@
$controller=[StartWindow]::FindWindow('WinStartPlus.Controller.b27e96dc',[NullString]::Value)
function Get-TrayMode { [TrayTest]::GetProp($controller,'WinStartPlus.State').ToInt32() }
function Invoke-TrayToggle([string]$name) {
    # 发送托盘回调来打开真实菜单，避免依赖任务栏图标是否藏在折叠区。
    [void][TrayTest]::PostMessage($controller,0x801c,1,0x205)
    Wait-UI 400
    $popup=[StartWindow]::FindWindow('#32768',[NullString]::Value)
    [uint32]$pidMenu=0
    [void][StartWindow]::GetWindowThreadProcessId($popup,[ref]$pidMenu)
    Assert-Menu ($pidMenu -eq (Get-Process WinStartPlus).Id) 'Tray popup unavailable'

    $menu=[TrayTest]::SendMessage($popup,0x1e1,0,0)
    $rect=[TrayTest+Rect]::new()
    # 只允许点击 Toggle，检查命令 ID 以免误触恢复布局。
    Assert-Menu ([TrayTest]::GetMenuItemID($menu,2) -eq 1) "Missing tray command $name"
    Assert-Menu ([TrayTest]::GetMenuItemRect(0,$menu,2,[ref]$rect)) "Tray command unavailable"
    Move-MenuPointer (($rect.Left+$rect.Right)/2) (($rect.Top+$rect.Bottom)/2)
    Wait-UI 150
    Assert-Menu ([StartWindow]::IsWindowVisible($popup)) 'Tray menu closed'
    [MenuMouse]::Button(2)
    [MenuMouse]::Button(4)
    Wait-UI 900
}
function Test-Brand([bool]$expected) {
    try {
        Open-Menu
        $name='WinStartPlus v'+(Get-Item "$PSScriptRoot\..\dist\WinStartPlus.exe").VersionInfo.ProductVersion
        $condition=[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::NameProperty,$name)
        $label=$el.FindFirst([System.Windows.Automation.TreeScope]::Descendants,$condition)
        Assert-Menu (($null -ne $label -and !$label.Current.BoundingRectangle.IsEmpty) -eq $expected) "Expected brand visibility $expected"
    } finally { Close-Menu }
}
Assert-Menu ((Get-TrayMode) -eq 1 -and !(Test-StartActive)) 'Start with enhancement active and menu closed'
$original=(Get-FileHash $layoutFile).Hash
Test-Brand $true
try {
    Invoke-TrayToggle '暂停'
    Assert-Menu ((Get-TrayMode) -eq 2) 'Pause failed'
    Test-Brand $false
} finally {
    if((Get-TrayMode) -eq 2){Invoke-TrayToggle '继续'}
}
Assert-Menu ((Get-TrayMode) -eq 1) 'Resume failed'
Test-Brand $true
Assert-Menu ($original -eq (Get-FileHash $layoutFile).Hash) 'Layout changed'
Write-Host 'PASS tray pause and resume'
