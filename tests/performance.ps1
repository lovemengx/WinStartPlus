param([ValidateRange(1,100)][int]$Cycles=10)
$ErrorActionPreference='Stop'
$runs=$Cycles
. "$PSScriptRoot\window.ps1" -Cycles 0
if(Test-StartActive){throw 'Close Start first'}
# 记录从发送快捷键到首个可见变化、磁贴区接近稳定画面的耗时。只在内存中比较图像。
function Get-MenuSample {
    $graphics.CopyFromScreen($x,$y,0,0,$bitmap.Size)
    $data=$bitmap.LockBits($region,'ReadOnly','Format32bppArgb')
    try {[Runtime.InteropServices.Marshal]::Copy($data.Scan0,$pixels,0,$pixels.Length)}
    finally {$bitmap.UnlockBits($data)}
}
function Close-TestMenu {
    if(Test-StartActive){[Windows.Forms.SendKeys]::SendWait('{ESC}')}
}
Add-Type @'
public static class FrameDiff {
    public static double Error(byte[] a,byte[] b) {
        long sum=0;
        for(int i=0;i<a.Length;i+=12)
            for(int c=0;c<3;c++) sum+=System.Math.Abs(a[i+c]-b[i+c]);
        return sum*4.0/a.Length;
    }
}
'@
[Windows.Forms.SendKeys]::SendWait('^{ESC}')
try {
    Start-Sleep -Milliseconds 1100
    if(!(Test-StartActive)){throw 'Start unavailable'}
    $r=(Find-StartElement 'SearchBoxToggleButton').Current.BoundingRectangle
    if($r.Width -lt 200){throw 'Use a normal-width panel'}
    $x=[int]$r.Left
    $y=[int]$r.Top+70
    $width=[Math]::Min(540,[int]$r.Width)
    $region=[Drawing.Rectangle]::new(0,0,$width,120)
    $bitmap=[Drawing.Bitmap]::new($width,120)
    $graphics=[Drawing.Graphics]::FromImage($bitmap)
    $pixels=[byte[]]::new($width*120*4)
    Get-MenuSample
    $reference=$pixels.Clone()
} finally {Close-TestMenu}
Start-Sleep -Milliseconds 550
$results=@()
try {
    for($i=1;$i -le $runs;$i++){
        Get-MenuSample
        $closed=$pixels.Clone()
        $contrast=[FrameDiff]::Error($reference,$closed)
        if($contrast -lt 5){throw 'Insufficient contrast with the desktop'}
        $first=$stable=$streak=0
        $watch=[Diagnostics.Stopwatch]::StartNew()
        [Windows.Forms.SendKeys]::SendWait('^{ESC}')
        try {
            while($watch.ElapsedMilliseconds -lt 1800){
                Get-MenuSample
                $t=$watch.ElapsedMilliseconds
                if(!$first -and [FrameDiff]::Error($pixels,$closed) -gt 0.08*$contrast){$first=$t}
                if([FrameDiff]::Error($pixels,$reference) -lt 3){
                    if(!$streak){$stable=$t}
                    if(++$streak -ge 3){break}
                }else{$streak=0}
                Start-Sleep -Milliseconds 6
            }
            if(!$first -or $streak -lt 3 -or !(Test-StartActive)){throw "Unstable opening $i ($first, $stable)"}
            $results+=[pscustomobject]@{Cycle=$i;FirstMs=$first;SettledMs=$stable}
        } finally {Close-TestMenu}
        Start-Sleep -Milliseconds 500
    }
}finally{$graphics.Dispose();$bitmap.Dispose()}
$results
