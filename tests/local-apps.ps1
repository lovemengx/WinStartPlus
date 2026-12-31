param([ValidateRange(1,100)][int]$Count=100,[int]$First=1,[int]$Seed=73142,[switch]$Mixed)
$ErrorActionPreference='Stop'
. "$PSScriptRoot\menu-input.ps1"
$random=[Random]::new($Seed)
if($Mixed){$Count=8}
function Send-QuickDrop([int]$x,[int]$y,[int]$toX,[int]$toY){
    Confirm-MenuActive
    Move-MenuPointer $x $y
    Wait-UI ($random.Next(16,31))
    [MenuMouse]::Button(2)
    try{
        Wait-UI ($random.Next(23,35))
        $steps=$random.Next(5,9)
        for($step=1;$step -le $steps;$step++){
            if([MenuMouse]::GetAsyncKeyState(27) -lt 0){throw 'Cancelled'}
            Move-MenuPointer ($x+($toX-$x)*$step/$steps+$random.Next(-2,3)) ($y+($toY-$y)*$step/$steps+$random.Next(-2,3))
            Wait-UI ($random.Next(6,13))
        }
        Wait-UI ($random.Next(27,51))
    }finally{[MenuMouse]::Button(4)}
    Wait-UI ($random.Next(44,84))
}
function Assert-Mixed([int]$step){
    Wait-UI 270
    $live=Read-MenuLayout
    Assert-Menu ($live.groups.Count -eq $before.groups.Count) "Group count at $step"
    for($j=0;$j -lt 4;$j++){
        $sequence=@(foreach($k in $live.groups[$j].items){
            if($k -like 'local:*'){$live.localApps.$k.name}else{$k}
        })
        Assert-Menu (($sequence -join '|') -ceq ($model[$j] -join '|')) "Group $j diverged at step $step"
    }
}
$before=Read-MenuLayout
Assert-Menu (!$before.locked -and !$before.localApps -and $before.tileSize -eq 56 -and !$before.groups[0].collapsed -and $before.groups[0].items.Count -eq 1) 'Use a clean test group with one native app'
Assert-Menu (!(Test-StartActive)) 'Close Start before running'
$out=Join-Path "$PSScriptRoot\..\build" ("local-"+[guid]::NewGuid().ToString('N'))
New-Item -Type Directory $out|Out-Null
"Seed $Seed, output $out"
Copy-Item $layoutFile "$out\layout.json"
Export-StartLayout -Path "$out\before.json"
try{
    Open-Menu
    Wait-UI 900
    $b=Get-PanelBox
    Assert-Menu ($b.Width -eq 709 -and $b.Height -eq 990) 'Unexpected Start dimensions'
    Invoke-MenuClick ($b.Left+644) ($b.Top+136) -Right
    $scan=Find-StartElement 'WinStartPlus.Scan'
    $lock=Find-StartElement 'WinStartPlus.Lock'
    Assert-Menu ($scan -and $lock -and $lock.Current.BoundingRectangle.Right -lt $b.Right) 'Clipped flyout'
    $scan.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
    $timeout=[Diagnostics.Stopwatch]::StartNew()
    do{
        Wait-UI 180
        $filter=Find-StartElement 'WinStartPlus.Filter'
        $badge=Find-StartElement 'WinStartPlus.Count'
    }until(($filter -and [int]$badge.Current.Name -ge $Count) -or $timeout.Elapsed.TotalSeconds -gt 25)
    Assert-Menu ($filter -and [int]$badge.Current.Name -ge $Count) 'Scan incomplete'
    $filter.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue('Fixture')
    Wait-UI 650
    $x=$b.Left+70
    $y=[int]$filter.Current.BoundingRectangle.Bottom+27
    if($Mixed){
        $model=@{}
        for($i=0;$i -lt 4;$i++){
            $g=$before.groups[$i]
            Assert-Menu (!$g.collapsed -and $g.items.Count -eq 1) "Invalid group $i"
            $model[$i]=[Collections.Generic.List[string]]::new()
            $model[$i].Add($g.items[0])
        }
        for($i=0;$i -lt 8;$i++){
            $j=$i%4
            $model[$j].Insert(0,('Fixture {0:d2}' -f ($First+$i)))
            Send-QuickDrop $x $y ($b.X+48) ($b.Y+137+90*$j)
        }
        Assert-Mixed 0
        for($step=1;$step -le 500;$step++){
            if($step -le 200){
                $from=$to=$random.Next(4)
                $col=1
            }elseif($step%2){
                $from=$random.Next(4)
                $to=($from+$random.Next(1,4))%4
                $col=0
            }else{
                $from,$to=$to,$from
                $col=0
            }
            $key=$model[$from][$col]
            $model[$from].RemoveAt($col)
            $model[$to].Insert(0,$key)
            Send-QuickDrop ($b.X+57+58*$col) ($b.Y+137+90*$from) ($b.X+48) ($b.Y+137+90*$to)
            if($step%19 -eq 0 -or $step -eq 500){Assert-Mixed $step}
            if($step%100 -eq 0){"Mixed step $step"}
        }
        "Verified 200 reorders and 300 cross-group moves"
        return
    }
    $expected=[Collections.Generic.List[string]]::new()
    for($i=0;$i -lt $Count;$i++){
        $expected.Insert(0,('Fixture {0:d2}' -f ($First+$i)))
        Invoke-MenuDrag $x $y ($b.Left+$random.Next(45,55)) ($b.Top+$random.Next(125,137)) ($random.Next(5,9)) ($random.Next(6,12)) ($random.Next(23,52)) $null ($random.Next(34,67))
        Confirm-MenuActive
    }
    Wait-UI 950
    $after=Read-MenuLayout
    $actual=@($after.groups[0].items | Where-Object {$_ -like 'local:*'} | ForEach-Object {$after.localApps.$_.name})
    Assert-Menu (($actual -join '|') -ceq ($expected -join '|')) 'Missed or reordered a drop'
    Assert-Menu ($after.groups.Count -eq $before.groups.Count) 'Unexpected new group'
    $picture=Get-MenuFrame $b
    try{$picture.Save("$out\result.png",[Drawing.Imaging.ImageFormat]::Png)}finally{$picture.Dispose()}
    "Verified $Count local additions in order"
}finally{
    Export-StartLayout -Path "$out\after.json"
    Assert-Menu ((Get-FileHash "$out\before.json").Hash -eq (Get-FileHash "$out\after.json").Hash) 'Native pins changed'
}
