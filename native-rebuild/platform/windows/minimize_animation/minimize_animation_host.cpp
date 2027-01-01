#include "platform/windows/minimize_animation/minimize_animation_ipc.h"
#include <filesystem>
#include <dwmapi.h>
#include "dock_genie_renderer.h"
using namespace lume::platform::windows::minimize_detail;

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HANDLE mapping=OpenFileMappingW(FILE_MAP_ALL_ACCESS,FALSE,ObjectName(NativeBits,L"Control").c_str());
    if (!mapping) return 1;
    auto* state=static_cast<SharedControl*>(MapViewOfFile(mapping,FILE_MAP_ALL_ACCESS,0,0,sizeof(SharedControl)));
    if (!state || state->version!=ProtocolVersion || state->size!=sizeof(SharedControl)) {
        if (state) UnmapViewOfFile(state);
        CloseHandle(mapping);
        return 2;
    }
    HANDLE stop=OpenEventW(SYNCHRONIZE|EVENT_MODIFY_STATE,FALSE,ObjectName(NativeBits,L"Stop").c_str());
    HANDLE ready=OpenEventW(EVENT_MODIFY_STATE,FALSE,ObjectName(NativeBits,L"Ready").c_str());
    HANDLE owner=OpenProcess(SYNCHRONIZE|PROCESS_QUERY_LIMITED_INFORMATION,FALSE,state->ownerPid);
    HMODULE hookModule=nullptr; HHOOK cbt=nullptr,shown=nullptr;
    FILETIME created{},exit{},kernel{},user{};
    const bool ownerValid=owner && GetProcessTimes(owner,&created,&exit,&kernel,&user) &&
        static_cast<LONG>(created.dwLowDateTime)==state->ownerTimeLow &&
        static_cast<LONG>(created.dwHighDateTime)==state->ownerTimeHigh;
    DWORD error=ERROR_INVALID_HANDLE;
    InterlockedExchange(&state->hostPid,static_cast<LONG>(GetCurrentProcessId()));
    using lume::platform::windows::dock_genie::Renderer;
    std::unique_ptr<Renderer> renderer;
    const auto startRenderer=[&] {
        renderer=std::make_unique<Renderer>();
        return renderer->Start(*state,NativeBits==64 && !state->targetThread ?
            ObjectName(32,L"Control") : std::wstring{});
    };
    HANDLE primary=nullptr;
    if (Read(state->dockOnly)) {
        if (NativeBits==32 && RendererWindow(*state))
            primary=OpenProcess(SYNCHRONIZE,FALSE,static_cast<DWORD>(Read(state->rendererPid)));
        if (!primary && !startRenderer()) error=ERROR_NOT_SUPPORTED;
    }
    HOOKPROC cbtProc=nullptr, shownProc=nullptr;
    LONG (*callsProc)()=nullptr;
    if (stop && ready && ownerValid && error!=ERROR_NOT_SUPPORTED) {
        std::wstring path(32768,L'\0');
        const auto size=GetModuleFileNameW(nullptr,path.data(),static_cast<DWORD>(path.size()));
        path.resize(size);
        path=(std::filesystem::path(path).parent_path()/
             (L"IceMinimizeHook"+std::to_wstring(NativeBits)+L".dll")).wstring();
        hookModule=LoadLibraryExW(path.c_str(),nullptr,LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (hookModule) {
            cbtProc=Procedure<HOOKPROC>(hookModule,"IceMinimizeCbt");
            shownProc=Procedure<HOOKPROC>(hookModule,"IceMinimizeShown");
            callsProc=Procedure<LONG (*)()>(hookModule,"IceMinimizeHookCalls");
            if (cbtProc && shownProc && callsProc) {
                cbt=SetWindowsHookExW(WH_CBT,cbtProc,hookModule,state->targetThread);
                if (cbt) shown=SetWindowsHookExW(WH_CALLWNDPROCRET,shownProc,hookModule,state->targetThread);
                error=cbt && shown ? ERROR_SUCCESS : GetLastError();
            } else error=ERROR_PROC_NOT_FOUND;
        } else error=GetLastError();
    }
    InterlockedExchange(&state->installedHooks,(cbt?1:0)+(shown?1:0));
    InterlockedExchange(&state->startupError,static_cast<LONG>(error));
    if (ready) SetEvent(ready);
    if (!error) {
        // A global hook can stay registered yet stop receiving events (or be
        // shadowed by a later hook). Probe our own delivery counter with a
        // hidden window and move both hooks back to the head of the chain
        // when it stalls.
        constexpr wchar_t ProbeProperty[]=L"Lume.MinimizeAnimation.HookProbe.v1";
        constexpr ULONGLONG ProbeIntervalMs=15000;
        const auto reinstall=[&]() -> bool {
            const HHOOK nextCbt=SetWindowsHookExW(WH_CBT,cbtProc,hookModule,state->targetThread);
            const HHOOK nextShown=nextCbt ?
                SetWindowsHookExW(WH_CALLWNDPROCRET,shownProc,hookModule,state->targetThread) : nullptr;
            if (!nextCbt || !nextShown) {
                if (nextShown) UnhookWindowsHookEx(nextShown);
                if (nextCbt) UnhookWindowsHookEx(nextCbt);
                return false;
            }
            if (shown) UnhookWindowsHookEx(shown);
            if (cbt) UnhookWindowsHookEx(cbt);
            cbt=nextCbt; shown=nextShown;
            InterlockedExchange(&state->installedHooks,2);
            return true;
        };
        bool quit=false;
        ULONGLONG lastProbe=GetTickCount64();
        while (!quit) {
            HANDLE waits[4]{stop,owner};
            DWORD count=2, primaryIndex=MAXDWORD, deviceIndex=MAXDWORD;
            if (primary) {primaryIndex=count;waits[count++]=primary;}
            if (renderer && renderer->DeviceRemovedEvent()) {
                deviceIndex=count;waits[count++]=renderer->DeviceRemovedEvent();
            }
            const bool animating=renderer && renderer->Playing();
            const DWORD result=MsgWaitForMultipleObjectsEx(count,waits,animating?0:(DWORD)ProbeIntervalMs,
                QS_ALLINPUT,MWMO_INPUTAVAILABLE);
            if (deviceIndex!=MAXDWORD && result==WAIT_OBJECT_0+deviceIndex) {
                renderer->DeviceRemoved();
                continue;
            }
            if (primaryIndex!=MAXDWORD && result==WAIT_OBJECT_0+primaryIndex) {
                // A companion can outlive a failed primary. Keep its hooks
                // usable until the shell restarts the pair or disables them.
                CloseHandle(primary);
                primary=nullptr;
                InterlockedExchange(&state->rendererWindow,0);
                if (!Read(state->enabled) || !startRenderer()) break;
                continue;
            }
            if (result==WAIT_TIMEOUT) {
                if (animating) {
                    renderer->Frame();
                    if (renderer->Playing() && FAILED(DwmFlush())) Sleep(8);
                }
                const auto now=GetTickCount64();
                if (now-lastProbe>=ProbeIntervalMs) {
                    lastProbe=now;
                    const LONG before=callsProc();
                    HWND probe=CreateWindowExW(WS_EX_TOOLWINDOW,L"STATIC",L"",WS_POPUP,0,0,1,1,
                        nullptr,nullptr,nullptr,nullptr);
                    if (probe) {
                        SetPropW(probe,ProbeProperty,reinterpret_cast<HANDLE>(1));
                        DestroyWindow(probe);
                    }
                    if (callsProc()==before) reinstall();
                }
                continue;
            }
            if (result!=WAIT_OBJECT_0+count) break;
            MSG msg{};
            while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
                if (msg.message==WM_QUIT) { quit=true; break; }
                TranslateMessage(&msg); DispatchMessageW(&msg);
            }
        }
    }
    InterlockedExchange(&state->enabled,FALSE);
    if (stop) SetEvent(stop);
    if (shown) UnhookWindowsHookEx(shown);
    if (cbt) UnhookWindowsHookEx(cbt);
    InterlockedExchange(&state->installedHooks,0);
    // Target workers pin their own DLL and hold the stop/owner/Host handles.
    // This process can leave after a bounded drain without unloading code in a
    // target or pretending its DWM restoration has completed. The runtime keeps
    // those leases and IPC alive until the target actually releases them.
    const auto drainDeadline=GetTickCount64()+HostDrainTimeoutMs;
    while (ActiveWorkers(*state) || ActiveEntries(*state)) {
        ReapExitedTargets(*state);
        if (GetTickCount64()>=drainDeadline) break;
        MSG msg{};
        while (PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&msg); DispatchMessageW(&msg);
        }
        Sleep(10);
    }
    const bool outstanding=ActiveWorkers(*state) || ActiveEntries(*state);
    InterlockedExchange(&state->rendererWindow,0);
    renderer.reset();
    if (hookModule) FreeLibrary(hookModule);
    for (HANDLE h:{stop,ready,owner,primary}) if (h) CloseHandle(h);
    UnmapViewOfFile(state); CloseHandle(mapping);
    return error ? 3 : outstanding ? 4 : 0;
}
