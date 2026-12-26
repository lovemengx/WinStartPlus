param([ValidateSet('Resize','Groups','Reorder','Appearance','Edges','FirstGroup','Folders','Stress','All')][string]$Scenario='All',
      [ValidateRange(1,20)][int]$Repeats=2,[switch]$AllowPinChanges)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\menu-input.ps1"
$root=(Resolve-Path "$PSScriptRoot\..").Path
$app=Join-Path $root 'dist\WinStartPlus.exe'
$backup=Join-Path $root ('build\desktop-'+[guid]::NewGuid().ToString('N'))
$mouse=[Windows.Forms.Cursor]::Position
$area=[Windows.Forms.Screen]::PrimaryScreen.WorkingArea
Assert-Menu ($area.Width -ge 850 -and $area.Height -ge 1032) 'Use a primary display with at least 850x1032 available'
Assert-Menu (!(Test-StartActive)) 'Close Start before testing'
Assert-Menu ((Get-MenuProcess).Path -eq $app) 'Run the project build first'
$original=Read-MenuLayout
$items=@($original.groups.items)
Assert-Menu ($items.Count -ge 15 -and $items.Count -le 40 -and !$original.folderOrder.Count -and $original.monitors.Count -eq 1) 'Use a single test monitor and 15-40 pins without folders'
New-Item -ItemType Directory -Path $backup|Out-Null
Write-Host "Test data: $backup"
function Stop-TestApp {
    & $app --exit
    Wait-UI 1250
    Assert-Menu (!(Get-MenuProcess)) 'Exit failed'
}
function Start-TestApp {
    Start-Process $app -WindowStyle Hidden
    Wait-UI 1800
}
# 检查开场动画中的尺寸，避免只在动画结束后检查而漏掉首帧跳变。
function Open-Fixture {
    $search=Find-StartElement 'SearchBoxToggleButton'
    $power=Find-StartElement 'PowerButton'
    $watch=[Diagnostics.Stopwatch]::StartNew()
    Send-MenuKey '^{ESC}'
    $samples=0
    while($watch.ElapsedMilliseconds -lt 900){
        $top=$search.Current.BoundingRectangle
        if(!$top.IsEmpty){
            $samples++
            $width=$top.Width+66
            Assert-Menu ($width -eq 721) "Opening width $width at $($watch.ElapsedMilliseconds) ms"
            $bottom=$power.Current.BoundingRectangle
            # 动画期间底栏可能被工作区裁切，两个控件也可能采到不同帧。
            if($bottom.Height -eq 40 -and $top.Top -eq $search.Current.BoundingRectangle.Top){
                $height=$bottom.Bottom-$top.Top+30
                Assert-Menu ([math]::Abs($height-990) -le 1) "Opening height $height at $($watch.ElapsedMilliseconds) ms"
            }
        }
        Wait-UI 5
    }
    Assert-Menu ($samples -gt 0) 'No opening geometry samples'
    Confirm-MenuActive
}
function Reset-Fixture {
    Close-Menu
    Stop-TestApp
    $fixture=Get-Content "$backup\layout.json" -Raw|ConvertFrom-Json
    $fixture.iconSize=29
    $fixture.tileSize=56
    $fixture.showLabels=$false
    $fixture | Add-Member -NotePropertyName locked -NotePropertyValue $false -Force
    $fixture.monitors[0].x=12
    $fixture.monitors[0].y=30
    $fixture.monitors[0].w=721
    $fixture.monitors[0].h=990
    $fixture.groups=@(
        @{name='A';collapsed=$false;ungrouped=$false;items=@($items[0..10])}
        @{name='B';collapsed=$false;ungrouped=$false;items=@($items[11..13])}
        @{name='C';collapsed=$false;ungrouped=$false;items=@($items[14..($items.Count-1)])}
    )
    $fixture|ConvertTo-Json -Depth 8|Set-Content -LiteralPath $layoutFile -Encoding utf8NoBOM
    Start-TestApp
    Open-Fixture
    $box=Get-PanelBox
    Assert-Menu ($box.X -eq 12 -and $box.Y -eq 30 -and $box.Width -eq 721 -and $box.Height -eq 990) "Unexpected geometry: $box"
    Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($items -join '|')) 'Pins changed on startup'
}
# 用固定区域内每个像素与基准图比较。记录短暂的错位，不能只检查松手后的最终布局。
function Start-Anchor([int]$x=72,[int]$y=168) {
    $script:region=[Drawing.Rectangle]::new(($x-14),($y-14),28,28)
    $script:anchor=Get-MenuFrame $script:region
    $script:deviations=[Collections.Generic.List[double]]::new()
}
function Measure-IconDifference($reference,[Drawing.Rectangle]$region) {
    $frame=Get-MenuFrame $region
    $sum=0
    for($j=0;$j -lt 28;$j+=3){
        for($k=0;$k -lt 28;$k+=3){
            $a=$reference.GetPixel($j,$k)
            $b=$frame.GetPixel($j,$k)
            $sum+=[math]::Abs($a.R-$b.R)+[math]::Abs($a.G-$b.G)+[math]::Abs($a.B-$b.B)
        }
    }
    $frame.Dispose()
    return [Math]::Round($sum/300,2)
}
function Test-Anchor {
    $script:deviations.Add((Measure-IconDifference $script:anchor $script:region))
}
function Complete-Anchor([string]$name) {
    $peak=($script:deviations|Measure-Object -Maximum).Maximum
    $script:anchor.Dispose()
    Write-Host "$name samples=$($script:deviations.Count) peak=$peak"
    $script:deviations | Set-Content "$backup\$name.txt"
    Assert-Menu ($peak -lt 18) "Unrelated icon changed in $name"
}
function Test-Resize {
    Reset-Fixture
    for($n=1;$n -le $Repeats;$n++){
        Start-Anchor
        Invoke-MenuDrag 730 1017 74 167 23 3 110 {Test-Anchor} 850
        $small=Get-PanelBox
        Write-Host "Minimum $small"
        Assert-Menu ($small.Width -eq 120 -and $small.Height -eq 231) "Minimum: $small"
        Move-MenuPointer 83 165
        [MenuMouse]::mouse_event(2048,0,0,-3600,[UIntPtr]::Zero)
        Wait-UI 420
        [MenuMouse]::mouse_event(2048,0,0,6000,[UIntPtr]::Zero)
        Wait-UI 600
        Invoke-MenuDrag 129 258 730 1017 25 2 90 {Test-Anchor} 850
        Complete-Anchor "corner$n"
        Assert-Menu ((Get-PanelBox).Width -eq 721) 'Corner restore failed'
        Start-Anchor
        Invoke-MenuDrag 730 509 473 509 10 2 100 {Test-Anchor}
        Invoke-MenuDrag 473 509 730 509 9 3 100 {Test-Anchor}
        Complete-Anchor "width$n"
        Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($items -join '|')) 'Resize changed group order'
    }
}
function Test-Edges {
    Reset-Fixture
    # 左、上、右、下及四角。每次压到最小，再从新的边框位置拖回原尺寸。
    foreach($mask in 1,2,4,8,5,6,9,10){
        $left=$mask -band 1
        $right=$mask -band 2
        $top=$mask -band 4
        $bottom=$mask -band 8
        $x=if($left){14}elseif($right){730}else{360}
        $y=if($top){32}elseif($bottom){1017}else{520}
        $tx=if($left){697}elseif($right){38}else{$x}
        $ty=if($top){970}elseif($bottom){56}else{$y}
        Invoke-MenuDrag $x $y $tx $ty 12 4 130 -settle 860
        $small=Get-PanelBox
        $expectedW=if($left -or $right){120}else{721}
        $expectedH=if($top -or $bottom){231}else{990}
        Write-Host "Edge $mask $small"
        Assert-Menu ($small.Width -eq $expectedW -and $small.Height -eq $expectedH) "Unexpected minimum $small"
        Assert-Menu (($left -and $small.Right -eq 733) -or (!$left -and $small.Left -eq 12)) 'Horizontal drift'
        Assert-Menu (($top -and $small.Bottom -eq 1020) -or (!$top -and $small.Top -eq 30)) 'Vertical drift'
        $sx=if($left){$small.Left+2}elseif($right){$small.Right-3}else{$x}
        $sy=if($top){$small.Top+2}elseif($bottom){$small.Bottom-3}else{$y}
        Invoke-MenuDrag $sx $sy $x $y 11 5 150 -settle 860
        $restored=Get-PanelBox
        Assert-Menu ($restored.Equals([Drawing.Rectangle]::new(12,30,721,990))) "Edge restore $restored"
        Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($items -join '|')) 'Resize changed order'
    }
}
function Test-FirstGroup {
    Reset-Fixture
    Close-Menu
    Stop-TestApp
    $fixture=Read-MenuLayout
    # 移开上一步创建的临时布局，验证首次启动和已有空分组布局的区别。
    Move-Item -LiteralPath $layoutFile -Destination "$backup\before-first-use.json"
    Start-TestApp
    Open-Menu
    $initial=Read-MenuLayout
    $box=Get-PanelBox
    Assert-Menu ($initial.iconSize -eq 32 -and $initial.tileSize -eq 56 -and $initial.showLabels -eq $false) 'Unexpected first-use appearance'
    Assert-Menu ($box.Width -eq 702 -and $box.Height -eq 990) "Unexpected first-use geometry: $box"
    $first=$initial.groups
    Assert-Menu ($first.Count -eq 2 -and $first[0].name -eq '默认分组' -and $first[0].items.Count -eq 1) 'Missing default group'
    Assert-Menu ($first[1].ungrouped -and $first[1].items.Count -eq ($items.Count-1)) 'Unexpected loose pins'
    Close-Menu
    Stop-TestApp
    # 旧布局里的无名空组应自动清除，保留未分组区，不重新创建默认组。
    $fixture.groups=@(
        @{name='';items=@();ungrouped=$false;collapsed=$true}
        @{name='';items=$items;ungrouped=$true;collapsed=$false}
    )
    $fixture|ConvertTo-Json -Depth 8|Set-Content -LiteralPath $layoutFile -Encoding utf8NoBOM
    Start-TestApp
    Open-Menu
    $remaining=(Read-MenuLayout).groups
    Assert-Menu ($remaining.Count -eq 1 -and $remaining[0].ungrouped -and $remaining[0].items.Count -eq $items.Count) 'Empty group cleanup failed'
    for($n=0;$n -lt 2;$n++){
        $targetY=if($n -eq 0){116}else{128}
        Invoke-MenuDrag 72 168 72 $targetY 18 13 290
        $g=(Read-MenuLayout).groups
        Assert-Menu ($g.Count -eq 2 -and $g[0].items.Count -eq 1 -and !$g[0].ungrouped) 'First group missing'
        Invoke-MenuClick 625 124
        Wait-UI
        $g=(Read-MenuLayout).groups
        Assert-Menu ($g.Count -eq 1 -and $g[0].ungrouped -and $g[0].items.Count -eq $items.Count) 'Last group deletion'
    }
}

function Test-Reorder {
    Reset-Fixture
    for($n=1;$n -le $Repeats;$n++){
        # 第一组第二块拖到第一块左侧。连续观察第三组，覆盖松手及原生动画结束。
        Start-Anchor 72 352
        $expected=@((Read-MenuLayout).groups.items)
        $expected[0],$expected[1]=$expected[1],$expected[0]
        $moving=Get-MenuFrame ([Drawing.Rectangle]::new(116,154,28,28))
        $target=[Drawing.Rectangle]::new(58,154,28,28)
        $landing=[Collections.Generic.List[double]]::new()
        $released=[Diagnostics.Stopwatch]::new()
        try {
            Invoke-MenuDrag 130 168 50 168 16 8 180 {
                if([MenuMouse]::GetAsyncKeyState(1) -ge 0){
                    if(!$released.IsRunning){$released.Start()}
                    # 跳过鼠标松开前已提交给合成器的画面。
                    if($released.ElapsedMilliseconds -ge 60){
                        $landing.Add((Measure-IconDifference $moving $target))
                    }
                }
                Test-Anchor
            } 0
        } finally {$moving.Dispose()}
        Assert-Menu ($landing.Count -gt 0 -and ($landing|Measure-Object -Maximum).Maximum -lt 18) 'Dropped icon flickered'
        for($i=0;$i -lt 40;$i++){Test-Anchor;Wait-UI 12}
        Complete-Anchor "reorder$n"
        Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($expected -join '|')) 'Unexpected reorder'
    }
}

function Test-Groups {
    Reset-Fixture
    Start-Anchor 72 352
    # 拖到满行的右边缘，源组仍有两枚。松手后第三组合理下移，故只采样松手前。
    Invoke-MenuDrag 189 259 679 166 27 10 360 {if([MenuMouse]::GetAsyncKeyState(1) -lt 0){Test-Anchor}}
    Complete-Anchor 'full-row'
    $g=(Read-MenuLayout).groups
    Assert-Menu ($g[0].items.Count -eq 12 -and $g[0].items[-1] -eq $items[13]) 'Wrapping failed'
    Start-Anchor 72 412
    Invoke-MenuDrag 72 227 161 167 20 9 290 {if([MenuMouse]::GetAsyncKeyState(1) -lt 0){Test-Anchor}}
    Complete-Anchor 'insert'
    $g=(Read-MenuLayout).groups
    Assert-Menu ($g[0].items[2] -eq $items[13]) 'Reorder failed'
    # 滚动条会影响标题宽度，按同行删除按钮的实际位置定位拖动手柄。
    Move-MenuPointer 550 369
    Wait-UI 180
    $condition=[System.Windows.Automation.PropertyCondition]::new([System.Windows.Automation.AutomationElement]::AutomationIdProperty,'WinStartPlus.DeleteGroup')
    $buttons=$el.FindAll([System.Windows.Automation.TreeScope]::Descendants,$condition)
    $button=$buttons | Where-Object {$_.Current.BoundingRectangle.Contains(($_.Current.BoundingRectangle.Left+1),369)} | Select-Object -First 1
    Assert-Menu ($null -ne $button) 'Missing third group controls'
    $gripX=$button.Current.BoundingRectangle.Right+19
    $beforeGroup=(Get-FileHash $layoutFile).Hash
    Invoke-MenuDrag $gripX 369 $gripX 168
    Assert-Menu ((Get-FileHash $layoutFile).Hash -eq $beforeGroup) 'Group moved onto a tile'
    Invoke-MenuDrag $gripX 369 $gripX 114 16 15 230 {
        if([MenuMouse]::GetAsyncKeyState(1) -lt 0){
            Assert-Menu ((Get-FileHash $layoutFile).Hash -eq $beforeGroup) 'Group saved before release'
        }
    }
    Assert-Menu ((Read-MenuLayout).groups[0].name -eq 'C') 'Last group immovable'
    Invoke-MenuClick 80 124
    Send-MenuKey '^a'
    Wait-UI 120
    Send-MenuKey '427{ENTER}'
    Wait-UI 500

    Assert-Menu ((Read-MenuLayout).groups[0].name -eq '427') 'Rename failed'
    Invoke-MenuClick 625 124
    Wait-UI
    $g=(Read-MenuLayout).groups
    Assert-Menu ($g[-1].ungrouped -and $g[-1].items[0] -eq $items[14]) 'Delete lost members'
}
function Get-OptionBounds([string]$name) {
    $control=Find-StartElement "WinStartPlus.$name"
    Assert-Menu ($control -and !$control.Current.BoundingRectangle.IsEmpty) "Missing option $name"
    $control.Current.BoundingRectangle
}
function Select-MenuOption([string]$name) {
    $r=Get-OptionBounds $name
    Invoke-MenuClick ($r.Left+12) ($r.Top+$r.Height/2)
}
function Test-Appearance {
    Reset-Fixture
    $power=(Find-StartElement 'PowerButton').Current.BoundingRectangle
    $user=(Find-StartElement 'UserTileButton').Current.BoundingRectangle
    $settings=Get-OptionBounds 'Settings'
    $devices=Get-OptionBounds 'Devices'
    Assert-Menu (!$power.IsEmpty -and !$user.IsEmpty -and $power.Right -le $user.Left -and
        $user.Right -le $settings.Left -and $settings.Right -le $devices.Left) 'Unexpected footer order'
    $panel=Get-PanelBox
    $version=(Find-StartElement 'WinStartPlusVersion').Current.BoundingRectangle
    Assert-Menu ($power.Left-$panel.Left -eq 27 -and $panel.Right-$devices.Right -eq 27) 'Asymmetric footer edges'
    Assert-Menu ($settings.Size -eq $power.Size -and $devices.Size -eq $power.Size) 'Footer button sizes'
    # 图标宽 18，图标与版本文字间距 6。
    Assert-Menu ([math]::Abs(($version.Left-24+$version.Right)-($panel.Left+$panel.Right)) -le 2) 'Brand not centered'
    Invoke-MenuClick 344 610 -Right
    $icon=Get-OptionBounds 'IconSize'
    $tile=Get-OptionBounds 'TileSize'
    $x=$icon.Left+12
    $y=$icon.Top+$icon.Height/2
    Invoke-MenuDrag $x $y ($icon.Right+10) $y
    Assert-Menu ((Read-MenuLayout).iconSize -eq 64) 'Icon max'
    Invoke-MenuDrag ($icon.Right-12) $y ($icon.Left-10) $y
    Assert-Menu ((Read-MenuLayout).iconSize -eq 12) 'Icon min'
    $y=$tile.Top+$tile.Height/2
    Invoke-MenuDrag ($tile.Left+12) $y ($tile.Right+10) $y
    Assert-Menu ((Read-MenuLayout).tileSize -eq 160) 'Tile max'
    Invoke-MenuDrag ($tile.Right-12) $y ($tile.Left-10) $y
    Assert-Menu ((Read-MenuLayout).tileSize -eq 32) 'Tile min'
    Select-MenuOption 'Labels'
    Assert-Menu ((Read-MenuLayout).showLabels) 'Labels on'
    Select-MenuOption 'Lock'
    Assert-Menu ((Read-MenuLayout).locked) 'Lock on'
    foreach($id in 'IconSize','TileSize','Labels'){
        Assert-Menu (!(Find-StartElement "WinStartPlus.$id").Current.IsEnabled) "Unlocked $id"
    }
    Close-Menu
    Open-Menu
    Invoke-MenuClick 344 610 -Right
    Select-MenuOption 'Lock'
    Assert-Menu (!(Read-MenuLayout).locked) 'Lock off'
    Select-MenuOption 'Labels'
    Assert-Menu (!(Read-MenuLayout).showLabels) 'Labels off'
    Close-Menu
}
function Test-Stress {
    Reset-Fixture
    Start-Anchor
    Move-MenuPointer 730 1017
    Wait-UI 180
    [MenuMouse]::Button(2)
    try {
        Wait-UI 65
        # 不松手，连续跨过一列、多列和搜索栏收缩临界点。
        for($loop=0;$loop -lt $Repeats;$loop++){
            foreach($step in (1..15 + 14..0)){
                if([MenuMouse]::GetAsyncKeyState(27) -lt 0){throw 'Cancelled by Escape'}
                Move-MenuPointer (730-42*$step) (1017-54*$step)
                Wait-UI 3
                Test-Anchor
            }
        }
        Wait-UI 200
    }finally{[MenuMouse]::Button(4)}
    Wait-UI 1050
    Complete-Anchor 'continuous-resize'
    Assert-Menu ((Get-PanelBox).Equals([Drawing.Rectangle]::new(12,30,721,990))) 'Continuous resize drift'
    Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($items -join '|')) 'Continuous resize changed order'
    Confirm-MenuActive
    Start-Anchor 72 352
    Move-MenuPointer 189 260
    Wait-UI 180
    [MenuMouse]::Button(2)
    try {
        Wait-UI 60
        for($loop=0;$loop -lt $Repeats;$loop++){
            foreach($step in (1..15 + 14..0)){
                if([MenuMouse]::GetAsyncKeyState(27) -lt 0){throw 'Cancelled by Escape'}
                Move-MenuPointer (189+32*$step) (260-6*$step)
                Wait-UI 4
                Test-Anchor
            }
        }
        # 回到本组行尾的空白区，禁止停在另一枚磁贴中央。
        Move-MenuPointer 358 260
        Wait-UI 330
    }finally{[MenuMouse]::Button(4)}
    Wait-UI 1100
    Complete-Anchor 'continuous-drag'
    Assert-Menu (((Read-MenuLayout).groups.items -join '|') -ceq ($items -join '|')) 'Continuous drag changed order'
}
function Test-Folders {
    # 此用例仅供独立测试账户使用。原生文件夹会改变 Windows 固定项，不能靠恢复 JSON 撤销。
    Assert-Menu ($AllowPinChanges -and $items.Count -eq 27) 'Requires -AllowPinChanges and 27 test pins'
    Close-Menu
    Stop-TestApp
    $fixture=Get-Content "$backup\layout.json" -Raw|ConvertFrom-Json
    $fixture.monitors[0].x=12
    $fixture.monitors[0].y=30
    $fixture.monitors[0].w=721
    $fixture.monitors[0].h=990
    $fixture.tileSize=56
    $fixture.iconSize=29
    $fixture.showLabels=$false
    $fixture | Add-Member -NotePropertyName locked -NotePropertyValue $false -Force
    $fixture.groups=@()
    $fixture|ConvertTo-Json -Depth 8|Set-Content $layoutFile -Encoding utf8NoBOM
    Start-TestApp
    Open-Menu
    Wait-UI 700
    $pins=@((Read-MenuLayout).groups.items)
    Assert-Menu ($pins.Count -eq 27) 'Incomplete pin snapshot'
    Close-Menu
    Stop-TestApp
    $fixture.groups=@(
        @{name='A';ungrouped=$false;items=@($pins[0..10])}
        @{name='B';ungrouped=$false;items=@($pins[24])}
        @{name='C';ungrouped=$false;items=@($pins[26],$pins[25])}
        @{name='D';ungrouped=$false;items=@($pins[11..23])}
    )
    $fixture|ConvertTo-Json -Depth 8|Set-Content $layoutFile -Encoding utf8NoBOM
    Start-TestApp
    Open-Menu
    Assert-Menu ((Get-PanelBox).Equals([Drawing.Rectangle]::new(12,30,721,990))) 'Unexpected panel'
    Start-Anchor
    Invoke-MenuDrag 132 352 72 260 32 15 650 {Test-Anchor} 1500
    $model=Read-MenuLayout
    Assert-Menu ($model.folderOrder.Count -eq 1 -and $model.groups[1].items[0] -eq $model.folderOrder[0] -and $model.groups[2].items[0] -eq $pins[26]) 'Incorrect folder target'
    Invoke-MenuDrag 72 352 72 260 14 6 90 {Test-Anchor} 1500
    $model=Read-MenuLayout
    Assert-Menu ($model.groups[2].items.Count -eq 0 -and $model.folderOrder.Count -eq 1) 'Folder rejected pin'
    Invoke-MenuClick 72 260
    Wait-UI 550
    foreach($i in 2,1,0){
        Confirm-MenuActive
        $r=Get-PanelBox
        Assert-Menu ($r.Width -eq 721 -and $r.Height -eq 990) 'Panel changed'
        Invoke-MenuDrag (229+96*$i) 456 667 746 32 15 650 {Test-Anchor} 1580
        $model=Read-MenuLayout
        Assert-Menu ($model.groups[-1].ungrouped -and $model.groups[-1].items.Count -eq (3-$i)) 'Folder extraction failed'
    }
    Close-Menu
    Assert-Menu (!$model.folderOrder.Count) 'Folder should be empty'
    Complete-Anchor 'folder'
}
Copy-Item -LiteralPath $layoutFile -Destination "$backup\layout.json"
Export-StartLayout -Path "$backup\before.json"
try {
    if($Scenario -eq 'Folders'){Test-Folders}
    if($Scenario -in 'Stress','All'){Test-Stress}
    if($Scenario -in 'Edges','All'){Test-Edges}
    if($Scenario -in 'FirstGroup','All'){Test-FirstGroup}
    if($Scenario -in 'Resize','All'){Test-Resize}
    if($Scenario -in 'Reorder','All'){Test-Reorder}
    if($Scenario -in 'Groups','All'){Test-Groups}
    if($Scenario -in 'Appearance','All'){Test-Appearance}
} catch {
    Write-Warning $_.Exception.Message
    throw
} finally {
    Close-Menu
    Close-Menu
    Stop-TestApp
    Copy-Item -LiteralPath "$backup\layout.json" -Destination $layoutFile -Force
    Start-TestApp
    [Windows.Forms.Cursor]::Position=$mouse
    Export-StartLayout -Path "$backup\after.json"
    Assert-Menu ((Get-FileHash "$backup\before.json").Hash -eq (Get-FileHash "$backup\after.json").Hash) 'Windows pins changed'
    Assert-Menu ((Get-FileHash "$backup\layout.json").Hash -eq (Get-FileHash $layoutFile).Hash) 'Layout changed'
    Write-Host 'Restored layout and verified Windows pins'
}
Write-Host "PASS $Scenario"
