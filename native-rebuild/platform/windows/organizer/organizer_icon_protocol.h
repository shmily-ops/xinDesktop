#pragma once
#include <cstdint>
#include <cstddef>
#include <string_view>

namespace lume::platform::windows::organizer_icon_ipc {
constexpr std::uint32_t ContextMenuFinishedMessage=0x8000u+0x6c3u;
constexpr std::uint32_t RenameItem=1;
constexpr std::uint32_t AddToDock=2,AddToLaunchpad=3;
// The async completion may arrive after a second item was right-clicked.
inline std::intptr_t PathToken(std::wstring_view path) {
    std::uintptr_t token=2166136261u;
    for(const auto c:path)token=(token^c)*16777619u;
    return static_cast<std::intptr_t>(token);
}
constexpr long DockPreparing=0,DockShowing=1,DockCanceled=2;
constexpr std::uint32_t Magic=0x4c554943;
constexpr std::uint32_t Version=9;
constexpr std::size_t MaxShellContextPaths=256;
constexpr std::size_t MaxPath=32768,MaxSide=256,MaxPixels=MaxSide*MaxSide;
enum class Operation:std::uint32_t { Extract,ShellContextMenu,DockContextMenu };
enum class Result:std::uint32_t { Pending,Missing,Ready };
struct Message {
    std::uint32_t magic=Magic,version=Version;
    Operation operation=Operation::Extract;
    std::uint32_t pathLength=0,width=0,height=0,requestedSide=64;
    Result result=Result::Pending;
    std::uint64_t menuOwner=0;
    std::int32_t menuX=0,menuY=0;
    std::uint32_t menuPathCount=0,menuPathLength=0;
    // 0 Simplified Chinese, 1 English, 2 Traditional Chinese.
    std::uint32_t dockActions=0,dockMaterial=0,dockLanguage=0,dockSelected=0,dockRunningApp=0;
    // User-tunable Shell menu appearance, mirrored from MenuStyleOptions.
    std::uint32_t menuTheme=0,menuCorner=14,menuBlur=28,menuOpacity=72,menuEndTaskAccent=0,menuStreamline=1;
    // App title drawn as the muted header of the streamlined running-app menu.
    wchar_t menuTitle[160]{};
    long dockPhase=0; // Atomically claimed when ready to display, or canceled by the client.
    wchar_t path[MaxPath]{};
    wchar_t menuPaths[MaxPath]{};
    std::uint32_t pixels[MaxPixels]{};
};
}
