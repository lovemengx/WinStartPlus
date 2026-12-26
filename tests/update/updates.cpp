#include "../../src/update/installer.h"
#include "../../src/identity.h"
#include "../../src/update/elevation.h"
#include "../../src/update/sources.h"
#include <future>
#include <thread>
#include <stdexcept>
#include <cassert>
#include <fstream>

static void testSources() {
    using namespace plusmenu::update;
    using namespace plusmenu::update::sources;
    const std::string item =
        R"({"tag_name":"v0.5.19","body":"## 本次更新\n- 升级\n## WinStartPlus.exe SHA-256\n\n    BA7816BF8F01CFEA414140DE5DAE2223B00361A396177A9CB410FF61F20015AD","assets":[{"name":"WinStartPlus.exe"}]})";
    const std::string page = R"([{"tag_name":"v0.5.18"},)" + item + "]";
    const std::wstring_view hosts[]{
        L"", L"gh-proxy.com", L"gh-proxy.org", L"v4.gh-proxy.org", L"cdn.gh-proxy.org", L"gitee.com"};
    auto releases = checkFrom(
        {0, 5, 17},
        [page](Source site, Kind kind, const std::wstring& url, size_t, std::stop_token) -> Response {
            if (kind == Kind::Size) {
                assert(site.gitee() && url == L"https://gitee.com/lovemengx/WinStartPlus/releases/download/"
                                              L"v0.5.19/WinStartPlus.exe");
                return {{}, 3};
            }
            if (site.gitee())
                return {page};
            if (!site.proxy())
                throw std::runtime_error("offline");
            assert(url ==
                   L"https://" + std::wstring(site.host) + L"/" + github.api() + L"?per_page=100&page=1");
            if (site.host == order[1].host)
                return {"<html>denied</html>"};
            if (site.host == order[2].host)
                return {"[]"};
            return {page}; // 缺少 GitHub 附件摘要，继续尝试下一来源。
        });
    assert(releases.size() == 2);
    auto r = releases.begin()->second;
    assert(r.tag == L"v0.5.19" && r.source == L"gitee.com" && r.notes == L"• 升级\r\n");
    assert(r.size == 3 && r.digest == sha256("abc") && r.installable());
    assert(
        checkFrom({0, 5, 19}, [page](Source, Kind, const std::wstring&, size_t, std::stop_token) -> Response {
            return {page};
        }).empty());
    // 直连一直等待，最快代理返回旧缓存，下一条有效线路应胜出，不等待直连超时。
    using namespace std::chrono_literals;
    auto stopped = std::make_shared<std::promise<void>>();
    auto done = stopped->get_future();
    const std::string valid =
        R"([{"tag_name":"v0.5.20","assets":[{"name":"WinStartPlus.exe","state":"uploaded","size":3,"digest":"sha256:ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"}]}])";
    auto winner = checkFrom({0, 5, 19},
                            [stopped, page, valid](Source site, Kind, const std::wstring&, size_t,
                                                   std::stop_token stop) -> Response {
                                if (site.host.empty()) {
                                    for (int n = 0; n < 500 && !stop.stop_requested(); ++n)
                                        std::this_thread::sleep_for(10ms);
                                    assert(stop.stop_requested());
                                    stopped->set_value();
                                    return {valid};
                                }
                                if (site.host == order[1].host)
                                    return {page};
                                if (site.host == order[2].host || site.host == order[3].host) {
                                    std::this_thread::sleep_for(site.host == order[3].host ? 25ms : 150ms);
                                    return {valid};
                                }
                                return {"[]"};
                            });
    assert(done.wait_for(2s) == std::future_status::ready);
    assert(winner.size() == 1 && winner.begin()->second.source == order[3].host);
    // 对话框在第一条响应返回前关闭。取消必须唤醒等待者，不能继续向 Gitee 查询附件大小。
    std::stop_source cancel;
    bool cancelled = false;
    try {
        checkFrom(
            {},
            [cancel, page](Source site, Kind kind, const std::wstring&, size_t,
                           std::stop_token stop) mutable -> Response {
                assert(kind == Kind::Metadata);
                if (!site.gitee())
                    return {"[]"};
                cancel.request_stop();
                assert(stop.stop_requested());
                return {page};
            },
            cancel.get_token());
    } catch (const std::runtime_error&) {
        cancelled = true;
    }
    assert(cancelled && cancel.stop_requested());
    assert(!github.allows(L"gh-proxy.org", true) && !gitee.allows(L"foruda.gitee.com", false));
    assert(!order[1].allows(L"gh-proxy.com.invalid", true));
    assert(gitee.allows(L"foruda.gitee.com", true));
    int attempt = 0;
    auto data = downloadFrom(r, [&](Source site, Kind kind, const std::wstring& url, size_t) -> Response {
        if (kind == Kind::Metadata) {
            assert(url.ends_with(L"/tags/v0.5.19"));
            if (site.gitee())
                return {item};
            throw std::runtime_error("offline");
        }
        assert(site.host == hosts[attempt++]);
        if (attempt == 1)
            throw std::runtime_error("offline");
        return {attempt == 2 ? "bad" : "abc"};
    });
    assert(data == "abc" && attempt == 3);
    bool failed = false;
    try {
        downloadFrom(r, [&](Source site, Kind kind, const std::wstring&, size_t) -> Response {
            if (kind == Kind::Package && site.proxy())
                return {"abc"};
            throw std::runtime_error("official sources offline");
        });
    } catch (const std::runtime_error&) {
        failed = true;
    }
    assert(failed);
    failed = false;
    try {
        checkFrom({}, [](Source, Kind, const std::wstring&, size_t, std::stop_token) -> Response {
            return {"[]"};
        });
    } catch (const std::runtime_error&) {
        failed = true;
    }
    assert(failed);
}

void testUpdates() {
    testSources();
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
    // 模拟管理员安装进程仍映射旧映像，确认提交后文件名立即消失，映像仍可读。
    auto mapped = dir / L"WinStartPlus.exe.previous-123";
    assert(fs::copy_file(executable(), mapped));
    auto old = CreateFileW(mapped.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                           OPEN_EXISTING, 0, nullptr);
    assert(old != INVALID_HANDLE_VALUE);
    auto image = CreateFileMappingW(old, nullptr, PAGE_READONLY | SEC_IMAGE, 0, 0, nullptr);
    CloseHandle(old);
    assert(image);
    auto view = MapViewOfFile(image, FILE_MAP_READ, 0, 0, 0);
    assert(view);
    assert(removeCommittedBackup(mapped) && !fs::exists(mapped));
    assert(static_cast<IMAGE_DOS_HEADER*>(view)->e_magic == IMAGE_DOS_SIGNATURE);
    UnmapViewOfFile(view);
    CloseHandle(image);
    assert(removeCommittedBackup(mapped) && fs::file_size(file) == 8);
    fs::remove(file);
    assert(fs::remove(dir));
}
