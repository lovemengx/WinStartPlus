#requires -Version 7.2
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/../scripts/publish-gitee.ps1" -Tag v1.2.3
function Assert-Condition($Value) { if (!$Value) { throw "断言失败 $((Get-PSCallStack)[1].Position.Text)" } }

# 只使用随机测试凭据和临时目录，不接触本机发布令牌。
$credentialFile = Join-Path ([IO.Path]::GetTempPath()) ([IO.Path]::GetRandomFileName())
$value = [guid]::NewGuid().ToString()
$secret = ConvertTo-SecureString $value -AsPlainText -Force
try {
    Save-GiteeCredential $secret
    Assert-Condition (!([IO.File]::ReadAllText($credentialFile)).Contains($value))
    $copy = Read-GiteeCredential
    try { Assert-Condition ([Net.NetworkCredential]::new('', $copy).Password -ceq $value) }
    finally { $copy.Dispose() }
} finally {
    [IO.File]::Delete($credentialFile)
    $secret.Dispose()
}

$secret = $null
$gitee = "https://gitee.com/$repository"
$commit = '1' * 40
$source = @{id=42; tag_name=$Tag; name="测试 $Tag"; body="说明 + &"; prerelease=$true; assets=@()}
$hashes = @{'WinStartPlus.exe'='ABCD'}
$files = @{'WinStartPlus.exe'=[byte[]](1,2,3)}
$state = @{release=$null; creates=0; uploads=0; hash='ABCD'; interrupt=$true; projects=$false}
function Get-PublicHash { $state.hash }
function Invoke-WebRequest { @{Content=$Tag} }
function Invoke-RestMethod { $state.release }
function Invoke-GiteeApi($Secret, $Path, $Content) {
    if ($Path -eq '/user/repos') {
        if (!$state.projects) { throw '缺少 projects 权限' }
        return @()
    }
    if (!$Path) { return @{full_name=$repository; permission=@{push=$true}} }
    if ($Path -eq "/releases/tags/$Tag" -and !$Content) { return $state.release }
    $body = $Content.ReadAsStringAsync().GetAwaiter().GetResult()
    if ($Path -eq '/releases') {
        Assert-Condition ($body.Contains('prerelease=true') -and $body.Contains("target_commitish=$commit"))
        Assert-Condition ([Net.WebUtility]::UrlDecode($body).Contains("body=$($source.body)"))
        $state.creates++
        $state.release = $source.Clone()
        return $state.release
    }
    Assert-Condition ($Path -eq '/releases/42/attach_files' -and $body.Contains('WinStartPlus.exe'))
    if ($state.interrupt) { throw '模拟中断' }
    $state.uploads++
    $state.release.assets = @(@{name='WinStartPlus.exe'; browser_download_url="$gitee/releases/download/$Tag/WinStartPlus.exe"},
        @{name="$Tag.zip"; browser_download_url="$gitee/archive/refs/tags/$Tag.zip"})
}
try { Test-GiteeCredential $secret; throw '未拒绝权限不足的令牌' }
catch { if ($_.Exception.Message -ne '缺少 projects 权限') { throw } }
$state.projects = $true
Test-GiteeCredential $secret
$Publish = $false
$null = Sync-GiteeRelease
Assert-Condition (!$state.creates -and !$state.uploads)
$Publish = $true
try { Sync-GiteeRelease; throw '没有模拟中断' } catch { if ($_.Exception.Message -ne '模拟中断') { throw } }
$state.interrupt = $false
$null = Sync-GiteeRelease
$null = Sync-GiteeRelease
$state.hash = 'FFFF'
try { Sync-GiteeRelease; throw '未拒绝冲突' } catch { if ($_.Exception.Message -notmatch '哈希不符') { throw } }
$state.release.prerelease = $false
try { Sync-GiteeRelease; throw '未拒绝状态不一致' } catch { if ($_.Exception.Message -notmatch '预览状态') { throw } }
Assert-Condition ($state.creates -eq 1 -and $state.uploads -eq 1)
'DPAPI 和 Gitee 离线发布测试通过。'
