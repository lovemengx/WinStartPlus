param([switch]$ExitAndClean)
. "$PSScriptRoot\menu-input.ps1"
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class TrayTest {
    [DllImport("user32.dll")] public static extern IntPtr GetDlgItem(IntPtr dialog,int id);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetWindowText(IntPtr h,System.Text.StringBuilder text,int size);
    [DllImport("user32.dll")] public static extern IntPtr SendMessage(IntPtr h,uint msg,int w,int l);
    [DllImport("user32.dll")] public static extern int GetMenuItemCount(IntPtr menu);
    [DllImport("user32.dll")] public static extern uint GetMenuState(IntPtr menu,uint index,uint flags);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] public static extern int GetMenuString(IntPtr menu,uint index,System.Text.StringBuilder text,int size,uint flags);
    [DllImport("user32.dll")] public static extern bool GetMenuItemRect(IntPtr h,IntPtr menu,int index,out Rect rect);
    public struct Rect {public int Left,Top,Right,Bottom;}
    [DllImport("user32.dll")] public static extern bool PostMessage(IntPtr h,uint msg,int w,int l);
}
'@
$controller=[StartWindow]::FindWindow('WinStartPlus.Controller.b27e96dc',[NullString]::Value)
function Invoke-TrayItem([int]$index,[bool]$checked) {
    # 发送托盘回调来打开真实菜单，避免依赖任务栏图标是否藏在折叠区。
    [void][TrayTest]::PostMessage($controller,0x801c,1,0x205)
    Wait-UI 400
    $popup=[StartWindow]::FindWindow('#32768',[NullString]::Value)
    [uint32]$pidMenu=0
    [void][StartWindow]::GetWindowThreadProcessId($popup,[ref]$pidMenu)
    Assert-Menu ($pidMenu -eq (Get-MenuProcess).Id) 'Tray popup unavailable'

    $menu=[TrayTest]::SendMessage($popup,0x1e1,0,0)
    $rect=[TrayTest+Rect]::new()
    Assert-Menu ([TrayTest]::GetMenuItemCount($menu) -eq 7) 'Expected five commands and two separators'
    $names='登录时启动','管理员增强模式(实验)','','检查新版本','关于此软件','','退出并清理'
    foreach($i in 2,5){
        Assert-Menu (([TrayTest]::GetMenuState($menu,$i,0x400) -band 0x800) -ne 0) 'Missing separator'
    }
    foreach($i in 0,1,3,4,6){
        $label=[Text.StringBuilder]::new(64)
        [void][TrayTest]::GetMenuString($menu,$i,$label,64,0x400)
        Assert-Menu ($label.ToString() -eq $names[$i]) "Unexpected command $label"
    }
    Assert-Menu (([TrayTest]::GetMenuState($menu,0,0x400) -band 8) -eq 8*[int]$checked) 'Wrong startup checkmark'
    Assert-Menu ([TrayTest]::GetMenuItemRect(0,$menu,$index,[ref]$rect)) 'Tray command unavailable'
    Move-MenuPointer (($rect.Left+$rect.Right)/2) (($rect.Top+$rect.Bottom)/2)
    Wait-UI 150
    Assert-Menu ([StartWindow]::IsWindowVisible($popup)) 'Tray menu closed'
    [MenuMouse]::Button(2)
    [MenuMouse]::Button(4)
    Wait-UI 900
}
function Confirm-TrayAction([string]$action,[bool]$accept) {
    $dialog=[StartWindow]::FindWindow('#32770',"WinStartPlus - $action")
    [uint32]$dialogOwner=0
    [void][StartWindow]::GetWindowThreadProcessId($dialog,[ref]$dialogOwner)
    Assert-Menu ($dialog -ne 0 -and $dialogOwner -eq $app.Id) "Confirmation missing for $action"
    $default=[TrayTest]::SendMessage($dialog,0x400,0,0).ToInt64() -band 0xffff
    Assert-Menu ($default -eq 2) 'Cancel must be the default'
    $expected=if($action -eq '登录时启动'){'关闭自动启动'}else{'退出并清理'}
    $labels=foreach($id in 1,2){
        $label=[Text.StringBuilder]::new(64)
        [void][TrayTest]::GetWindowText([TrayTest]::GetDlgItem($dialog,$id),$label,64)
        $label.ToString()
    }
    Assert-Menu ($labels[0] -eq $expected -and $labels[1] -eq '取消') "Unexpected confirmation buttons for $action"
    $choice=if($accept){1}else{2}
    Assert-Menu ([TrayTest]::PostMessage($dialog,0x111,$choice,0)) 'Cannot respond to confirmation'
    Wait-UI 350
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
$run='HKCU:\Software\Microsoft\Windows\CurrentVersion\Run'
$approval='HKCU:\Software\Microsoft\Windows\CurrentVersion\Explorer\StartupApproved\Run'
function Get-StartupCommand { (Get-ItemProperty $run -ErrorAction SilentlyContinue).WinStartPlus }
$exe=(Get-Item "$PSScriptRoot\..\dist\WinStartPlus.exe").FullName
Assert-Menu ($controller -ne 0 -and !(Test-StartActive)) 'Start with enhancement active and menu closed'
Assert-Menu ((Get-MenuProcess).Path -eq $exe) 'Run the test build first'
$initial=Get-StartupCommand
$command='"'+$exe+'"'
Assert-Menu ($null -eq $initial -or $initial -ceq $command) 'Unexpected startup command'
$enabled=$null -ne $initial
$state=(Get-ItemProperty $approval -ErrorAction SilentlyContinue).WinStartPlus
Assert-Menu (!$state -or $state[0] -notin 3,7) 'Startup disabled in Windows'
$original=(Get-FileHash $layoutFile).Hash
Test-Brand $true
$app=Get-MenuProcess
if($ExitAndClean){
    $cache=Split-Path $layoutFile
    $loaded=@((Get-Process -Id $owner).Modules | Where-Object FileName -like "$cache\WinStartPlus-*.dll" | ForEach-Object FileName)
    Assert-Menu ($loaded.Count -gt 0) 'No loaded UI DLL'
    Invoke-TrayItem 6 $enabled
    Confirm-TrayAction '退出并清理' $false
    Assert-Menu (!$app.HasExited -and (Get-Process -Id $owner -ErrorAction Ignore)) 'Cancel interrupted Start'
    Test-Brand $true
    Invoke-TrayItem 6 $enabled
    Confirm-TrayAction '退出并清理' $true
    Assert-Menu ($app.WaitForExit(6000)) 'Cleanup timed out'
    foreach($module in $loaded){
        Assert-Menu (!(Test-Path -LiteralPath $module)) 'Loaded DLL still present'
    }
    Assert-Menu ($original -eq (Get-FileHash $layoutFile).Hash) 'Layout changed'
    Assert-Menu ((Get-StartupCommand) -ceq $initial) 'Login setting changed'
    Write-Host 'PASS tray exit and cleanup'
    return
}
try {
    Invoke-TrayItem 4 $enabled
    $about=[StartWindow]::FindWindow('#32770','关于此软件')
    [uint32]$aboutOwner=0
    [void][StartWindow]::GetWindowThreadProcessId($about,[ref]$aboutOwner)
    Assert-Menu ($about -ne 0 -and $aboutOwner -eq $app.Id) 'About dialog missing'
    try {
        $dialog=[System.Windows.Automation.AutomationElement]::FromHandle($about)
        $controls=$dialog.FindAll([System.Windows.Automation.TreeScope]::Descendants,[System.Windows.Automation.Condition]::TrueCondition)
        $labels=@($controls | ForEach-Object {$_.Current.Name})
        foreach($site in 'github.com','gitee.com'){
            Assert-Menu ("https://$site/lovemengx/WinStartPlus" -in $labels) "Missing $site link"
        }
        Assert-Menu ([bool]($labels -match '磁贴分组')) 'Feature summary missing'
    } finally {
        [void][TrayTest]::PostMessage($about,0x10,0,0)
        Wait-UI 350
    }
    foreach($checked in $enabled,(!$enabled)){
        Invoke-TrayItem 0 $checked
        if($checked){
            Confirm-TrayAction '登录时启动' $false
            Assert-Menu ((Get-StartupCommand) -ceq $command) 'Cancel modified startup'
            Invoke-TrayItem 0 $true
            Confirm-TrayAction '登录时启动' $true
            Assert-Menu ($null -eq (Get-StartupCommand)) 'Startup still registered'
        }
        else{Assert-Menu ((Get-StartupCommand) -ceq $command) 'Wrong startup command'}
    }
    $app=Get-MenuProcess
    Start-Process $exe -ArgumentList '--exit' -WindowStyle Hidden -Wait
    Assert-Menu ($app.WaitForExit(6000)) 'Exit timed out'
    Assert-Menu (![StartWindow]::IsWindowVisible($controller) -and !(Get-MenuProcess)) 'Exit failed'
    Assert-Menu ([bool](Get-Process -Id $owner -ErrorAction Ignore)) 'Ordinary exit restarted Start'
    Test-Brand $false
} finally {
    $current=Get-StartupCommand
    if(!$enabled -and $current -ceq $command){Remove-ItemProperty $run WinStartPlus}
    if($enabled -and $null -eq $current){New-ItemProperty $run WinStartPlus -PropertyType String -Value $initial | Out-Null}
}
Assert-Menu ($original -eq (Get-FileHash $layoutFile).Hash) 'Layout changed'
Write-Host 'PASS tray login startup and exit'
