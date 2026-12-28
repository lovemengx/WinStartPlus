#requires -Version 7.2
param([switch]$Check)
$ErrorActionPreference = 'Stop'
. "$PSScriptRoot/gitee-api.ps1"

if ($Check) {
    $secret = Read-GiteeCredential
    try { Test-GiteeCredential $secret } finally { $secret.Dispose() }
    Write-Output 'Gitee 本机解密及仓库权限检查通过。'
    return
}

Add-Type -AssemblyName PresentationFramework
$window = [Windows.Window]::new()
$window.Title = 'WinStartPlus · Gitee 令牌设置'
$window.SizeToContent = 'WidthAndHeight'
$window.WindowStartupLocation = 'CenterScreen'
$window.ResizeMode = 'NoResize'
$window.Topmost = $true
$panel = [Windows.Controls.StackPanel]::new()
$panel.Margin = 22
$panel.Width = 430
$window.Content = $panel
$label = [Windows.Controls.TextBlock]::new()
$label.Text = "请输入有 projects 权限的 Gitee 私人令牌。仅向 gitee.com 发送令牌。" + [Environment]::NewLine + "仓库　$repository　　存储　Windows 当前用户 DPAPI"
$label.TextWrapping = 'Wrap'
[void]$panel.Children.Add($label)
$box = [Windows.Controls.PasswordBox]::new()
$box.Margin = '0,16,0,12'
$box.Padding = 6
[void]$panel.Children.Add($box)
$button = [Windows.Controls.Button]::new()
$button.Content = '验证并加密保存'
$button.Padding = 7
$button.IsDefault = $true
[void]$panel.Children.Add($button)
$button.Add_Click({ if ($box.SecurePassword.Length) { $window.DialogResult = $true } })
$window.Add_ContentRendered({ [void]$box.Focus() })
if (!$window.ShowDialog()) { throw '已取消，原有配置不变。' }
$secret = $box.SecurePassword
$box.Clear()
try {
    Test-GiteeCredential $secret
    Save-GiteeCredential $secret
    Write-Output 'Gitee 凭据已验证并加密保存。'
} finally { $secret.Dispose() }
