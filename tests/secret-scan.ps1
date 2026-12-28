#requires -Version 7.2
param([string]$Archive)
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot
if ($Archive) { $Archive = (Resolve-Path $Archive).Path }
$dir = Join-Path $root ('build/scan-' + [guid]::NewGuid().ToString('N'))
git init --quiet $dir
if ($LASTEXITCODE) { throw '无法初始化临时仓库。' }
Push-Location $dir
try {
    Copy-Item "$root/.gitignore" .
    & "$root/scripts/install-secret-scan.ps1" -Archive $Archive
    foreach ($name in '.env','.env.local','sign.key','test.pem','file.pfx','file.p12','ssh.ppk',
                      'gitee.dpapi','credentials.json','secrets.json','layout.json','policy.bin') {
        git check-ignore -q -- "sub/$name"
        if ($LASTEXITCODE) { throw "忽略规则缺失 $name" }
    }
    git check-ignore -q -- .env.example
    if (!$LASTEXITCODE) { throw '不应忽略 .env.example' }
    function Test-Commit([string]$Expected) {
        $output = git -c user.name=Test -c user.email=test@example.invalid -c commit.gpgSign=false commit -qm '验证暂存区扫描' 2>&1 | Out-String
        if ($Expected) {
            if (!$LASTEXITCODE -or !$output.Contains($Expected) -or $output.Contains($sample)) {
                throw "未按预期拦截或输出包含模拟凭据 $Expected"
            }
        } elseif ($LASTEXITCODE) { throw '安全提交未通过。' }
    }
    $sample = [guid]::NewGuid().ToString('N')
    '安全示例' | Set-Content .env.example
    git add .env.example
    Test-Commit ''
    'test' | Set-Content '本地 文件.dpapi'
    git add -f '本地 文件.dpapi'
    Test-Commit '拒绝提交敏感文件'
    git restore --staged '本地 文件.dpapi'
    $line = 'gitee_token=' + $sample
    $line | Set-Content test.txt
    git add test.txt
    'clean' | Set-Content test.txt
    Test-Commit 'wsp-plaintext-credentials'
    git add test.txt
    $line | Set-Content test.txt
    Test-Commit ''
    'clean' | Set-Content test.txt
    '忽略规则、强制添加拦截、模拟凭据脱敏和部分暂存测试通过。'
} finally { Pop-Location }
