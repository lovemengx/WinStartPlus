#requires -Version 7.2
$credentialFile = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'WinStartPlus-Release\gitee.dpapi'
$repository = 'lovemengx/WinStartPlus'

function Save-GiteeCredential([securestring]$Secret) {
    if (!$IsWindows -or !$Secret.Length) { throw '需要 Windows 当前用户和非空令牌。' }
    $directory = [IO.Directory]::CreateDirectory((Split-Path $credentialFile))
    $temp = Join-Path $directory.FullName ([IO.Path]::GetRandomFileName())
    try {
        [IO.File]::WriteAllText($temp, (ConvertFrom-SecureString $Secret))
        [IO.File]::Move($temp, $credentialFile, $true)
    } finally {
        [IO.File]::Delete($temp)
    }
}

function Read-GiteeCredential {
    if (!$IsWindows -or ![IO.File]::Exists($credentialFile)) { throw '请先运行 scripts/set-gitee-token.ps1。' }
    try {
        ConvertTo-SecureString ([IO.File]::ReadAllText($credentialFile)) -ErrorAction Stop
    } catch { throw '当前 Windows 用户无法解密，请重新配置令牌。' }
}

# 仅允许向固定 API 主机发送凭据。禁止自动重定向，不记录请求、令牌或响应正文。
function Invoke-GiteeApi([securestring]$Secret, [string]$Path, [System.Net.Http.HttpContent]$Content) {
    $handler = [Net.Http.HttpClientHandler]::new()
    $handler.AllowAutoRedirect = $false
    $client = [Net.Http.HttpClient]::new($handler)
    $client.Timeout = [TimeSpan]::FromSeconds(90)
    $url = if ($Path -eq '/user/repos') {
        'https://gitee.com/api/v5/user/repos?q=WinStartPlus&per_page=1'
    } else { "https://gitee.com/api/v5/repos/$repository$Path" }
    try {
        $client.DefaultRequestHeaders.Authorization = [Net.Http.Headers.AuthenticationHeaderValue]::new(
            'token', [Net.NetworkCredential]::new('', $Secret).Password.Trim())
        $response = if ($Content) { $client.PostAsync($url, $Content).GetAwaiter().GetResult() }
                    else { $client.GetAsync($url).GetAwaiter().GetResult() }
        $status = [int]$response.StatusCode
        if ($status -eq 404 -and !$Content -and $Path.StartsWith('/releases/tags/')) { return $null }
        if (!$response.IsSuccessStatusCode) { throw 'HTTP' }
        $body = $response.Content.ReadAsStringAsync().GetAwaiter().GetResult()
        if ($body) { ConvertFrom-Json -InputObject $body }
    } catch {
        throw "Gitee 请求失败 (HTTP $status)。请检查网络、令牌有效期及 projects 权限。"
    } finally {
        if ($response) { $response.Dispose() }
        $client.Dispose()
    }
}

function Test-GiteeCredential([securestring]$Secret) {
    # 公开仓库的 permission 表示账户角色。另用需要 projects 的只读接口检查令牌范围。
    $null = Invoke-GiteeApi $Secret '/user/repos'
    $repo = Invoke-GiteeApi $Secret ''
    if ($repo.full_name -ne $repository) { throw '仓库不匹配。' }
    if (!$repo.permission.push -and !$repo.permission.admin) {
        throw '无法确认仓库写入权限，请检查账户及 projects 权限。'
    }
}
