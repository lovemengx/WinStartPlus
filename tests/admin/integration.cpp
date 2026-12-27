#include "../../src/admin/broker.h"
#include "../../src/admin/account.h"
#include "../../src/admin/target.h"
#include "../../src/admin/session-helper.h"
#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

namespace admin = plusmenu::admin;
static const std::wstring root = L"C:\\WSP-Test\\";
static std::wstring statusName(admin::Status s) {
    static const wchar_t* names[] = {
        L"Ok",        L"Active",         L"Disabled",     L"NotAuthorized", L"OutcomeUnknown",
        L"Cancelled", L"InvalidRequest", L"AccessDenied", L"Unavailable",   L"ExecutionFailed"};
    return names[static_cast<unsigned>(s)];
}
static void writeText(const std::wstring& name, const std::wstring& value) {
    auto path = root + name + L".tmp";
    {
        std::string bytes;
        if (!value.empty()) {
            int n = WideCharToMultiByte(CP_UTF8, 0, value.data(), int(value.size()), nullptr, 0, nullptr,
                                        nullptr);
            bytes.resize(n);
            WideCharToMultiByte(CP_UTF8, 0, value.data(), int(value.size()), bytes.data(), n, nullptr,
                                nullptr);
        }
        std::ofstream f(path, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), std::streamsize(bytes.size()));
    }
    MoveFileExW(path.c_str(), (root + name).c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
}
static bool readText(const std::wstring& path, std::wstring& out) {
    std::ifstream f(path);
    if (!f)
        return false;
    std::stringstream b;
    b << f.rdbuf();
    std::string s = b.str();
    out.assign(s.begin(), s.end());
    while (!out.empty() && (out.back() == '\n' || out.back() == '\r'))
        out.pop_back();
    return true;
}
static int tray() {
    auto key = L"tile-W~C:\\WSP-Test\\admin-target.exe";
    writeText(L"pid.txt", std::to_wstring(GetCurrentProcessId()));
    writeText(L"ready.txt", L"1");
    for (int i = 0; i < 2400; ++i) {
        std::wstring cmd;
        if (readText(root + L"command.txt", cmd)) {
            DeleteFileW((root + L"command.txt").c_str());
            if (cmd == L"quit")
                return 0;
            if (cmd == L"query") {
                writeText(L"result.txt", L"query:" + statusName(admin::queryMode().status));
            } else if (cmd == L"launch") {
                DWORD pid{};
                auto s = admin::launchApproved(key, pid);
                writeText(L"result.txt", L"launch:" + statusName(s) + L":" + std::to_wstring(pid));
            } else if (cmd == L"unknown") {
                DWORD pid{};
                auto s = admin::launchApproved(L"tile-W~C:\\WSP-Test\\missing.exe", pid);
                writeText(L"result.txt", L"unknown:" + statusName(s) + L":" + std::to_wstring(pid));
            } else if (cmd == L"disable") {
                writeText(L"result.txt", admin::disableApproved() ? L"disable:Ok" : L"disable:Failed");
            }
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    return 3;
}
int wmain(int argc, wchar_t** argv) {
    if (argc < 2)
        return 1;
    std::wstring mode = argv[1];
    if (mode == L"--admin-service")
        return admin::serviceMain();
    if (mode == L"--admin-session" && argc >= 4) {
        std::wstring args = argv[2];
        args += L" ";
        args += argv[3];
        return admin::sessionHelperMain(args.c_str());
    }
    if (mode == L"tray")
        return tray();
    if (mode == L"enroll") {
        std::wstring pid;
        for (int i = 0; i < 100 && !readText(root + L"ready.txt", pid); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!readText(root + L"pid.txt", pid))
            return 2;
        return admin::enableHelperMain(pid.c_str());
    }
    if (mode == L"probe") {
        writeText(argc > 2 ? argv[2] : L"probe.txt", L"probe:" + statusName(admin::queryMode().status));
        return 0;
    }
    return 1;
}
