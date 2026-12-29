#pragma once
#include "platform/windows/minimize_animation/minimize_animation_ipc.h"
#include <memory>

namespace lume::platform::windows::dock_genie {
enum class GraphicsStage { DeviceStatus, CompositionStatus, CreateDevice, Present, Commit };
// Lives in Lume's animation host. Closing the source process does not tear
// down the submitted frame, and all windows on a host share one D3D device.
class Renderer {
public:
    Renderer();
    ~Renderer();
    bool Start(minimize_detail::SharedControl&,std::wstring companionControl = {});
    bool Playing() const;
    void Frame();
    HANDLE DeviceRemovedEvent() const;
    void DeviceRemoved();
#ifdef LUME_GENIE_TESTING
    void FailForTest(GraphicsStage,HRESULT,unsigned count = 1);
    unsigned DeviceGenerationForTest() const;
    bool RecoveringForTest() const;
#endif
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
}
