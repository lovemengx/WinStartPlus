#include "../src/identity.h"
#include "../src/platform/cleanup.h"
#undef GetCurrentTime
#include <ocidl.h>
#include <xamlom.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.UI.Xaml.h>
#include <winrt/Windows.UI.Xaml.Controls.h>
#include <winrt/Windows.UI.Xaml.Automation.h>
#include <winrt/Windows.UI.Xaml.Media.h>
#include <cstdio>
#include <thread>

using namespace winrt;
using namespace Windows::UI::Xaml;
using namespace Windows::UI::Xaml::Controls;
using namespace Windows::UI::Xaml::Automation;
using Inspectable = Windows::Foundation::IInspectable;
static HMODULE module;
struct Observer : implements<Observer, IVisualTreeServiceCallback> {
    FILE* snapshot{};
    com_ptr<IXamlDiagnostics> diag;
    HRESULT STDMETHODCALLTYPE OnVisualTreeChange(ParentChildRelation r, VisualElement v,
                                                 VisualMutationType type) noexcept override {
        if (type != VisualMutationType::Add || !snapshot || !v.Type)
            return S_OK;
        try {
            fwprintf(snapshot, L"%llu %llu %s %s\n", r.Parent, v.Handle, v.Type, v.Name ? v.Name : L"");
            if (v.Name && *v.Name && v.Type) {
                Inspectable obj;
                check_hresult(diag->GetIInspectableFromHandle(
                    v.Handle, reinterpret_cast<::IInspectable**>(put_abi(obj))));

                if (auto fe = obj.try_as<FrameworkElement>()) {
                    auto pos = fe.TransformToVisual(nullptr).TransformPoint({0, 0});
                    fwprintf(snapshot, L"pos: %s %g,%g %gx%g (w:%g h:%g minW:%g maxW:%g minH:%g maxH:%g)\n",
                             v.Name, pos.X, pos.Y, fe.ActualWidth(), fe.ActualHeight(), fe.Width(),
                             fe.Height(), fe.MinWidth(), fe.MaxWidth(), fe.MinHeight(), fe.MaxHeight());
                }
                if (auto grid = obj.try_as<GridView>(); grid && !wcscmp(v.Name, L"PinnedList")) {
                    fwprintf(snapshot, L"native reorder=%d drag=%d drop=%d\n", grid.CanReorderItems(),
                             grid.CanDragItems(), grid.AllowDrop());

                    fwprintf(snapshot, L"Grid: %u pins\n", grid.Items().Size());
                    for (unsigned i = 0; i < grid.Items().Size(); i++) {
                        auto data = grid.Items().GetAt(i);
                        fwprintf(snapshot, L"Item %u %s", i, get_class_name(data).c_str());
                        if (auto container = grid.ContainerFromIndex(i).try_as<FrameworkElement>())
                            fwprintf(snapshot, L" id: %s",
                                     AutomationProperties::GetAutomationId(container).c_str());
                        fwprintf(snapshot, L"\n");
                    }
                }
            }
        } catch (...) {
            fwprintf(snapshot, L"layout probe: %08x\n", unsigned(to_hresult()));
        }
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
                init_apartment();
                plusmenu::ScopeExit apartment([] { winrt::uninit_apartment(); });
                wchar_t path[MAX_PATH]{};
                GetModuleFileNameW(module, path, MAX_PATH);
                auto& snapshot = obs->snapshot;
                _wfopen_s(&snapshot, (std::wstring(path) + L".txt").c_str(), L"w, ccs=UTF-8");
                if (!snapshot)
                    return;
                plusmenu::ScopeExit close([&] {
                    fclose(snapshot);
                    snapshot = nullptr;
                });
                auto hr = tree->AdviseVisualTreeChange(obs.get());
                if (SUCCEEDED(hr))
                    tree->UnadviseVisualTreeChange(obs.get());
                fwprintf(snapshot, L"End %08lx\n", hr);
            } catch (...) {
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
BOOL WINAPI DllMain(HMODULE m, DWORD reason, void*) {
    if (reason == DLL_PROCESS_ATTACH)
        module = m;
    return TRUE;
}
#pragma comment(linker, "/export:DllGetClassObject=CreateStartInspector,PRIVATE")
extern "C" HRESULT __stdcall CreateStartInspector(REFCLSID c, REFIID iid, void** out) try {
    if (c != winStartPlusTap || !isStartHost(GetCurrentProcessId()))
        return CLASS_E_CLASSNOTAVAILABLE;
    return make_self<Factory>()->QueryInterface(iid, out);
} catch (...) {
    return to_hresult();
}
