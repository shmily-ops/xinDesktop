#pragma once
#include "platform/windows/organizer/menu_style.h"
#include <windows.h>
#include <cstdint>
#include <string>

namespace lume::platform::windows {
enum class DockShellMenuAction : unsigned {
    None, Unavailable, Pin, Unpin, CloseWindow, Settings, Options, Open,
    NewCollection, Remove, CloseDock, NoneMaterial, Liquid, Frosted, Acrylic,
    AddStartMenu, RenameCollection, DeleteCollection, Reveal, RenameItem,
    RemoveFromLaunchpad, RemoveFromCollection, EndTask, Last = EndTask
};

struct DockShellMenuOptions {
    std::uint32_t actions=0;
    DockShellMenuAction material=DockShellMenuAction::None;
    bool english=false;
    bool traditional=false;
    // Application Dock icons share one menu for pinned and running states:
    // app name header, open/switch, pin state, file location, and (while
    // running) close/end task. File verbs stay available with streamline off.
    bool runningApp=false;
    // Appearance is decided by the settings page and forwarded to the host.
    MenuStyleOptions style = DefaultMenuStyle;
    // App display name shown as a muted header on the streamlined running-app menu.
    std::wstring title;
};

inline constexpr UINT DockShellMenuResultMessage=WM_APP+0x6c4;
inline constexpr std::uint32_t DockShellMenuBit(DockShellMenuAction action) {
    const auto id=static_cast<unsigned>(action);
    return id>=2&&id<=static_cast<unsigned>(DockShellMenuAction::Last)?1u<<id:0;
}
inline constexpr auto DockShellMenuMaterialBits=DockShellMenuBit(DockShellMenuAction::NoneMaterial)|
    DockShellMenuBit(DockShellMenuAction::Liquid)|DockShellMenuBit(DockShellMenuAction::Frosted)|
    DockShellMenuBit(DockShellMenuAction::Acrylic);
inline constexpr bool ValidDockShellMenuOptions(const DockShellMenuOptions& options) {
    constexpr auto allowed=(DockShellMenuBit(DockShellMenuAction::Last)<<1)-4;
    return options.actions&&!(options.actions&~allowed)&&
        (options.material==DockShellMenuAction::None||
         (DockShellMenuBit(options.material)&DockShellMenuMaterialBits));
}

inline bool AppendDockShellMenu(HMENU root,DockShellMenuOptions options,UINT commandBase) {
    using A=DockShellMenuAction;
    if(!ValidDockShellMenuOptions(options))return false;
    const auto text=[&](const wchar_t* simplified,const wchar_t* traditional,const wchar_t* english){
        return options.english?english:options.traditional?traditional:simplified;
    };
    const auto add=[&](HMENU popup,A action,const wchar_t* zh,const wchar_t* traditional,const wchar_t* en) {
        return !(options.actions&DockShellMenuBit(action))||
            AppendMenuW(popup,MF_STRING|(action==options.material?MF_CHECKED:0),
                        commandBase+static_cast<UINT>(action),text(zh,traditional,en));
    };
    if(options.runningApp){
        // Unified application menu: a muted app-name header, open/switch, pin
        // state and file location, then a divider before close and end task.
        // No file verbs on the executable on disk.
        bool ok=true;
        if(!options.title.empty())
            ok=AppendMenuW(root,MF_STRING|MF_DISABLED|MF_GRAYED,0,options.title.c_str())!=0;
        ok=ok&&add(root,A::Open,L"打开",L"開啟",L"Open")&&
            add(root,A::Pin,L"固定到 Dock",L"固定至 Dock",L"Pin to Dock")&&
            add(root,A::Unpin,L"从 Dock 移除",L"從 Dock 移除",L"Remove from Dock")&&
            add(root,A::Reveal,L"打开文件所在位置",L"開啟檔案所在位置",L"Open file location");
        if(options.actions&(DockShellMenuBit(A::CloseWindow)|DockShellMenuBit(A::EndTask)))
            ok=ok&&AppendMenuW(root,MF_SEPARATOR,0,nullptr)!=0;
        return ok&&add(root,A::CloseWindow,L"关闭窗口",L"關閉視窗",L"Close window")&&
            add(root,A::EndTask,L"结束任务",L"結束工作",L"End task");
    }
    const auto menu=CreatePopupMenu();
    if(!menu)return false;
    bool ok=add(menu,A::Open,L"打开",L"開啟",L"Open")&&
        add(menu,A::Reveal,L"打开文件所在位置",L"開啟檔案所在位置",L"Open file location")&&
        add(menu,A::Pin,L"固定到 Dock",L"固定至 Dock",L"Pin to Dock")&&
        add(menu,A::Unpin,L"从 Dock 移除",L"從 Dock 移除",L"Remove from Dock")&&
        add(menu,A::RemoveFromCollection,L"从集合移除",L"從集合移除",L"Remove from collection")&&
        add(menu,A::RemoveFromLaunchpad,L"从启动台移除",L"從啟動台移除",L"Remove from Launchpad")&&
        add(menu,A::CloseWindow,L"关闭窗口",L"關閉視窗",L"Close window")&&
        add(menu,A::EndTask,L"结束任务",L"結束工作",L"End task")&&
        add(menu,A::RenameCollection,L"重命名集合",L"重新命名集合",L"Rename collection")&&
        add(menu,A::DeleteCollection,L"删除集合",L"刪除集合",L"Delete collection")&&
        add(menu,A::Remove,L"移除",L"移除",L"Remove")&&
        add(menu,A::NewCollection,L"新建集合",L"新增集合",L"New collection")&&
        add(menu,A::AddStartMenu,L"添加开始菜单",L"新增開始功能表",L"Add Start menu")&&
        add(menu,A::Options,L"选项",L"選項",L"Options");
    if(ok&&(options.actions&DockShellMenuMaterialBits)){
        const auto material=CreatePopupMenu();
        ok=material&&add(material,A::NoneMaterial,L"透明",L"透明",L"Transparent")&&
            add(material,A::Liquid,L"液态玻璃",L"液態玻璃",L"Liquid glass")&&
            add(material,A::Frosted,L"磨砂玻璃",L"磨砂玻璃",L"Frosted glass")&&
            add(material,A::Acrylic,L"亚克力",L"壓克力",L"Acrylic")&&
            AppendMenuW(menu,MF_POPUP,reinterpret_cast<UINT_PTR>(material),text(L"材质",L"材質",L"Material"));
        if(!ok&&material)DestroyMenu(material);
    }
    ok=ok&&add(menu,A::Settings,L"Dock 设置",L"Dock 設定",L"Dock settings")&&
        add(menu,A::CloseDock,L"关闭 Dock",L"關閉 Dock",L"Close Dock")&&
        AppendMenuW(root,MF_POPUP,reinterpret_cast<UINT_PTR>(menu),L"ice");
    if(!ok)DestroyMenu(menu);
    return ok;
}
}
