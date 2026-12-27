#include "broker.h"
#include "account.h"
#include "pipe.h"
#include "policy.h"
#include "session-helper.h"
#include "target.h"
#include "update-binding.h"
#include <bcrypt.h>
#include <sddl.h>
#include <userenv.h>
#include <winsvc.h>
#include <wtsapi32.h>
#include <algorithm>
#include <map>
#include <memory>
#include <vector>

namespace plusmenu::admin {
namespace {
using Handle = std::unique_ptr<void, decltype(&CloseHandle)>;
HANDLE serviceStop{};
PolicyStore* liveStore{};

struct TrayBinding {
    Handle process{nullptr, CloseHandle};
    DWORD pid{};
    ULONGLONG created{};
    LUID logon{};
    std::wstring sid;
    bool alive() const {
        return process && WaitForSingleObject(process.get(), 0) == WAIT_TIMEOUT;
    }
};
std::vector<TrayBinding> bindings;
// 由管道线程串行管理，每个用户同时只允许一个安装事务。
std::map<std::wstring, UpdateBinding> updates;

bool sameLuid(LUID a, LUID b) {
    return a.LowPart == b.LowPart && a.HighPart == b.HighPart;
}
bool sameText(const std::wstring& a, const std::wstring& b) {
    return CompareStringOrdinal(a.c_str(), int(a.size()), b.c_str(), int(b.size()), TRUE) == CSTR_EQUAL;
}
bool processSecurity(SECURITY_ATTRIBUTES& sa, PSECURITY_DESCRIPTOR& sd) {
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGW;;;IU)",
                                                              SDDL_REVISION_1, &sd, nullptr))
        return false;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = sd;
    sa.bInheritHandle = FALSE;
    return true;
}
bool pipeServerIsService(HANDLE pipe) {
    DWORD pid{};
    if (!GetNamedPipeServerProcessId(pipe, &pid) || !pid)
        return false;
    Account account;
    if (accountFromProcess(pid, account))
        return account.system;
    // 普通完整性进程不能打开 SYSTEM 令牌，改用服务管理器登记的进程号核对。
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager)
        return false;
    SC_HANDLE service = OpenServiceW(manager, serviceName, SERVICE_QUERY_STATUS);
    bool match = false;
    if (service) {
        SERVICE_STATUS_PROCESS status{};
        DWORD needed{};
        if (QueryServiceStatusEx(service, SC_STATUS_PROCESS_INFO, reinterpret_cast<LPBYTE>(&status),
                                 sizeof(status), &needed))
            match = status.dwProcessId == pid;
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
    return match;
}
bool readMessageWithin(HANDLE pipe, std::vector<uint8_t>& bytes, DWORD timeoutMs, HANDLE stop) {
    const ULONGLONG deadline = GetTickCount64() + timeoutMs;
    auto readPart = [&](uint8_t* out, size_t needed) {
        while (needed) {
            if (stop && WaitForSingleObject(stop, 0) == WAIT_OBJECT_0)
                return false;
            DWORD available{};
            if (!PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr))
                return false;
            if (!available) {
                if (GetTickCount64() >= deadline)
                    return false;
                Sleep(10);
                continue;
            }
            DWORD count = DWORD(std::min<size_t>(available, needed)), read{};
            if (!ReadFile(pipe, out, count, &read, nullptr) || !read)
                return false;
            out += read;
            needed -= read;
        }
        return true;
    };
    uint32_t size{};
    if (!readPart(reinterpret_cast<uint8_t*>(&size), sizeof(size)) || !size || size > maxMessage)
        return false;
    bytes.resize(size);
    return readPart(bytes.data(), size);
}
uint64_t newId() {
    uint64_t value{};
    if (BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&value), sizeof(value),
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) < 0)
        value = GetTickCount64() ^ (uint64_t(GetCurrentProcessId()) << 32);
    return value ? value : 1;
}

struct Verified {
    Account account;
    const UserPolicy* policy{};
    Status reason{Status::Disabled};
};
Verified verifyTray(const PolicyStore& store, DWORD pid, bool requireMedium) {
    Verified verified;
    if (!accountFromProcess(pid, verified.account) || !verified.account.created ||
        !verified.account.session || verified.account.session != verified.account.processSession ||
        verified.account.system) {
        verified.reason = Status::AccessDenied;
        return verified;
    }
    if (requireMedium && verified.account.elevated) {
        verified.reason = Status::AccessDenied;
        return verified;
    }
    verified.policy = store.find(verified.account.sid);
    if (!verified.policy) {
        verified.reason = Status::Disabled;
        return verified;
    }
    FileFingerprint print;
    if (!inspectFile(verified.account.image, print) || !sameText(print.path, verified.policy->trayPath) ||
        !sameText(print.hash, verified.policy->trayHash)) {
        verified.reason = Status::AccessDenied;
        return verified;
    }
    verified.reason = Status::Active;
    return verified;
}
bool matchesBinding(const TrayBinding& binding, DWORD pid, const Account& account) {
    return binding.pid == pid && binding.created == account.created &&
           sameLuid(binding.logon, account.logonId) && binding.sid == account.sid;
}
bool bindTray(DWORD pid, const Account& account) {
    auto found = std::find_if(bindings.begin(), bindings.end(), [&](const TrayBinding& binding) {
        return sameLuid(binding.logon, account.logonId) && binding.sid == account.sid;
    });
    if (found != bindings.end() && found->alive())
        return matchesBinding(*found, pid, account);
    HANDLE raw = OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!raw)
        return false;
    FILETIME created{}, exited{}, kernel{}, user{};
    if (!GetProcessTimes(raw, &created, &exited, &kernel, &user) ||
        ((ULONGLONG(created.dwHighDateTime) << 32) | created.dwLowDateTime) != account.created) {
        CloseHandle(raw);
        return false;
    }
    TrayBinding next;
    next.process.reset(raw);
    next.pid = pid;
    next.created = account.created;
    next.logon = account.logonId;
    next.sid = account.sid;
    if (found != bindings.end())
        *found = std::move(next);
    else
        bindings.push_back(std::move(next));
    return true;
}
void unbindTray(const Account& account) {
    std::erase_if(bindings, [&](const TrayBinding& binding) {
        return sameLuid(binding.logon, account.logonId) && binding.sid == account.sid;
    });
}
bool makeEnvironment(HANDLE token, void*& env) {
    env = nullptr;
    if (!CreateEnvironmentBlock(&env, token, FALSE) || !env) {
        env = nullptr;
        return false;
    }
    return true;
}
void destroyEnvironment(void* env) {
    if (env)
        DestroyEnvironmentBlock(env);
}
bool elevatedTokenFor(DWORD session, const std::wstring& sid, HANDLE& primary) {
    primary = nullptr;
    enablePrivilege(SE_TCB_NAME);
    enablePrivilege(SE_ASSIGNPRIMARYTOKEN_NAME);
    enablePrivilege(SE_INCREASE_QUOTA_NAME);
    HANDLE user{};
    if (!WTSQueryUserToken(session, &user))
        return false;
    Handle userHold(user, CloseHandle);
    Account base;
    if (!accountFromToken(user, base) || base.sid != sid || base.session != session)
        return false;
    HANDLE elevated{};
    Handle elevatedHold(nullptr, CloseHandle);
    TOKEN_LINKED_TOKEN linked{};
    DWORD size{};
    if (GetTokenInformation(user, TokenLinkedToken, &linked, sizeof(linked), &size) && linked.LinkedToken) {
        elevated = linked.LinkedToken;
        elevatedHold.reset(elevated);
    } else {
        elevated = user;
    }
    HANDLE duplicate{};
    if (!DuplicateTokenEx(elevated, TOKEN_ALL_ACCESS, nullptr, SecurityImpersonation, TokenPrimary,
                          &duplicate))
        return false;
    primary = duplicate;
    Account check;
    if (!accountFromToken(primary, check) || check.sid != sid || !check.elevated ||
        check.session != session) {
        CloseHandle(primary);
        primary = nullptr;
        return false;
    }
    return true;
}
bool createAsUser(HANDLE token, const std::wstring& exe, std::wstring command, DWORD flags,
                  STARTUPINFOEXW* si, PROCESS_INFORMATION& pi, std::wstring* error = nullptr) {
    void* env{};
    if (!makeEnvironment(token, env))
        return false;
    struct Environment {
        void* p;
        ~Environment() {
            destroyEnvironment(p);
        }
    } hold{env};
    auto cwd = std::filesystem::path(exe).parent_path().wstring();
    std::vector<wchar_t> cmd(command.begin(), command.end());
    cmd.push_back(0);
    bool inherit = (flags & EXTENDED_STARTUPINFO_PRESENT) != 0;
    bool ok = CreateProcessAsUserW(token, exe.c_str(), cmd.data(), nullptr, nullptr, inherit,
                                   flags | CREATE_UNICODE_ENVIRONMENT, env, cwd.c_str(),
                                   si ? &si->StartupInfo : nullptr, &pi) != FALSE;
    if (!ok && error)
        *error = std::to_wstring(GetLastError());
    return ok;
}

Response runSessionJob(const UserPolicy& policy, DWORD callerSession, const Request& job) {
    Response failure;
    failure.id = job.id;
    failure.status = Status::ExecutionFailed;
    HANDLE token{};
    if (!elevatedTokenFor(callerSession, policy.sid, token)) {
        failure.detail = GetLastError();
        return failure;
    }
    Handle tokenHold(token, CloseHandle);
    HANDLE toChildRead{}, toChildWrite{}, fromChildRead{}, fromChildWrite{};
    if (!CreatePipe(&toChildRead, &toChildWrite, nullptr, 0) ||
        !CreatePipe(&fromChildRead, &fromChildWrite, nullptr, 0)) {
        if (toChildRead)
            CloseHandle(toChildRead);
        if (toChildWrite)
            CloseHandle(toChildWrite);
        if (fromChildRead)
            CloseHandle(fromChildRead);
        if (fromChildWrite)
            CloseHandle(fromChildWrite);
        return failure;
    }
    Handle parentWrite(toChildWrite, CloseHandle), parentRead(fromChildRead, CloseHandle);
    Handle childRead(toChildRead, CloseHandle), childWrite(fromChildWrite, CloseHandle);
    if (!SetHandleInformation(childRead.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT) ||
        !SetHandleInformation(childWrite.get(), HANDLE_FLAG_INHERIT, HANDLE_FLAG_INHERIT))
        return failure;
    SIZE_T attrSize{};
    InitializeProcThreadAttributeList(nullptr, 1, 0, &attrSize);
    std::vector<BYTE> attrBuffer(attrSize);
    auto attrs = reinterpret_cast<LPPROC_THREAD_ATTRIBUTE_LIST>(attrBuffer.data());
    if (!InitializeProcThreadAttributeList(attrs, 1, 0, &attrSize))
        return failure;
    struct FreeAttr {
        LPPROC_THREAD_ATTRIBUTE_LIST a;
        ~FreeAttr() {
            if (a)
                DeleteProcThreadAttributeList(a);
        }
    } freeAttr{attrs};
    HANDLE inherits[2] = {childRead.get(), childWrite.get()};
    if (!UpdateProcThreadAttribute(attrs, 0, PROC_THREAD_ATTRIBUTE_HANDLE_LIST, inherits, sizeof(inherits),
                                   nullptr, nullptr))
        return failure;
    STARTUPINFOEXW si{};
    si.StartupInfo.cb = sizeof(si);
    si.StartupInfo.lpDesktop = const_cast<wchar_t*>(L"winsta0\\default");
    si.lpAttributeList = attrs;
    auto helper = serviceExecutable();
    if (helper.empty())
        return failure;
    std::wstring command = L"\"" + helper + L"\" --admin-session " +
                           std::to_wstring(reinterpret_cast<UINT_PTR>(childRead.get())) + L" " +
                           std::to_wstring(reinterpret_cast<UINT_PTR>(childWrite.get()));
    PROCESS_INFORMATION pi{};
    if (!createAsUser(token, helper, command,
                      CREATE_NO_WINDOW | EXTENDED_STARTUPINFO_PRESENT | CREATE_SUSPENDED, &si, pi)) {
        failure.detail = GetLastError();
        return failure;
    }
    Handle process(pi.hProcess, CloseHandle), thread(pi.hThread, CloseHandle);
    childRead.reset();
    childWrite.reset();
    ResumeThread(thread.get());
    bool sent = writeMessage(parentWrite.get(), encodeRequest(job));
    parentWrite.reset();
    if (!sent) {
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 1000);
        failure.status = Status::OutcomeUnknown;
        return failure;
    }
    if (WaitForSingleObject(process.get(), 7000) != WAIT_OBJECT_0) {
        TerminateProcess(process.get(), 1);
        WaitForSingleObject(process.get(), 1000);
        failure.status = Status::OutcomeUnknown;
        failure.detail = ERROR_TIMEOUT;
        return failure;
    }
    std::vector<uint8_t> bytes;
    if (!readMessage(parentRead.get(), bytes)) {
        failure.status = Status::OutcomeUnknown;
        failure.detail = GetLastError();
        return failure;
    }
    Response result;
    try {
        result = decodeResponse(bytes.data(), bytes.size());
    } catch (...) {
        failure.status = Status::OutcomeUnknown;
        return failure;
    }
    if (result.id != job.id) {
        failure.status = Status::OutcomeUnknown;
        return failure;
    }
    return result;
}

bool validGuidText(const std::wstring& value) {
    GUID guid{};
    wchar_t canonical[40]{};
    return value.size() == 38 && value.front() == L'{' && SUCCEEDED(CLSIDFromString(value.c_str(), &guid)) &&
           StringFromGUID2(guid, canonical, 40) == 39 && value == canonical;
}

Response startUpdate(const UserPolicy& policy, DWORD session, const Request& job, DWORD callerPid) {
    Response response;
    response.id = job.id;
    response.status = Status::InvalidRequest;
    if (job.peerPid != callerPid || !validVersionTag(job.tag) || !validReleaseDigest(job.digest) ||
        !job.size || job.size > 64ull * 1024 * 1024 || !validGuidText(job.key))
        return response;
    FileFingerprint trayPrint;
    HANDLE locked = INVALID_HANDLE_VALUE;
    if (!inspectFile(policy.trayPath, trayPrint, &locked) || !sameText(trayPrint.path, policy.trayPath) ||
        !sameText(trayPrint.hash, policy.trayHash)) {
        if (locked != INVALID_HANDLE_VALUE)
            CloseHandle(locked);
        response.status = Status::AccessDenied;
        return response;
    }
    Handle lockHold(locked, CloseHandle);
    HANDLE token{};
    if (!elevatedTokenFor(session, policy.sid, token)) {
        response.status = Status::ExecutionFailed;
        response.detail = GetLastError();
        return response;
    }
    Handle tokenHold(token, CloseHandle);
    std::wstring args = L"--install-update " + std::to_wstring(callerPid) + L" " + job.key + L" " + job.tag +
                        L" " + std::to_wstring(job.size) + L" " + job.digest + L" rebind";
    std::wstring command = L"\"" + trayPrint.path + L"\" " + args;
    PROCESS_INFORMATION process{};
    STARTUPINFOEXW startup{};
    startup.StartupInfo.cb = sizeof(STARTUPINFOW);
    startup.StartupInfo.lpDesktop = const_cast<wchar_t*>(L"winsta0\\default");
    if (!createAsUser(token, trayPrint.path, command, CREATE_NO_WINDOW, &startup, process)) {
        response.status = Status::ExecutionFailed;
        response.detail = GetLastError();
        return response;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    response.status = Status::Ok;
    response.pid = process.dwProcessId;
    return response;
}

struct CacheEntry {
    std::wstring sid;
    Response response;
    ULONGLONG at{};
};
std::map<uint64_t, CacheEntry> completed;
void pruneCache() {
    auto now = GetTickCount64();
    std::erase_if(completed, [&](const auto& entry) { return now - entry.second.at > 10 * 60 * 1000; });
}

struct ClientResult {
    Response response;
    bool retire{};
};
ClientResult handleRequest(const Request& request, DWORD callerPid, PolicyStore& store) {
    ClientResult out;
    out.response.id = request.id;
    out.response.status = Status::InvalidRequest;
    Account caller;
    if (!accountFromProcess(callerPid, caller) || !caller.created || !caller.session ||
        caller.session != caller.processSession || caller.system) {
        out.response.status = Status::AccessDenied;
        return out;
    }
    std::erase_if(updates, [](const auto& item) { return !item.second.alive(); });
    if (request.kind == Kind::PrepareRebind) {
        out.response.status = Status::AccessDenied;
        auto* policy = store.find(caller.sid);
        if (!caller.elevated || !policy || !validReleaseDigest(request.digest) || updates.contains(caller.sid))
            return out;
        auto tray = verifyTray(store, request.peerPid, true);
        if (tray.policy != policy || tray.account.session != caller.session ||
            !std::any_of(bindings.begin(), bindings.end(), [&](const TrayBinding& binding) {
                return binding.alive() && matchesBinding(binding, request.peerPid, tray.account);
            }))
            return out;
        UpdateBinding update;
        update.process.reset(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, callerPid));
        FILETIME created{}, exited{}, kernel{}, user{};
        FileFingerprint image;
        if (!update.alive() || !GetProcessTimes(update.process.get(), &created, &exited, &kernel, &user) ||
            ((ULONGLONG(created.dwHighDateTime) << 32) | created.dwLowDateTime) != caller.created ||
            !inspectFile(caller.image, image) || !sameText(image.path, policy->trayPath) ||
            !sameText(image.hash, policy->trayHash))
            return out;
        update.pid = callerPid;
        update.installer = caller;
        update.original = *policy;
        update.nextHash = request.digest.substr(7);
        updates.emplace(caller.sid, std::move(update));
        out.response.status = Status::Ok;
        return out;
    }
    if (request.kind == Kind::Rebind) {
        out.response.status = Status::AccessDenied;
        auto* policy = store.find(caller.sid);
        auto pending = updates.find(caller.sid);
        if (!policy || pending == updates.end() ||
            !pending->second.permits(callerPid, caller, *policy, request.digest))
            return out;
        // 在策略写入完成前锁住登记路径上的实际文件。
        FileFingerprint trayPrint;
        HANDLE raw{};
        if (!inspectFile(policy->trayPath, trayPrint, &raw))
            return out;
        Handle locked(raw, CloseHandle);
        if (!sameText(trayPrint.path, policy->trayPath) || trayPrint.hash != request.digest)
            return out;
        UserPolicy updated = *policy;
        updated.trayHash = trayPrint.hash;
        if (!store.enroll(updated)) {
            out.response.status = Status::ExecutionFailed;
            return out;
        }
        if (pending->second.applied)
            updates.erase(pending);
        else
            pending->second.applied = true;
        out.response.status = Status::Ok;
        return out;
    }
    if (request.kind == Kind::Enroll) {
        if (!caller.elevated || isSystemSid(caller.sid) || caller.image.empty()) {
            out.response.status = Status::AccessDenied;
            return out;
        }
        auto self = serviceExecutable();
        FileFingerprint callerPrint, servicePrint;
        if (!inspectFile(caller.image, callerPrint) || !inspectFile(self, servicePrint) ||
            !sameText(callerPrint.hash, servicePrint.hash) || caller.session != caller.processSession) {
            out.response.status = Status::AccessDenied;
            return out;
        }
        const auto& enrollment = request.enrollment;
        if (enrollment.sid != caller.sid || enrollment.sid.empty() || enrollment.trayPath.empty() ||
            !validFileHash(enrollment.trayHash)) {
            out.response.status = Status::InvalidRequest;
            return out;
        }
        FileFingerprint tray;
        if (!inspectFile(enrollment.trayPath, tray) || !sameText(tray.hash, enrollment.trayHash)) {
            out.response.status = Status::InvalidRequest;
            return out;
        }
        UserPolicy policy;
        policy.sid = enrollment.sid;
        policy.trayPath = tray.path;
        policy.trayHash = tray.hash;
        out.response.status = store.enroll(policy) ? Status::Ok : Status::ExecutionFailed;
        if (out.response.status == Status::Ok)
            updates.erase(caller.sid);
        return out;
    }
    auto verified = verifyTray(store, callerPid, true);
    if (!verified.policy) {
        out.response.status =
            verified.reason == Status::AccessDenied ? Status::AccessDenied : Status::Disabled;
        return out;
    }
    if (!bindTray(callerPid, verified.account)) {
        out.response.status = Status::AccessDenied;
        return out;
    }
    const auto& policy = *verified.policy;
    if (request.kind == Kind::Query) {
        out.response.status = Status::Active;
        return out;
    }
    if (request.kind == Kind::Disable) {
        if (!store.remove(caller.sid)) {
            out.response.status = Status::ExecutionFailed;
            return out;
        }
        unbindTray(verified.account);
        updates.erase(caller.sid);
        out.response.status = Status::Ok;
        out.retire = store.empty();
        return out;
    }
    if (request.id) {
        if (auto it = completed.find(request.id); it != completed.end()) {
            if (it->second.sid == caller.sid) {
                out.response = it->second.response;
                return out;
            }
            out.response.status = Status::InvalidRequest;
            return out;
        }
    }
    pruneCache();
    Response result;
    if (request.kind == Kind::LaunchTile || request.kind == Kind::MoveWindow) {
        if (request.kind == Kind::LaunchTile && !validKey(request.key))
            result.status = Status::InvalidRequest;
        else if (request.kind == Kind::MoveWindow && (!request.hwnd || !request.monitor || !request.peerPid))
            result.status = Status::InvalidRequest;
        else if (!request.id)
            result.status = Status::InvalidRequest;
        else
            result = runSessionJob(policy, caller.session, request);
    } else if (request.kind == Kind::InstallUpdate) {
        result = startUpdate(policy, caller.session, request, callerPid);
    } else {
        result.status = Status::InvalidRequest;
    }
    completed[request.id] = {caller.sid, result, GetTickCount64()};
    out.response = result;
    return out;
}

bool retireService() {
    SC_HANDLE manager = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_CONNECT);
    if (!manager)
        return false;
    SC_HANDLE service = OpenServiceW(manager, serviceName, DELETE | SERVICE_STOP);
    bool ok = false;
    if (service) {
        ok = DeleteService(service) != FALSE;
        CloseServiceHandle(service);
    }
    CloseServiceHandle(manager);
    auto protectedRoot = std::filesystem::path(protectedDirectory());
    auto retired = protectedRoot.parent_path().parent_path() /
                   (L"WinStartPlusAdmin." + std::to_wstring(GetCurrentProcessId()) + L"." +
                    std::to_wstring(GetTickCount64()) + L".retired.exe");
    try {
        auto file = policyFile();
        if (!file.empty()) {
            std::error_code error;
            std::filesystem::remove(file, error);
        }
        auto dir = protectedRoot;
        std::error_code error;
        std::filesystem::remove(dir, error);
        std::filesystem::remove(dir.parent_path(), error);
    } catch (...) {
    }
    // 运行中的映像不能原地删除。移到受保护目录之外并安排重启删除，这样两个受保护目录可以立即移除，
    // 重新启用时也不会误删新副本。
    auto active = serviceExecutable();
    if (MoveFileExW(active.c_str(), retired.c_str(), 0)) {
        DeleteFileW(policyFile().c_str());
        std::error_code error;
        std::filesystem::remove(protectedRoot, error);
        std::filesystem::remove(protectedRoot.parent_path(), error);
        MoveFileExW(retired.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
    }
    if (serviceStop)
        SetEvent(serviceStop);
    return ok;
}

DWORD WINAPI pipeWorker(void*) {
    PSECURITY_DESCRIPTOR descriptor{};
    SECURITY_ATTRIBUTES attributes{};
    if (!processSecurity(attributes, descriptor))
        return 1;
    while (WaitForSingleObject(serviceStop, 0) != WAIT_OBJECT_0) {
        Handle pipe(
            CreateNamedPipeW(pipeName, PIPE_ACCESS_DUPLEX | FILE_FLAG_FIRST_PIPE_INSTANCE,
                             PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1,
                             maxMessage + 4, maxMessage + 4, 0, &attributes),
            CloseHandle);
        if (!pipe) {
            Sleep(50);
            continue;
        }
        BOOL connected = ConnectNamedPipe(pipe.get(), nullptr) || GetLastError() == ERROR_PIPE_CONNECTED;
        if (WaitForSingleObject(serviceStop, 0) == WAIT_OBJECT_0)
            break;
        if (!connected) {
            if (GetLastError() == ERROR_NO_DATA)
                continue;
            Sleep(20);
            continue;
        }
        DWORD clientPid{};
        if (!GetNamedPipeClientProcessId(pipe.get(), &clientPid))
            continue;
        std::vector<uint8_t> input;
        Response response;
        bool retire = false;
        if (!readMessageWithin(pipe.get(), input, 3000, serviceStop))
            continue;
        try {
            auto request = decodeRequest(input.data(), input.size());
            auto result = handleRequest(request, clientPid, *liveStore);
            response = result.response;
            retire = result.retire;
        } catch (...) {
            response.status = Status::InvalidRequest;
        }
        writeMessage(pipe.get(), encodeResponse(response));
        FlushFileBuffers(pipe.get());
        DisconnectNamedPipe(pipe.get());
        if (retire) {
            bindings.clear();
            retireService();
            break;
        }
    }
    LocalFree(descriptor);
    return 0;
}

SERVICE_STATUS_HANDLE statusHandle{};
SERVICE_STATUS serviceState{sizeof(serviceState)};
void reportState(DWORD state, DWORD exitCode = 0, DWORD wait = 0) {
    serviceState.dwCurrentState = state;
    serviceState.dwWin32ExitCode = exitCode;
    serviceState.dwWaitHint = wait;
    serviceState.dwControlsAccepted =
        state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN | SERVICE_ACCEPT_PRESHUTDOWN
                                 : 0;
    serviceState.dwCheckPoint = state == SERVICE_START_PENDING ? ++serviceState.dwCheckPoint : 0;
    if (statusHandle)
        SetServiceStatus(statusHandle, &serviceState);
}
DWORD WINAPI controlHandler(DWORD control, DWORD, DWORD, LPARAM) {
    if (serviceStop && (control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN ||
                        control == SERVICE_CONTROL_PRESHUTDOWN)) {
        reportState(SERVICE_STOP_PENDING, 0, 3000);
        SetEvent(serviceStop);
    }
    return NO_ERROR;
}
int runService() {
    serviceStop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!serviceStop) {
        reportState(SERVICE_STOPPED, 1);
        return 1;
    }
    PolicyStore store;
    liveStore = &store;
    if (!store.load()) {
        liveStore = nullptr;
        retireService();
        CloseHandle(serviceStop);
        serviceStop = nullptr;
        reportState(SERVICE_STOPPED, 2);
        return 2;
    }
    DWORD threadId{};
    HANDLE worker = CreateThread(nullptr, 0, pipeWorker, nullptr, 0, &threadId);
    if (!worker) {
        reportState(SERVICE_STOPPED, 3);
        return 3;
    }
    reportState(SERVICE_RUNNING);
    WaitForSingleObject(serviceStop, INFINITE);
    reportState(SERVICE_STOP_PENDING, 0, 3000);
    Sleep(60);
    for (int i = 0; i < 4; ++i) {
        Handle wake(CreateFileW(pipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                                SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr),
                    CloseHandle);
        if (wake)
            break;
        Sleep(30);
    }
    WaitForSingleObject(worker, 2000);
    CloseHandle(worker);
    CloseHandle(serviceStop);
    serviceStop = nullptr;
    liveStore = nullptr;
    bindings.clear();
    updates.clear();
    reportState(SERVICE_STOPPED);
    return 0;
}
void WINAPI serviceEntry(DWORD, LPWSTR*) {
    statusHandle = RegisterServiceCtrlHandlerExW(
        serviceName, reinterpret_cast<LPHANDLER_FUNCTION_EX>(controlHandler), nullptr);
    if (!statusHandle)
        return;
    serviceState.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    reportState(SERVICE_START_PENDING, 0, 3000);
    runService();
}
} // namespace

Response sendRequest(const Request& request, DWORD timeoutMs) {
    Response failure;
    failure.id = request.id;
    failure.status = Status::Unavailable;
    if (!WaitNamedPipeW(pipeName, timeoutMs))
        return failure;
    Handle pipe(CreateFileW(pipeName, GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_EXISTING,
                            SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION, nullptr),
                CloseHandle);
    if (!pipe)
        return failure;
    if (!pipeServerIsService(pipe.get()))
        return failure;
    if (!writeMessage(pipe.get(), encodeRequest(request)))
        return failure;
    std::vector<uint8_t> bytes;
    if (!readMessage(pipe.get(), bytes))
        return failure;
    try {
        return decodeResponse(bytes.data(), bytes.size());
    } catch (...) {
        return failure;
    }
}
ModeInfo queryMode() {
    Request request;
    request.kind = Kind::Query;
    request.id = newId();
    // 单实例管道在后一个请求前最多可能等待一次会话助手（上限约 7 秒），
    // 不能用过短的查询超时把仍在工作的增强模式误判为关闭。
    auto response = sendRequest(request, 9000);
    return {response.status, response.detail};
}
bool prepareRebind(DWORD trayPid, const std::wstring& digest) {
    Request request;
    request.kind = Kind::PrepareRebind;
    request.id = newId();
    request.peerPid = trayPid;
    request.digest = digest;
    return sendRequest(request, 3000).status == Status::Ok;
}
bool rebindApproved(const std::wstring& hash) {
    Request request;
    request.kind = Kind::Rebind;
    request.id = newId();
    request.digest = hash;
    return sendRequest(request, 3000).status == Status::Ok;
}
bool disableApproved() {
    Request request;
    request.kind = Kind::Disable;
    request.id = newId();
    return sendRequest(request, 9000).status == Status::Ok;
}
Status launchApproved(const std::wstring& key, DWORD& childPid) {
    Request request;
    request.kind = Kind::LaunchTile;
    request.id = newId();
    request.key = key;
    auto response = sendRequest(request, 10000);
    childPid = response.pid;
    return response.status;
}
Status moveApproved(HWND hwnd, DWORD pid, HMONITOR monitor) {
    Request request;
    request.kind = Kind::MoveWindow;
    request.id = newId();
    request.hwnd = reinterpret_cast<UINT_PTR>(hwnd);
    request.monitor = reinterpret_cast<UINT_PTR>(monitor);
    request.peerPid = pid;
    return sendRequest(request, 10000).status;
}
Status installUpdateApproved(const std::wstring& channel, const std::wstring& tag, const std::wstring& digest,
                             uint64_t size, DWORD& childPid) {
    Request request;
    request.kind = Kind::InstallUpdate;
    request.id = newId();
    request.key = channel;
    request.tag = tag;
    request.digest = digest;
    request.size = size;
    request.peerPid = GetCurrentProcessId();
    auto response = sendRequest(request, 10000);
    childPid = response.pid;
    return response.status;
}
int serviceMain() {
    SERVICE_TABLE_ENTRYW table[] = {{const_cast<wchar_t*>(serviceName), serviceEntry}, {nullptr, nullptr}};
    return StartServiceCtrlDispatcherW(table) ? 0 : 1;
}
} // namespace plusmenu::admin
