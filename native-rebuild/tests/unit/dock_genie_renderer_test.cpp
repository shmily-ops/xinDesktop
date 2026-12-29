#include "platform/windows/minimize_animation/dock_genie_renderer.h"
#include "platform/windows/minimize_animation/dock_genie_packet.h"
#include "platform/windows/dock/dock_animation_targets.h"
#include <dxgi.h>
#include <cstring>
#include <cstdlib>
#include <iostream>
#include <vector>

using namespace lume::platform::windows;
using namespace lume::platform::windows::dock_genie;
using namespace lume::platform::windows::minimize_detail;
namespace {
void Check(bool ok,const char* message) {
    if (!ok) {
        std::cerr<<"FAIL "<<message<<" win32="<<GetLastError()<<std::endl;
        std::exit(1);
    }
}
void Pump(DWORD duration) {
    const auto until=GetTickCount64()+duration;
    do {
        MSG message{};
        while (PeekMessageW(&message,nullptr,0,0,PM_REMOVE)) {
            TranslateMessage(&message);DispatchMessageW(&message);
        }
        Sleep(5);
    } while (GetTickCount64()<until);
}
}
int main() {
    // No hooks, production mappings, user preferences or current desktop access.
    // Only this test thread is moved, and this desktop is never made visible.
    const auto original=GetThreadDesktop(GetCurrentThreadId());
    const auto desktopName=L"Lume.Genie.Renderer.Test."+std::to_wstring(GetCurrentProcessId());
    HDESK desktop=CreateDesktopW(desktopName.c_str(),nullptr,nullptr,0,GENERIC_ALL,nullptr);
    Check(desktop && SetThreadDesktop(desktop),"create private graphics desktop");
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    HWND source=CreateWindowExW(0,L"STATIC",L"Renderer fixture",WS_POPUP,
        100,100,180,120,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    Check(source!=nullptr,"create synthetic source window");
    ShowWindow(source,SW_SHOWNOACTIVATE);
    {
        SharedControl state{};
        state.version=ProtocolVersion;state.size=sizeof(state);
        state.enabled=TRUE;state.dockOnly=TRUE;state.durationMs=120;
        state.ownerPid=state.targetProcess=GetCurrentProcessId();
        dock_animation::Publisher dock;
        dock.Publish(MonitorFromWindow(source,MONITOR_DEFAULTTONEAREST),{});
        state.processes[0].pid=GetCurrentProcessId();
        state.processes[0].entries=1;
        const auto mappingName=L"Local\\"+desktopName;
        HANDLE mapping=CreateFileMappingW(INVALID_HANDLE_VALUE,nullptr,PAGE_READWRITE,
            0,sizeof(SharedControl),mappingName.c_str());
        Check(mapping && GetLastError()!=ERROR_ALREADY_EXISTS,"create private companion control");
        auto* peer=static_cast<SharedControl*>(MapViewOfFile(mapping,FILE_MAP_WRITE,0,0,sizeof(SharedControl)));
        Check(peer!=nullptr,"map private companion control");
        Renderer renderer;
        Check(renderer.Start(state,mappingName) && RendererWindow(state),"publish receiver before drawing");
        const auto receiver=RendererWindow(state);
        const auto submit=[&](Motion motion,SharedControl* expected) {
            const auto prior=expected ? Read(expected->dockFrames) : 0;
            Packet packet{{100,100,280,220},{180,280,220,320},0,motion};
            std::vector<BYTE> bytes(sizeof(packet)+180*120*4,0xff);
            std::memcpy(bytes.data(),&packet,sizeof(packet));
            COPYDATASTRUCT data{SnapshotMessage,static_cast<DWORD>(bytes.size()),bytes.data()};
            const auto start=GetTickCount64();
            const auto ghost=static_cast<HWND>(LongToHandle(static_cast<LONG>(
                SendMessageW(receiver,WM_COPYDATA,reinterpret_cast<WPARAM>(source),reinterpret_cast<LPARAM>(&data)))));
            const auto elapsed=GetTickCount64()-start;
            if (!expected) {
                Check(!ghost && !renderer.Playing(),"rejected submission leaves no overlay");
                return ghost;
            }
            std::cout<<"first-frame motion="<<static_cast<unsigned>(motion)<<" ms="<<elapsed<<std::endl;
            Check(ghost && IsWindow(ghost) && renderer.Playing() && Read(expected->dockFrames)>prior,
                "first frame is committed before the submit response");
            Check(elapsed<200,"first frame meets the hook IPC timeout");
            return ghost;
        };
        const auto finish=[&] {
            const auto until=GetTickCount64()+2000;
            while (renderer.Playing() && GetTickCount64()<until) {
                renderer.Frame();Pump(8);
            }
            Check(!renderer.Playing(),"submitted animation completes");
        };
        for (const auto motion:{Motion::Minimize,Motion::Restore,Motion::Launch,Motion::Close,Motion::Zoom}) {
            const auto overlay=submit(motion,&state);
            if (motion==Motion::Launch) {
                RECT area{};
                BYTE alpha=0;
                Check(GetWindowRect(overlay,&area) && area.left==100 && area.top==100 &&
                      area.right==280 && area.bottom==220, "a new window opens in place, not from the Dock");
                Check(GetLayeredWindowAttributes(overlay,nullptr,&alpha,nullptr) && alpha<32,
                    "launch starts with a translucent frame");
            }
            Pump(24);
            if (motion==Motion::Launch) {
                renderer.Frame();
                BYTE alpha=0;
                Check(GetLayeredWindowAttributes(overlay,nullptr,&alpha,nullptr) && alpha>32,
                    "the launch overlay gains opacity as it expands");
            }
            const auto pressedAt=GetTickCount();
            finish();
            const bool incoming=motion==Motion::Restore || motion==Motion::Launch;
            Check(dock.OpenedSince(source,pressedAt)==incoming,
                "a press delivered after the last frame is protected only for an incoming window");
            Check(dock_animation::OpenedSince(source,GetCurrentProcessId(),pressedAt)==incoming,
                "the target monitor record is readable from a different Dock");
            Check(!dock.OpenedSince(receiver,pressedAt),"another window can still be toggled");
            Pump(24);
            Check(!dock.OpenedSince(source,GetTickCount()),"a new click after handoff can still minimize");
        }
        Check(Read(state.dockCompleted)==5 && Read(state.dockFrames)>10,"all five motions draw complete frames");
        // Move the only active lease to the companion. Requests must be
        // attributed to that mapping and must not bypass any owner checks.
        *peer=state;
        peer->dockCompleted=0;
        peer->dockFrames=0;
        state.processes[0].entries=0;
        peer->processes[0].entries=0;
        submit(Motion::Minimize,nullptr);
        peer->processes[0].workers=1;
        peer->ownerTimeLow=1;
        submit(Motion::Minimize,nullptr);
        peer->ownerTimeLow=state.ownerTimeLow;
        peer->rendererPid=0;
        submit(Motion::Minimize,nullptr);
        peer->rendererPid=state.rendererPid;
        peer->enabled=FALSE;
        submit(Motion::Minimize,nullptr);
        peer->enabled=TRUE;
        submit(Motion::Restore,peer);
        finish();
        Check(Read(peer->dockCompleted)==1 && Read(peer->dockFrames)>2 && Read(state.dockCompleted)==5,
            "completed playback is credited to the correct host");
        const auto recover=[&](unsigned generation) {
            const auto until=GetTickCount64()+4000;
            while (renderer.RecoveringForTest() && GetTickCount64()<until) Pump(10);
            Check(!renderer.RecoveringForTest() && renderer.DeviceGenerationForTest()>generation,
                "automatic recovery creates a new graphics device");
            Check(RendererWindow(state)==receiver && RendererWindow(*peer)==receiver,
                "primary and companion retain their receiver after recovery");
            Check(!renderer.DeviceRemovedEvent() ||
                WaitForSingleObject(renderer.DeviceRemovedEvent(),0)==WAIT_TIMEOUT,
                "recovery clears the device-removal signal");
        };
        // GPU failure during an incoming companion animation must drop the
        // stale overlay, preserve attribution and let the next request work.
        auto generation=renderer.DeviceGenerationForTest();
        const auto interrupted=submit(Motion::Restore,peer);
        const auto completed=Read(peer->dockCompleted);
        renderer.FailForTest(GraphicsStage::DeviceStatus,DXGI_ERROR_DEVICE_REMOVED);
        renderer.Frame();
        Check(!IsWindow(interrupted) && !renderer.Playing() && Read(peer->dockCompleted)==completed,
            "device loss retires the overlay without reporting a completed animation");
        recover(generation);
        submit(Motion::Restore,peer);finish();

        // The same retry path handles reset, compositor invalidation, first
        // present and commit failures, including temporary recreation failure.
        for (const auto point:{GraphicsStage::DeviceStatus,GraphicsStage::CompositionStatus,
                              GraphicsStage::Present,GraphicsStage::Commit}) {
            generation=renderer.DeviceGenerationForTest();
            renderer.FailForTest(point,DXGI_ERROR_DEVICE_RESET);
            renderer.FailForTest(GraphicsStage::CreateDevice,E_FAIL,2);
            submit(Motion::Minimize,nullptr);
            Check(renderer.RecoveringForTest(),"graphics failures schedule recovery");
            recover(generation);
            submit(Motion::Minimize,peer);finish();
        }
        generation=renderer.DeviceGenerationForTest();
        Check(renderer.DeviceRemovedEvent() && SetEvent(renderer.DeviceRemovedEvent()),
            "device-removal notification is waitable by the host");
        renderer.DeviceRemoved();
        recover(generation);
        for (const auto motion:{Motion::Minimize,Motion::Restore,Motion::Launch,Motion::Close,Motion::Zoom}) {
            submit(motion,peer);finish();
        }
        for (const auto message:{WM_DWMCOMPOSITIONCHANGED,WM_DISPLAYCHANGE,WM_POWERBROADCAST}) {
            generation=renderer.DeviceGenerationForTest();
            if (message==WM_DISPLAYCHANGE)
                renderer.FailForTest(GraphicsStage::DeviceStatus,DXGI_ERROR_DEVICE_REMOVED);
            SendMessageW(receiver,message,message==WM_POWERBROADCAST ? PBT_APMRESUMEAUTOMATIC : 0,0);
            recover(generation);
            submit(Motion::Restore,peer);finish();
        }
        for (int cycle=0;cycle<12;++cycle) {
            generation=renderer.DeviceGenerationForTest();
            submit(Motion::Restore,peer);
            renderer.FailForTest(GraphicsStage::Present,DXGI_ERROR_DEVICE_REMOVED);
            renderer.Frame();
            Check(!renderer.Playing(),"mid-frame failure releases all playback resources");
            recover(generation);
            submit(Motion::Close,peer);finish();
        }
        generation=renderer.DeviceGenerationForTest();
        Pump(200);
        Check(generation==renderer.DeviceGenerationForTest(),"healthy idle does not keep rebuilding devices");
        const auto ghost=submit(Motion::Close,peer);
        UnmapViewOfFile(peer);
        CloseHandle(mapping);
        SendMessageW(receiver,CancelPlayback,reinterpret_cast<WPARAM>(source),reinterpret_cast<LPARAM>(ghost));
        Check(!renderer.Playing() && !IsWindow(ghost),"cancel releases the companion overlay");
        state.processes[0].entries=1;
        submit(Motion::Launch,&state);
        finish();
        Check(Read(state.dockCompleted)==6,"primary keeps working after companion teardown and recovery");
    }
    {
        SharedControl state{};
        state.version=ProtocolVersion;state.size=sizeof(state);
        state.enabled=TRUE;state.dockOnly=TRUE;state.durationMs=120;
        Renderer cold;
        cold.FailForTest(GraphicsStage::CreateDevice,E_FAIL,2);
        Check(cold.Start(state) && cold.RecoveringForTest(),
            "temporarily unavailable startup graphics retain a live receiver");
        const auto receiver=RendererWindow(state);
        const auto until=GetTickCount64()+3000;
        while (cold.RecoveringForTest() && GetTickCount64()<until) Pump(10);
        Check(!cold.RecoveringForTest() && cold.DeviceGenerationForTest() &&
            RendererWindow(state)==receiver,"startup graphics recover without restarting the host");
    }
    {
        SharedControl state{};
        state.enabled=TRUE;state.dockOnly=TRUE;
        {
            Renderer stopping;
            stopping.FailForTest(GraphicsStage::CreateDevice,E_FAIL,20);
            Check(stopping.Start(state) && stopping.RecoveringForTest(),"prepare a pending retry");
        }
        Pump(150);
        Check(!RendererWindow(state),"shutdown cancels retry and removes the receiver");
    }
    DestroyWindow(source);
    Check(SetThreadDesktop(original),"leave private desktop");
    Check(CloseDesktop(desktop),"close private desktop");
    std::cout<<"PASS renderer first frame, five motions, companion leases, graphics recovery and shutdown"<<std::endl;
    return 0;
}
