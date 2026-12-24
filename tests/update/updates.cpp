#include "../../src/update/installer.h"
#include "../../src/identity.h"
#include "../../src/update/elevation.h"
#include <cassert>
#include <fstream>

void testUpdates() {
    using namespace plusmenu::update;
    assert(parseVersion(L"v0.5.10") > parseVersion(L"0.5.9"));
    for (auto bad : {L"", L"v1.2", L"1.2.x", L"1.2.3.4", L"1.65536.1", L"v0.5.11/other"})
        assert(!parseVersion(bad));
    auto packed = footerUpdate::pack(0, 5, 12, footerUpdate::downloading + 58);
    assert(footerUpdate::target(packed) == L"v0.5.12" && (packed & 255) == 60);
    auto json = R"([
        {"tag_name":"v0.5.9","body":"## 本次更新\n\n- 变更九\n## 使用与升级\n其他"},
        {"tag_name":"v0.5.10","prerelease":true,"name":"版本十","body":"## 本次更新\r\n- 变更十\r\n## WinStartPlus.exe SHA-256\r\n其他",
         "assets":[{"name":"WinStartPlus.exe","state":"uploaded","size":3,"digest":"sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]},
        {"tag_name":"v0.5.10"},
        {"tag_name":"v0.5.11","draft":true},
        {"tag_name":"v0.5.8","body":"### 修复首次建组\n内容\n### 下载和升级\n其他"},
        {"tag_name":"nightly"}
    ])";
    Releases result;
    assert(parsePage(json, {0, 5, 8}, result) == 6 && result.size() == 2);
    auto r = result.begin()->second;
    assert(r.tag == L"v0.5.10" && r.notes == L"• 变更十\r\n");
    assert(result.rbegin()->second.notes == L"• 变更九\r\n");
    assert(installWorker(L"") != 0);
    assert(installWorker(L"123 invalid ../test 1 bad") != 0);
    assert(startInstall(nullptr, r) == Install::Direct);
    assert(r.installable() && sha256("abc") == r.digest);
    for (unsigned patch : {7, 9, 10, 11}) {
        result.clear();
        parsePage(json, {0, 5, patch}, result);
        assert(result.size() == (patch < 10 ? 10 - patch : 0));
        if (patch == 7) {
            assert(result.rbegin()->second.notes == L"内容\r\n");
            assert(!result.rbegin()->second.installable());
        }
    }
    auto dir = fs::path(L"build") / (L"update-test-" + std::to_wstring(GetCurrentProcessId()));
    assert(fs::create_directory(dir));
    auto file = dir / L"WinStartPlus.exe", backup = dir / L"prior";
    std::ofstream(file) << "old";
    assert(!replace(file, backup, r, "bad"));
    assert(!replace(file, backup, r, "abc"));
    assert(!fs::exists(backup) && fs::file_size(file) == 3);
    std::ofstream(backup) << "restored";
    assert(restore(file, backup));
    assert(!fs::exists(backup) && fs::file_size(file) == 8);
    fs::remove(file);
    assert(fs::remove(dir));
}
