#include "session.h"
#include "../platform/cleanup.h"
#include "../platform/host-status.h"
#include <atomic>

namespace plusmenu::ui {
// 仅在发现系统固定列表后，切回它所属的 UI 线程启动增强。
struct Observer : implements<Observer, IVisualTreeServiceCallback> {
    com_ptr<IXamlDiagnostics> diag;
    HWND controller = FindWindowW(controllerClass, nullptr);
    std::atomic_bool started = false;
    winrt::handle ready;
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation, VisualElement v,
                                                 VisualMutationType type) noexcept override {
        if (type != VisualMutationType::Add || !v.Name || wcscmp(v.Name, L"PinnedList") ||
            started.exchange(true))
            return S_OK;
        try {
            Inspectable obj;
            check_hresult(
                diag->GetIInspectableFromHandle(v.Handle, reinterpret_cast<::IInspectable**>(put_abi(obj))));
            if (auto list = obj.try_as<GridView>()) {
                list.Dispatcher().RunAsync(CoreDispatcherPriority::Normal,
                                           [list, owner = controller]() noexcept {
                                               if (!GetPropW(owner, stateProp))
                                                   return;
                                               try {
                                                   auto s = std::make_shared<Session>();
                                                   s->begin(list);
                                               } catch (...) {
                                                   hostStatus::send(owner, to_hresult());
                                               }
                                           });
                SetEvent(ready.get());
                return S_OK;
            }
        } catch (...) {
            hostStatus::send(controller, to_hresult());
            SetEvent(ready.get());
            return S_OK;
        }
        started = false;
        return S_OK;
    }
};
struct Tap : implements<Tap, IObjectWithSite> {
    HRESULT STDMETHODCALLTYPE GetSite(REFIID, void**) noexcept override {
        return E_NOINTERFACE;
    }
    HRESULT STDMETHODCALLTYPE SetSite(IUnknown* site) noexcept override try {
        if (!site)
            return S_OK;
        com_ptr<IUnknown> service;
        service.copy_from(site);
        auto tree = service.as<IVisualTreeService>();
        auto obs = make_self<Observer>();
        obs->diag = service.as<IXamlDiagnostics>();
        std::thread([tree, obs] {
            try {
                DWORD pid{};
                if (!GetWindowThreadProcessId(obs->controller, &pid) || !GetPropW(obs->controller, stateProp))
                    return;
                winrt::handle owner{OpenProcess(SYNCHRONIZE, FALSE, pid)};
                if (!owner)
                    throw_last_error();
                obs->ready.attach(CreateEventW(nullptr, TRUE, FALSE, nullptr));
                if (!obs->ready)
                    throw_last_error();
                init_apartment();
                plusmenu::ScopeExit apartment([] { winrt::uninit_apartment(); });
                auto hr = tree->AdviseVisualTreeChange(obs.get());
                if (SUCCEEDED(hr)) {
                    // 初始枚举和后续新增都由 XAML 通知。列表出现或托盘进程退出时解除订阅。
                    hr = hostStatus::waitForList(obs->ready.get(), owner.get());
                    tree->UnadviseVisualTreeChange(obs.get());
                }
                if (FAILED(hr) && GetPropW(obs->controller, stateProp))
                    hostStatus::send(obs->controller, hr);
            } catch (...) {
                if (GetPropW(obs->controller, stateProp))
                    hostStatus::send(obs->controller, to_hresult());
            }
        }).detach();
        return S_OK;
    } catch (...) {
        return to_hresult();
    }
};
struct Factory : implements<Factory, IClassFactory> {
    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown* outer, REFIID iid, void** out) noexcept override try {
        if (outer)
            return CLASS_E_NOAGGREGATION;
        return make_self<Tap>()->QueryInterface(iid, out);
    } catch (...) {
        return to_hresult();
    }
    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override {
        return S_OK;
    }
};
} // namespace plusmenu::ui
BOOL WINAPI DllMain(HMODULE m, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH)
        plusmenu::ui::module = m;
    return TRUE;
}
#pragma comment(linker, "/export:DllGetClassObject=CreateWinStartPlus,PRIVATE")
extern "C" HRESULT __stdcall CreateWinStartPlus(REFCLSID c, REFIID iid, void** out) try {
    if (c != winStartPlusTap || !isStartHost(GetCurrentProcessId()))
        return CLASS_E_CLASSNOTAVAILABLE;
    return winrt::make_self<plusmenu::ui::Factory>()->QueryInterface(iid, out);
} catch (...) {
    return winrt::to_hresult();
}
