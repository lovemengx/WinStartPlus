#pragma once
#include <windows.h>
#include <string_view>
#include <initializer_list>

namespace plusmenu::category {
using Text = std::wstring_view;
inline bool equal(Text a, Text b) {
    return a.size() == b.size() && (a.empty() || CompareStringOrdinal(a.data(), int(a.size()), b.data(),
                                                                      int(b.size()), TRUE) == CSTR_EQUAL);
}
inline bool oneOf(Text value, std::initializer_list<Text> values) {
    for (auto item : values)
        if (equal(value, item))
            return true;
    return false;
}
inline bool strip(Text& value, Text prefix) {
    if (!equal(value.substr(0, prefix.size()), prefix))
        return false;
    value.remove_prefix(prefix.size());
    return true;
}

// 按 Windows 组件身份归类。包系列名含发布者标识，不依赖显示名、版本或商店安装方式。
inline bool inboxPackage(Text family) {
    if (oneOf(family,
              {L"windows.immersivecontrolpanel_cw5n1h2txyewy", L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy",
               L"MicrosoftWindows.Client.CoreAI_cw5n1h2txyewy",
               L"Microsoft.Windows.SecHealthUI_cw5n1h2txyewy",
               L"Microsoft.Windows.ShellExperienceHost_cw5n1h2txyewy",
               L"Microsoft.Windows.Cortana_cw5n1h2txyewy"}))
        return true;
    const auto split = family.rfind(L'_');
    if (split == Text::npos || !equal(family.substr(split), L"_8wekyb3d8bbwe"))
        return false;
    auto name = family.substr(0, split);
    if (equal(name, L"MicrosoftCorporationII.WindowsSubsystemForLinux") ||
        equal(name, L"MicrosoftCorporationII.QuickAssist"))
        return true;
    return strip(name, L"Microsoft.") && oneOf(name, {L"WindowsCalculator",
                                                      L"WindowsCamera",
                                                      L"WindowsNotepad",
                                                      L"Paint",
                                                      L"MSPaint",
                                                      L"Windows.Photos",
                                                      L"OneDrive.Photos",
                                                      L"WindowsStore",
                                                      L"MicrosoftStickyNotes",
                                                      L"WindowsTerminal",
                                                      L"ScreenSketch",
                                                      L"WindowsSoundRecorder",
                                                      L"WindowsAlarms",
                                                      L"WindowsMaps",
                                                      L"WindowsFeedbackHub",
                                                      L"GetHelp",
                                                      L"Getstarted",
                                                      L"WindowsScan",
                                                      L"SecHealthUI",
                                                      L"ZuneMusic",
                                                      L"ZuneVideo",
                                                      L"YourPhone",
                                                      L"windowscommunicationsapps",
                                                      L"OutlookForWindows",
                                                      L"BingWeather",
                                                      L"BingNews",
                                                      L"MixedReality.Portal",
                                                      L"XboxGamingOverlay",
                                                      L"XboxGameOverlay",
                                                      L"XboxApp",
                                                      L"GamingApp",
                                                      L"MicrosoftSolitaireCollection",
                                                      L"Microsoft3DViewer",
                                                      L"MicrosoftEdge",
                                                      L"WindowsBackup",
                                                      L"Family",
                                                      L"PowerAutomateDesktop"});
}

inline bool systemTool(Text file, Text args) {
    if (equal(file, L"taskmgr.exe"))
        return args.empty() || equal(args, L"/7");
    if (equal(file, L"perfmon.exe"))
        return args.empty() || equal(args, L"/res");
    if (oneOf(file, {L"comexp.msc", L"compmgmt.msc", L"eventvwr.msc", L"secpol.msc", L"perfmon.msc",
                     L"taskschd.msc", L"printmanagement.msc", L"services.msc", L"wf.msc", L"devmgmt.msc",
                     L"diskmgmt.msc", L"virtmgmt.msc", L"gpedit.msc", L"lusrmgr.msc", L"certmgr.msc",
                     L"certlm.msc"}))
        return args.empty() || equal(args, L"/s");
    return args.empty() && oneOf(file, {L"charmap.exe",
                                        L"cleanmgr.exe",
                                        L"cmd.exe",
                                        L"dfrgui.exe",
                                        L"iscsicpl.exe",
                                        L"LiveCaptions.exe",
                                        L"magnify.exe",
                                        L"MdSched.exe",
                                        L"msconfig.exe",
                                        L"msinfo32.exe",
                                        L"narrator.exe",
                                        L"odbcad32.exe",
                                        L"osk.exe",
                                        L"psr.exe",
                                        L"RecoveryDrive.exe",
                                        L"voiceaccess.exe",
                                        L"WFS.exe",
                                        L"mstsc.exe",
                                        L"control.exe",
                                        L"mmc.exe",
                                        L"wsl.exe",
                                        L"notepad.exe",
                                        L"mspaint.exe",
                                        L"calc.exe",
                                        L"regedit.exe",
                                        L"snippingtool.exe",
                                        L"dxdiag.exe",
                                        L"resmon.exe",
                                        L"quickassist.exe",
                                        L"wscript.exe",
                                        L"optionalfeatures.exe",
                                        L"WindowsPowerShell\\v1.0\\powershell.exe",
                                        L"WindowsPowerShell\\v1.0\\powershell_ise.exe"});
}
inline bool windowsPath(Text path, Text windows, Text args) {
    if (!(strip(path, L"%windir%") || strip(path, L"%systemroot%") ||
          (!windows.empty() && strip(path, windows))))
        return false;
    if (strip(path, L"\\system32\\") || strip(path, L"\\syswow64\\"))
        return systemTool(path, args);
    return args.empty() && oneOf(path, {L"\\regedit.exe", L"\\explorer.exe", L"\\notepad.exe"});
}
inline bool builtIn(Text id, Text windows, Text target = {}, Text args = {}) {
    const auto sep = id.find(L'!');
    if (sep != Text::npos && sep + 1 < id.size())
        return inboxPackage(id.substr(0, sep));
    if (oneOf(id, {L"Microsoft.Windows.AdministrativeTools", L"Microsoft.Windows.ControlPanel",
                   L"Microsoft.Windows.Explorer", L"Microsoft.Windows.MediaPlayer32",
                   L"Microsoft.Windows.RemoteDesktop", L"Microsoft.Windows.Shell.RunDialog", L"Microsoft.WSL",
                   L"MSEdge", L"Microsoft.Windows.CommandPrompt"}))
        return true;
    // 已知文件夹标识可跨盘符和语言使用。只接受清单中的相对路径。
    if (strip(id, L"{1AC14E77-02E7-4E5D-B744-2EB1AE5198B7}\\") ||
        strip(id, L"{D65231B0-B2F1-4857-A4CE-A8E7C6EA7D27}\\"))
        return systemTool(id, args);
    if (strip(id, L"{F38BF404-1D43-42F2-9305-67DE0B28FC23}\\"))
        return equal(id, L"regedit.exe");
    if (strip(id, L"{6D809377-6AF0-444B-8957-A3773F02200E}\\"))
        return oneOf(id, {L"Hyper-V\\VMCreate.exe", L"WSL\\wslsettings\\wslsettings.exe", L"WSL\\wsl.exe"});
    if (target.empty())
        return windowsPath(id, windows, args);
    // MMC 参数必须是确切的系统控制台，不能只看 mmc.exe、cmd.exe 或 PowerShell。
    if (windowsPath(target, windows, {}) && target.size() >= 8 &&
        equal(target.substr(target.size() - 8), L"\\mmc.exe") && !args.empty()) {
        if (args.size() >= 2 && args.front() == L'"' && args.back() == L'"')
            args = args.substr(1, args.size() - 2);
        return args.size() > 4 && equal(args.substr(args.size() - 4), L".msc") &&
               windowsPath(args, windows, {});
    }
    return windowsPath(target, windows, args);
}
} // namespace plusmenu::category
