# 只在交互式测试账户中加载。坐标均为主显示器物理像素。
. "$PSScriptRoot\window.ps1" -Cycles 0
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class MenuMouse {
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags,int x,int y,int wheel,UIntPtr info);
    [DllImport("user32.dll")] public static extern short GetAsyncKeyState(int key);
    public static void Move(int x,int y,int w,int h) {
        mouse_event(32769,(int)((x+0.5)*65536/w),(int)((y+0.5)*65536/h),0,UIntPtr.Zero);
    }
    public static void Button(uint flags){mouse_event(flags,0,0,0,UIntPtr.Zero);}
}
'@
$display=[Windows.Forms.Screen]::PrimaryScreen.Bounds
$layoutFile=Join-Path $env:LOCALAPPDATA 'WinStartPlus\layout.json'
$menuSession=(Get-Process -Id $PID).SessionId
function Get-MenuProcess {
    Get-Process -Name WinStartPlus -ErrorAction SilentlyContinue | Where-Object SessionId -eq $menuSession
}
function Read-MenuLayout {Get-Content -LiteralPath $layoutFile -Raw |ConvertFrom-Json}
function Wait-UI([int]$ms=350){Start-Sleep -Milliseconds $ms}
function Assert-Menu([bool]$ok,[string]$reason){if(!$ok){throw $reason}}
function Confirm-MenuActive {
    Assert-Menu (Test-StartActive) 'Start lost focus. Stop desktop input.'
    Assert-Menu ([MenuMouse]::GetAsyncKeyState(27) -ge 0) 'Cancelled by Escape'
}
function Send-MenuKey([string]$key){[Windows.Forms.SendKeys]::SendWait($key)}
function Open-Menu {
    if(!(Test-StartActive)){Send-MenuKey '^{ESC}';Wait-UI 900}
    Confirm-MenuActive
}
function Close-Menu {
    if(Test-StartActive){Send-MenuKey '{ESC}';Wait-UI 450}
}
function Move-MenuPointer([int]$x,[int]$y){
    Assert-Menu ($display.Contains($x,$y)) 'Pointer outside display'
    [MenuMouse]::Move($x,$y,$display.Width,$display.Height)
}
function Invoke-MenuClick([int]$x,[int]$y,[switch]$Right){
    Confirm-MenuActive
    Move-MenuPointer $x $y
    Wait-UI 130
    if($Right){[MenuMouse]::Button(8);[MenuMouse]::Button(16)}
    else{[MenuMouse]::Button(2);[MenuMouse]::Button(4)}
    Wait-UI
}
function Invoke-MenuDrag([int]$x,[int]$y,[int]$toX,[int]$toY,[int]$steps=16,[int]$delay=15,
                        [int]$hold=230,[scriptblock]$sample=$null,[int]$settle=640){
    Confirm-MenuActive
    Move-MenuPointer $x $y
    Wait-UI 130
    [MenuMouse]::Button(2)
    try{
        Wait-UI 50
        for($i=1;$i -le $steps;$i++){
            if([MenuMouse]::GetAsyncKeyState(27) -lt 0){throw 'Cancelled by Escape'}
            Move-MenuPointer ($x+($toX-$x)*$i/$steps) ($y+($toY-$y)*$i/$steps)
            Wait-UI $delay
            if($sample){& $sample}
        }
        Wait-UI $hold
        if($sample){& $sample}
    }finally{[MenuMouse]::Button(4)}
    if($sample){for($i=0;$i -lt 16;$i++){& $sample;Wait-UI 12}}
    Wait-UI $settle
}
function Get-MenuFrame([Drawing.Rectangle]$area){
    $image=[Drawing.Bitmap]::new($area.Width,$area.Height)
    $canvas=[Drawing.Graphics]::FromImage($image)
    try{$canvas.CopyFromScreen($area.Location,[Drawing.Point]::Empty,$area.Size)}
    finally{$canvas.Dispose()}
    return $image
}
function Get-PanelBox {
    $s=(Find-StartElement 'SearchBoxToggleButton').Current.BoundingRectangle
    $b=(Find-StartElement 'PowerButton').Current.BoundingRectangle
    $left=$s.Left-33
    $right=$s.Right+33
    if($s.Width -eq 48){$right=$b.Right+6;$left=$s.Left+$s.Right-$right}
    [Drawing.Rectangle]::FromLTRB($left,($s.Top-17),$right,($b.Bottom+13))
}
