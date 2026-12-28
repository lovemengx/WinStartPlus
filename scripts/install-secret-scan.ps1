#requires -Version 7.2
param([string]$Archive)
$ErrorActionPreference = 'Stop'
if (!$IsWindows) { throw '需要 Windows x64、Git for Windows 和 PowerShell 7。' }
git rev-parse --absolute-git-dir | Out-Null
if ($LASTEXITCODE) { throw '未找到 Git 仓库。' }
$custom = git config --get core.hooksPath
if ($LASTEXITCODE -ne 1) { throw "已配置 core.hooksPath ($custom)，请先检查已有钩子。" }
$hooks = git rev-parse --path-format=absolute --git-path hooks
if ($LASTEXITCODE) { throw '无法定位 Git 钩子目录。' }
$target = Join-Path $hooks 'pre-commit'
if ((Test-Path $target) -and !(Select-String -LiteralPath $target -SimpleMatch '# WinStartPlus secret scan' -Quiet)) {
    throw '未覆盖现有 pre-commit 钩子。'
}
$temp = [IO.Directory]::CreateDirectory((Join-Path ([IO.Path]::GetTempPath()) ([IO.Path]::GetRandomFileName())))
try {
    if (!$Archive) {
        $Archive = Join-Path $temp.FullName 'gitleaks.zip'
        Invoke-WebRequest 'https://github.com/gitleaks/gitleaks/releases/download/v8.30.1/gitleaks_8.30.1_windows_x64.zip' -OutFile $Archive
    }
    if ((Get-FileHash -LiteralPath $Archive).Hash -ne 'D29144DEFF3A68AA93CED33DDDF84B7FDC26070ADD4AA0F4513094C8332AFC4E') {
        throw 'Gitleaks 压缩包 SHA-256 不匹配。'
    }
    Expand-Archive -LiteralPath $Archive -DestinationPath $temp.FullName
    $tools = [IO.Directory]::CreateDirectory((Join-Path $hooks 'wsp-scan'))
    Copy-Item (Join-Path $temp.FullName 'gitleaks.exe') $tools.FullName -Force
    Copy-Item "$PSScriptRoot/gitleaks.toml" $tools.FullName -Force
    $script = [IO.File]::ReadAllText("$PSScriptRoot/pre-commit").Replace([string][char]13,'')
    [IO.File]::WriteAllText($target, $script)
    Write-Output '已在本仓库安装提交前敏感信息扫描。'
} finally {
    $temp.Delete($true)
}
