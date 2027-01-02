param([switch]$Probe,[switch]$Test,[switch]$Resources,[switch]$Drawer)
$ErrorActionPreference = "Stop"
Set-Location $PSScriptRoot
$dev = $env:VSINSTALLDIR
if (!$dev) {
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (Test-Path $vswhere) {
        $dev = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    }
    if (!$dev) {
        $dev = Get-Item 'D:\Program Files\Microsoft Visual Studio\18\Community' -ErrorAction SilentlyContinue
    }
}
if (!$dev) { throw "Set VSINSTALLDIR to your Visual Studio C++ installation." }
$vc = Join-Path $dev 'VC\Auxiliary\Build\vcvars64.bat'
if (!(Test-Path $vc)) { throw "Missing $vc" }
$vars = & cmd.exe /d /c "call `"$vc`" >nul && set"
if ($LASTEXITCODE) { throw "vcvars64 failed" }
foreach ($line in $vars) {
    if ($line -match '^([^=]+)=(.*)$') { [Environment]::SetEnvironmentVariable($matches[1],$matches[2],'Process') }
}
New-Item -ItemType Directory -Force build,dist | Out-Null
$flags = '/nologo','/std:c++20','/permissive-','/O1','/MT','/EHsc','/utf-8','/W4','/DNOMINMAX','/DUNICODE','/D_UNICODE','/DWIN32_LEAN_AND_MEAN','/Fo:build\'
function Invoke-Compiler {
    & cl.exe @flags @args
    if ($LASTEXITCODE) {throw "C++ build failed"}
}
if ($Drawer) {
    Invoke-Compiler tests\core\dual-layout.cpp /Fe:build\dual-layout.exe windowsapp.lib ole32.lib shell32.lib
    & .\build\dual-layout.exe
    if ($LASTEXITCODE) { throw 'Dual layout tests failed' }
    exit 0
}
if ($Probe) {
    Invoke-Compiler /LD tests\layout-probe.cpp /Fe:build\layout-snapshot.dll windowsapp.lib ole32.lib user32.lib /link /implib:build\layout-probe.lib
    Invoke-Compiler tests\preflight.cpp /Fe:build\preflight.exe ole32.lib user32.lib
    & .\build\preflight.exe
    exit $LASTEXITCODE
}


$updateSources = Get-ChildItem src\update\*.cpp -Exclude controller.cpp,dialog.cpp | ForEach-Object FullName
$adminSources = Get-ChildItem src\admin\*.cpp | ForEach-Object FullName
$updateLibs = 'winhttp.lib','bcrypt.lib','version.lib','windowsapp.lib','user32.lib','wtsapi32.lib','userenv.lib','dwmapi.lib'
if ($Test) {
    Invoke-Compiler /DWSP_TEST_PIPE tests\layout.cpp tests\core\grid.cpp tests\platform\startup.cpp tests\platform\dll-cache.cpp tests\update\updates.cpp @updateSources @adminSources /Fe:build\layout-tests.exe @updateLibs advapi32.lib ole32.lib shell32.lib
    & .\build\layout-tests.exe
    if($LASTEXITCODE) { throw 'Tests failed' }
    Invoke-Compiler tests\update\refresh.cpp src\update\releases.cpp src\update\controller.cpp /Fe:build\controller-tests.exe @updateLibs ole32.lib
    & .\build\controller-tests.exe
    if($LASTEXITCODE) { throw 'Update controller tests failed' }
    Invoke-Compiler tests\admin\admin.cpp @adminSources /Fe:build\admin-tests.exe @updateLibs advapi32.lib ole32.lib shell32.lib
    & .\build\admin-tests.exe
    if($LASTEXITCODE) { throw 'Administrator tests failed' }
    exit 0
}
# 多个界面源文件复用相同的 WinRT 预编译头，最终仍嵌入一个 EXE。
# 当前 MSVC 组合下 /MP 配共享 PCH 不会实际编译其余源文件，因此逐个编译后再链接。
Invoke-Compiler /c /Ycsession.h /Fpbuild\ui.pch src\ui\session.cpp
$uiSources = Get-ChildItem -Path src\ui\*.cpp -Exclude session.cpp
foreach ($uiSource in $uiSources) {
    Invoke-Compiler /c /Yusession.h /Fpbuild\ui.pch $uiSource.FullName
}
$uiObjects = @('build\session.obj') + @($uiSources | ForEach-Object { Join-Path 'build' ($_.BaseName + '.obj') })
& link.exe /nologo /DLL /OUT:build\WinStartPlus.ui.dll @uiObjects windowsapp.lib ole32.lib user32.lib shell32.lib gdi32.lib dwmapi.lib /IMPLIB:build\WinStartPlus.ui.lib /OPT:REF /OPT:ICF
if ($LASTEXITCODE) { throw 'UI build failed' }
$version = (Select-String '^#define WSP_VERSION_TEXT "(\d+\.\d+\.\d+)"' src\version.h).Matches[0].Groups[1].Value
& rc.exe /nologo /d "WSP_VERSION=$($version.Replace('.',',')),0" /fo build\winstartplus.res src\winstartplus.rc
if($LASTEXITCODE) {throw 'Resource build failed'}
if ($Resources) {
    Invoke-Compiler tests\resources.cpp tests\platform\window-picker.cpp @updateSources @adminSources @updateLibs build\winstartplus.res /Fe:build\resource-tests.exe ole32.lib shell32.lib advapi32.lib dwmapi.lib gdi32.lib psapi.lib /link /MANIFEST:NO
    & .\build\resource-tests.exe
    if ($LASTEXITCODE) { throw 'Resource stability tests failed' }
    exit 0
}
Invoke-Compiler src\main.cpp src\platform\app-classifier.cpp wevtapi.lib sfc.lib propsys.lib wintrust.lib crypt32.lib src\update\controller.cpp src\update\dialog.cpp dwmapi.lib @updateSources @adminSources @updateLibs build\winstartplus.res /Fe:dist\WinStartPlus.exe ole32.lib shell32.lib advapi32.lib gdi32.lib /link /SUBSYSTEM:WINDOWS /MANIFEST:NO /OPT:REF /OPT:ICF
Get-Item dist\WinStartPlus.exe | Select-Object FullName,Length
