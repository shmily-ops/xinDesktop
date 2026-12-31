#pragma once
#include "platform/windows/material/material_api.h"
#include "platform/windows/material/glass_scope.h"

namespace lume::platform::windows {
enum class WidgetMaterialState { Detached, Starting, Ready, TransparentFallback };
// Reusable per-window lease; GPU devices and WGC sessions are shared inside the DLL.
class WidgetMaterialRuntime final {
public:
    WidgetMaterialRuntime()=default;
    ~WidgetMaterialRuntime(){Detach();}
    WidgetMaterialRuntime(const WidgetMaterialRuntime&)=delete;
    WidgetMaterialRuntime& operator=(const WidgetMaterialRuntime&)=delete;
    bool Attach(const IceMaterialParameters&);
    bool Update(const IceMaterialParameters&);
    void Detach();
    WidgetMaterialState State() const;
    IceMaterialStatus Status() const;
    // The liquid glass settings of one scope (IceMaterialParameters::studioScope),
    // for the surfaces attached now and later. Null restores the defaults. Any thread.
    static void SetStudioSettings(uint32_t scope,const IceStudioSettings*);
    static void SetWallpaper(const RECT* monitor,const wchar_t* still,bool cover=false,DWORD fadeMs=0);
private:
    HMODULE module_=nullptr;
    IceMaterialHandle handle_=0;
    IceMaterialUpdateFn update_=nullptr;
    IceMaterialDetachFn detach_=nullptr;
    IceMaterialInspectFn inspect_=nullptr;
    IceMaterialParameters parameters_{};
    DWORD loadError_=0;
    bool attempted_=false;
    mutable bool diagnosticSeen_=false;
    mutable IceMaterialStatus diagnosticPrevious_{};
    void RecordStatus(const IceMaterialStatus&) const;
};
}
