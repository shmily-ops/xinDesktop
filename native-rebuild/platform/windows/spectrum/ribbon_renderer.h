#pragma once
#include "platform/windows/widget_ui/widget_canvas.h"
#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <vector>

// 样式四：薄纱丝带声波。定稿自 WebGL2 预览（ai-soundwave-preview.html），
// 全部参数与曲线固化为内置常量，应用内不提供调节项。
// 渲染走独立 D3D11 离屏管线（16 条丝带 + 基线 → 亮部提取/模糊 → 合成），
// 读回预乘 BGRA 交给 WidgetCanvas::ImageFrame。
namespace lume::platform::windows {

// 单帧驱动状态：循环时间（秒）、总响度 0..1.25、8 个对数频段能量 0..1、节拍瞬态 0..1。
struct RibbonState {
    float time=0.0f;
    float amp=0.0f;
    std::array<float,8> bands{};
    float pulse=0.0f;
};

// 把系统回环 FFT 幅度 + 21ms 时域包络换算成相对响度/频段/节拍瞬态（自适应参考、快起慢放）。
class RibbonAudioFollower final {
public:
    void Reset();
    // 空帧或全零帧按静音衰减；seconds 为距上一帧的秒数；envelope 为最新 ~21ms 时域 RMS。
    void Step(const std::vector<float>& left,const std::vector<float>& right,unsigned sampleRate,float seconds,float envelope);
    float Amp()const{return amp_;}
    const std::array<float,8>& Bands()const{return bands_;}
    float Pulse()const{return pulse_;}
private:
    float amp_=0.0f;
    float pulse_=0.0f;
    std::array<float,8> bands_{};
    float refDb_=-22.0f;
    float refFastDb_=-24.0f;
    std::array<float,8> refBandDb_{-30.0f,-30.0f,-30.0f,-30.0f,-30.0f,-30.0f,-30.0f,-30.0f};
};

class RibbonRenderer final {
public:
    RibbonRenderer();
    ~RibbonRenderer();
    RibbonRenderer(const RibbonRenderer&)=delete;
    RibbonRenderer& operator=(const RibbonRenderer&)=delete;
    // width/height 为输出像素尺寸；返回预乘 BGRA（WidgetBitmap）。内部超过 1600 像素时等比降分辨率。
    // opaque=true 时叠加深色渐变底（仅离线对照预览页用）；桌面组件用透明底。
    bool Render(unsigned width,unsigned height,const RibbonState& state,bool opaque,WidgetBitmap& out);
    // 释放 D3D 设备与纹理（切换样式/停止时调用）。
    void Reset();
    bool Ready()const;
    // 最近一次失败原因（着色器编译/设备创建）；空表示正常。
    const std::string& LastError()const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}
