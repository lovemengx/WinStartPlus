#requires -Version 7.2
[CmdletBinding()]
param(
    [Parameter(Mandatory)][ValidatePattern('^v[0-9]+\.[0-9]+\.[0-9]+$')][string]$Tag,
    [string]$AssetDirectory = (Join-Path $PSScriptRoot '../dist'),
    [switch]$Publish
)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/gitee-api.ps1"

function Get-GitHubCommit {
    $ref = (Invoke-RestMethod "$github/git/ref/tags/$Tag").object
    if ($ref.type -eq 'tag') { $ref = (Invoke-RestMethod "$github/git/tags/$($ref.sha)").object }
    if ($ref.type -ne 'commit' -or $ref.sha -notmatch '^[a-f0-9]{40}$') { throw '无法确认 GitHub 标签提交。' }
    return $ref.sha
}

function Get-GiteeCommit {
    for ($page = 1; $page -le 100; $page++) {
        $tags = Invoke-GiteeApi $secret "/tags?per_page=100&page=$page"
        foreach ($item in $tags) {
            if ($item.name -ceq $Tag) { return $item.commit.sha }
        }
        if (@($tags).Count -lt 100) { break }
    }
    throw 'Gitee 缺少对应标签，请等待镜像同步后重试。'
}

function Get-PublicHash([string]$Url) {
    $temp = [IO.Path]::GetTempFileName()
    try {
        Invoke-WebRequest $Url -OutFile $temp -TimeoutSec 120
        return (Get-FileHash -LiteralPath $temp -Algorithm SHA256).Hash
    } finally { [IO.File]::Delete($temp) }
}

function Assert-Release($Release) {
    if (!$Release.id -or $Release.tag_name -cne $Tag -or $Release.name -cne $source.name -or
        $Release.prerelease -ne $source.prerelease -or
        $Release.body.Replace("`r`n","`n").TrimEnd() -cne $source.body.Replace("`r`n","`n").TrimEnd()) {
        throw 'Gitee 的标签、标题、说明或预览状态不一致，停止发布。'
    }
}

function New-GiteeRelease {
    $fields = [Collections.Generic.Dictionary[string,string]]::new()
    $fields.Add('tag_name', $Tag)
    $fields.Add('target_commitish', $commit)
    $fields.Add('name', $source.name)
    $fields.Add('body', $source.body)
    $fields.Add('prerelease', $source.prerelease.ToString().ToLowerInvariant())
    $form = [Net.Http.FormUrlEncodedContent]::new($fields)
    try { Invoke-GiteeApi $secret '/releases' $form } finally { $form.Dispose() }
}

function Add-GiteeAsset([long]$ReleaseId, [string]$Name) {
    $form = [Net.Http.MultipartFormDataContent]::new()
    try {
        $file = [Net.Http.ByteArrayContent]::new($files[$Name])
        $file.Headers.ContentType = [Net.Http.Headers.MediaTypeHeaderValue]::new('application/octet-stream')
        $form.Add($file, 'file', $Name)
        $null = Invoke-GiteeApi $secret "/releases/$ReleaseId/attach_files" $form
    } finally { $form.Dispose() }
}

function Get-MissingAssets($Release) {
    $found = @()
    foreach ($asset in $Release.assets) {
        $url = $asset.browser_download_url
        if ($url -cin @("$gitee/archive/refs/tags/$Tag.zip","$gitee/archive/refs/tags/$Tag.tar.gz")) { continue }
        $name = $asset.name
        if ($name -cnotin $hashes.Keys -or $name -cin $found -or
            $url -cne "$gitee/releases/download/$Tag/$name") { throw "Gitee 存在异常附件 $name。" }
        if ((Get-PublicHash $url) -ne $hashes[$name]) { throw "Gitee 附件 $name 哈希不符，拒绝覆盖。" }
        $found += $name
    }
    foreach ($name in $hashes.Keys) { if ($name -cnotin $found) { $name } }
}

function Sync-GiteeRelease {
    $existing = Invoke-GiteeApi $secret "/releases/tags/$Tag"
    if ($existing) { Assert-Release $existing }
    $missing = @(Get-MissingAssets $existing)
    if (!$Publish -and (!$existing -or $missing.Count)) {
        Write-Output "只读预检通过。已有发行版 $([bool]$existing)，待上传 $($missing -join ', ')。"
        return
    }
    if (!$existing) {
        $existing = New-GiteeRelease
        Assert-Release $existing
    }
    foreach ($name in $missing) { Add-GiteeAsset $existing.id $name }
    # 公开页面与附件均匿名读取，验证普通用户可访问。
    $public = Invoke-RestMethod "https://gitee.com/api/v5/repos/$repository/releases/tags/$Tag"
    Assert-Release $public
    if ($public.id -ne $existing.id -or @(Get-MissingAssets $public).Count) {
        throw 'Gitee 公开发行版尚不完整，请稍后重新核验。'
    }
    if (!(Invoke-WebRequest "$gitee/releases/tag/$Tag").Content.Contains($Tag)) { throw 'Gitee 发布页核验失败。' }
    Write-Output "$Tag 双平台发行信息及附件核验通过。"
}

function Start-GiteeSync {
    $github = "https://api.github.com/repos/$repository"
    $gitee = "https://gitee.com/$repository"
    $secret = Read-GiteeCredential
    try {
        Test-GiteeCredential $secret
        $commit = Get-GitHubCommit
        if ((Get-GiteeCommit) -ne $commit) { throw '两平台标签提交不一致。' }
        $source = Invoke-RestMethod "$github/releases/tags/$Tag"
        if ($source.draft -or $source.tag_name -cne $Tag -or !$source.name -or !$source.body) {
            throw '需要已公开的 GitHub 发行版。'
        }
        $page = "https://github.com/$repository/releases"
        if (!(Invoke-WebRequest "$page/tag/$Tag").Content.Contains($Tag)) { throw 'GitHub 发布页核验失败。' }
        $raw = "https://raw.githubusercontent.com/$repository/$commit"
        $readme = (Invoke-WebRequest "$raw/README.md").Content
        $version = (Invoke-WebRequest "$raw/src/version.h").Content
        if (!$readme.Contains("[下载 WinStartPlus $Tag]($page/download/$Tag/WinStartPlus.exe)") -or
            !$readme.Contains("## 本次更新 · $Tag") -or
            !$version.Contains('#define WSP_VERSION_TEXT "' + $Tag.Substring(1) + '"')) {
            throw 'GitHub 对应提交的 README、下载链接或版本号不匹配。'
        }
        $files = @{}
        $hashes = @{}
        foreach ($asset in $source.assets) {
            $name = $asset.name
            if ($name -notmatch '^[a-zA-Z0-9][a-zA-Z0-9_.-]*$' -or $hashes.ContainsKey($name) -or
                $asset.browser_download_url -cne "$page/download/$Tag/$name") { throw "异常附件 $name。" }
            $path = Join-Path $AssetDirectory $name
            $files[$name] = [IO.File]::ReadAllBytes((Get-Item -LiteralPath $path).FullName)
            $hash = [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($files[$name]))
            if ((Get-PublicHash $asset.browser_download_url) -ne $hash) { throw "GitHub 附件 $name 与本地不一致。" }
            $hashes[$name] = $hash
            Write-Output "$name SHA-256 $hash"
        }
        if ('WinStartPlus.exe' -cnotin $hashes.Keys) { throw '缺少 WinStartPlus.exe。' }
        Write-Output "$Tag $commit"
        Sync-GiteeRelease
    } finally { $secret.Dispose() }
}

if ($MyInvocation.InvocationName -ne '.') { Start-GiteeSync }
