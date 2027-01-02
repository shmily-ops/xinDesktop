#include "platform/windows/spectrum/ribbon_renderer.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <dxgi.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include <type_traits>

namespace lume::platform::windows {
namespace {
// 极简 COM 智能指针（避免依赖 wrl，MinGW/MSVC 均可编译）。
template<typename T>
class ComPtr {
public:
    ComPtr()=default;
    ~ComPtr(){Reset();}
    ComPtr(const ComPtr&)=delete;
    ComPtr& operator=(const ComPtr&)=delete;
    ComPtr(ComPtr&& other) noexcept:p_(other.p_){other.p_=nullptr;}
    ComPtr& operator=(ComPtr&& other) noexcept{
        if(this!=&other){Reset();p_=other.p_;other.p_=nullptr;}
        return *this;
    }
    void Reset(){if(p_)p_->Release();p_=nullptr;}
    T* Get()const{return p_;}
    T** GetAddressOf(){return &p_;}
    T* operator->()const{return p_;}
    explicit operator bool()const{return p_!=nullptr;}
private:
    T* p_=nullptr;
};

// ===================== 固化的定稿参数（来自 WebGL 预览） =====================
constexpr float kPi=3.14159265359f;
constexpr float kTau=6.28318530718f;
constexpr float kExposure=2.26f;
constexpr float kBloom=1.08f;
constexpr float kStrands=150.0f;
constexpr float kAmpGain=1.0f;
constexpr float kBodyMul=1.0f;
constexpr float kFocal=760.0f;
constexpr float kDepthWrap=36.0f;
constexpr float kDepthK=0.0125f;
constexpr float kDepthFreq=0.36f;
constexpr float kVirtualW=640.0f,kVirtualH=360.0f;
constexpr float kX0=32.0f,kX1=608.0f,kXW=576.0f;
constexpr int kRibbonCount=16;
constexpr int kSegments=180;
constexpr int kMaxInstances=16;

struct FamilyDef { float fib,h0,h1,h2,s,v,alpha; };
constexpr FamilyDef kFamilies[12]={
    {0.20f,291,285,276,0.76f,1,0.70f}, // 0 紫罗兰 → 蓝紫 → 深紫
    {0.34f,218,202,195,0.92f,1,0.86f}, // 1 蓝 → 天蓝 → 蓝青
    {0.50f,192,178,164,0.92f,1,0.96f}, // 2 青 → 水青
    {0.24f,358,6,16,0.99f,1,1.00f},    // 3 红 → 珊瑚橙
    {0.20f,258,238,220,0.88f,1,0.48f}, // 4 紫 → 靛蓝
    {0.30f,26,36,44,0.96f,1,0.92f},    // 5 橙 → 金 → 琥珀黄
    {0.48f,166,152,140,0.90f,1,0.92f}, // 6 青 → 翠绿
    {0.16f,306,322,338,0.90f,1,0.72f}, // 7 玫粉 → 粉
    {0.24f,224,204,188,0.90f,1,0.78f}, // 8 天蓝
    {0.42f,206,188,172,0.92f,1,0.80f}, // 9 青蓝细带
    {0.26f,342,0,16,0.94f,1,0.80f},    // 10 珊瑚红细带
    {0.22f,286,266,246,0.88f,1,0.72f}, // 11 紫蓝细带
};

struct BumpDef { float c,a,s,k; };
struct RibbonDef {
    int fam;
    float qb,qa,yaw,z,zt,pin0,pin1,tailR;
    float alpha;
    int band;
    float ph;
    float veil,wh,op,nk;
    bool over;
    const float* gainT;
    const float* gainV;
    int gainN;
    int nb;
    BumpDef bumps[6];
};

constexpr float kGainT12[]={0,3,6,12,18,24,30,36,40,43,45,48};
constexpr float kGainV12[]={.30f,.08f,0,0,.04f,.08f,.12f,.36f,.62f,.84f,.82f,.30f};
constexpr float kGainT13[]={0,4,8,12,16,20,24,28,32,36,40,43,46.5f,48};
constexpr float kGainV13[]={.40f,.18f,.05f,0,.02f,.08f,.15f,.30f,.50f,.70f,.76f,.68f,.66f,.40f};
constexpr float kGainT14[]={0,4,8,12,16,20,24,27,30,33,36,39,42,48};
constexpr float kGainV14[]={.15f,.10f,.06f,.05f,.10f,.30f,.50f,.75f,.95f,1.00f,.85f,.55f,.25f,.15f};
constexpr float kGainT15[]={0,6,12,20,26,32,36,40,44,47,48};
constexpr float kGainV15[]={.30f,.15f,.12f,.20f,.28f,.25f,.45f,.70f,.95f,1.00f,.30f};

// 16 条丝带（xa=8, xb=652 固定）：字段顺序与头注释一致。
constexpr RibbonDef kRibbons[kRibbonCount]={
    // R0 底层紫蓝薄纱
    {4,.30f,.35f,.06f,105,60,62,572,2.0f,.62f,3,.4f,.35f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,{{142,34,100,-.35f},{382,-46,120,.35f}}},
    // R1 淡紫/玫紫主峰
    {0,.16f,.52f,-.035f,-10,-55,88,596,2.6f,.88f,1,1.9f,.42f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,4,
     {{104,16,70,-.30f},{182,8,58,-.30f},{254,104,100,-.30f},{352,14,64,.28f}}},
    // R2 红 → 珊瑚（over 混合）
    {3,.34f,.80f,.085f,20,70,78,556,2.4f,1.00f,4,5.8f,0.0f,.32f,1.25f,1.0f,true,nullptr,nullptr,0,3,
     {{196,96,92,-.42f},{386,-48,74,.40f},{466,34,58,.40f}}},
    // R3 青色主束（透背网纱）
    {2,.26f,.72f,-.06f,-55,-45,70,600,3.0f,.95f,2,4.6f,1.0f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{356,-100,84,-.30f},{424,100,84,-.12f}}},
    // R4 蓝 → 天蓝
    {1,.46f,.92f,.075f,20,-60,104,574,2.4f,.92f,0,3.1f,.45f,1.0f,1.0f,.60f,false,nullptr,nullptr,0,3,
     {{138,26,70,-.38f},{248,-56,76,.35f},{324,28,52,-.30f}}},
    // R5 水青
    {6,.34f,.95f,-.09f,-90,55,86,590,2.4f,.94f,6,.9f,.80f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{224,-48,74,.32f},{520,5,50,-.32f}}},
    // R6 玫粉
    {7,.36f,1.0f,.10f,-35,90,82,580,2.4f,.58f,5,2.7f,0.0f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{302,-40,70,.34f},{444,-14,54,.20f}}},
    // R7 琥珀金
    {5,.34f,.80f,-.05f,-20,-45,430,624,2.6f,.92f,5,5.2f,0.0f,.60f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{428,12,40,-.20f},{492,28,60,.30f}}},
    // R8 天蓝
    {8,.42f,.95f,.07f,5,60,96,566,2.0f,.66f,7,3.8f,.60f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{162,-24,64,.30f},{468,-26,58,.30f}}},
    // R9 青蓝细带
    {9,.46f,.85f,.11f,-15,70,120,540,1.4f,.46f,3,4.1f,.80f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,2,
     {{300,-52,58,.35f},{420,64,60,-.35f}}},
    // R10 珊瑚红细带（over）
    {10,.46f,.85f,-.14f,15,-75,110,560,1.5f,.42f,5,6.3f,0.0f,.60f,2.0f,1.0f,true,nullptr,nullptr,0,3,
     {{250,44,56,.30f},{360,-58,66,-.30f},{470,40,52,.30f}}},
    // R11 紫蓝细带
    {11,.46f,.90f,.16f,55,55,95,585,1.4f,.44f,1,1.2f,0.0f,1.0f,1.0f,1.0f,false,nullptr,nullptr,0,3,
     {{220,36,60,-.35f},{330,46,54,.30f},{450,-50,64,.35f}}},
    // R12 蓝色主穹（阶段限定）
    {1,.20f,.62f,.04f,10,70,120,556,2.2f,.92f,0,2.4f,.60f,1.0f,1.0f,1.0f,false,kGainT12,kGainV12,12,2,
     {{336,130,82,-.06f},{404,24,48,.25f}}},
    // R13 翠绿翼（阶段限定，over）
    {6,.30f,.85f,-.07f,15,55,180,596,2.2f,.86f,6,1.6f,.50f,.60f,1.25f,1.0f,true,kGainT13,kGainV13,14,1,
     {{490,42,84,-.32f}}},
    // R14 橙红细纱带（阶段限定，over）
    {3,.42f,.95f,.06f,-30,-40,220,596,2.0f,.85f,4,3.4f,0.0f,.40f,.85f,1.0f,true,kGainT14,kGainV14,14,2,
     {{392,30,74,.30f},{476,18,62,-.20f}}},
    // R15 金色长尾（阶段限定）
    {5,.32f,.80f,-.05f,-10,-40,400,632,2.6f,.95f,5,2.2f,0.0f,.60f,1.0f,1.0f,false,kGainT15,kGainV15,11,2,
     {{516,40,76,.25f},{576,16,42,.15f}}},
};

constexpr float kGST[]={0,4,8,12,16,20,24,28,32,36,40,44,46,48};
constexpr float kGSV[]={0.50f,0.32f,0.22f,0.22f,0.46f,0.84f,1.00f,0.90f,0.86f,0.82f,0.74f,0.62f,0.72f,0.50f};
constexpr float kPHPurple[]={0.92f,0.80f,0.78f,0.76f,0.90f,1.12f,1.26f,0.98f,0.62f,0.68f,0.84f,0.96f,1.26f,0.92f};
constexpr float kPHPink[]={0.55f,0.45f,0.42f,0.36f,0.58f,0.84f,0.78f,0.76f,0.48f,0.42f,0.24f,0.18f,0.12f,0.55f};
constexpr float kPHTeal[]={0.78f,0.72f,0.80f,0.90f,0.95f,0.98f,1.06f,1.08f,0.90f,0.90f,0.75f,0.62f,0.82f,0.80f};
constexpr float kPHBlue[]={1.05f,1.18f,1.40f,1.56f,1.15f,0.92f,0.80f,1.02f,1.35f,1.35f,1.20f,0.86f,0.78f,1.05f};
constexpr float kPHRed[]={0.55f,0.50f,0.50f,0.70f,0.75f,1.00f,1.05f,0.90f,0.30f,0.28f,0.12f,0.06f,0.05f,0.55f};
constexpr float kPHGold[]={1.05f,0.95f,0.95f,1.15f,0.95f,1.00f,0.90f,1.00f,1.05f,1.08f,1.15f,1.25f,1.15f,1.05f};
constexpr int kCurveN=14;

float InterpCurve(const float* T,const float* V,int n,float tt){
    int gi=0;while(gi<n-2&&T[gi+1]<=tt)++gi;
    const float f=(tt-T[gi])/(T[gi+1]-T[gi]);
    return V[gi]+(V[gi+1]-V[gi])*(0.5f-0.5f*std::cos(kPi*f));
}

void HsvToRgb(float h,float s,float v,float out[3]){
    h=std::fmod(h,360.0f);if(h<0)h+=360.0f;
    const float c=v*s;
    const float x=c*(1.0f-std::fabs(std::fmod(h/60.0f,2.0f)-1.0f));
    const float m=v-c;
    float r=0,g=0,b=0;
    if(h<60){r=c;g=x;}else if(h<120){r=x;g=c;}else if(h<180){g=c;b=x;}
    else if(h<240){g=x;b=c;}else if(h<300){r=x;b=c;}else{r=c;b=x;}
    out[0]=r+m;out[1]=g+m;out[2]=b+m;
}

struct RibbonFrame {
    float bc[6],ba[6],bs[6],bk[6];
    int nb;
    float alphaK;
};

struct SceneFrame {
    RibbonFrame ribbons[kRibbonCount];
    float camX;
    float brightMul;
    float satK;
    float calm;
    float ampDrive;
    int order[kRibbonCount];
    int runStart[8];
    int runCount[8];
    int runOver[8];
    int runs;
};

void Modulate(float time,float amp,const std::array<float,8>& bands,float pulse,SceneFrame& out){
    // 节拍瞬态整体抬升：驱动高度/亮度/纱面丝纹；脉冲 0 时与定稿定帧完全一致。
    const float p=std::clamp(pulse,0.0f,1.0f);
    const float drive=amp*(1.0f+0.11f*p);
    const float aEnv=std::clamp(drive,0.0f,1.25f);
    float tt=std::fmod(time,48.0f);if(tt<0)tt+=48.0f;
    const float gS=InterpCurve(kGST,kGSV,kCurveN,tt);
    const float gPurple=InterpCurve(kGST,kPHPurple,kCurveN,tt);
    const float gPink=InterpCurve(kGST,kPHPink,kCurveN,tt);
    const float gTeal=InterpCurve(kGST,kPHTeal,kCurveN,tt);
    const float gBlue=InterpCurve(kGST,kPHBlue,kCurveN,tt);
    const float gRed=InterpCurve(kGST,kPHRed,kCurveN,tt);
    const float gGold=InterpCurve(kGST,kPHGold,kCurveN,tt);
    const float hgt=aEnv*kAmpGain*0.95f*gS;
    for(int i=0;i<kRibbonCount;++i){
        const RibbonDef& R=kRibbons[i];
        const float ph=R.ph;
        const int nb=std::min(6,R.nb);
        float gain;
        if(R.gainT)gain=InterpCurve(R.gainT,R.gainV,R.gainN,tt);
        else if(R.fam==0)gain=gPurple;
        else if(R.fam==7||R.fam==10)gain=gPink;
        else if(R.fam==2||R.fam==6||R.fam==9)gain=gTeal;
        else if(R.fam==1||R.fam==4||R.fam==8||R.fam==11)gain=gBlue;
        else if(R.fam==3)gain=gRed;
        else gain=gGold;
        const float alphaK=std::clamp(0.55f+0.45f*gain,0.50f,1.20f);
        const float nk=R.nk;
        const float sway=4.5f*std::sin(kTau*0.28f*time+ph*1.7f);
        RibbonFrame& F=out.ribbons[i];
        F.nb=nb;
        F.alphaK=alphaK;
        for(int k=0;k<nb;++k){
            const BumpDef& B=R.bumps[k];
            const float bp=ph+static_cast<float>(k)*1.37f+static_cast<float>(i)*0.61f;
            const float f1=0.15f+0.035f*static_cast<float>((i*3+k)%5);
            const float f2=0.075f+0.018f*static_cast<float>((i+k)%4);
            const float swell=0.5f+0.5f*std::sin(kTau*f1*time+bp*2.3f);
            const float swell2=0.5f+0.5f*std::sin(kTau*f2*time+bp*1.7f+1.1f);
            const float bdg=bands[static_cast<std::size_t>(R.band&7)];
            // 频段能量权重高于自主动画，让每个频段的鼓点/旋律起伏主导鼓包胀缩。
            float dyn=0.26f+0.24f*swell+0.14f*swell2+0.72f*bdg;
            dyn=std::clamp(dyn,0.20f,1.34f);
            if(dyn>1.10f)dyn=1.10f+0.35f*(dyn-1.10f);
            const float g1=0.22f+0.06f*static_cast<float>((i+k)%3);
            const float drift=(5.0f+3.0f*std::sin(bp*2.3f))*std::sin(kTau*g1*time+bp*1.3f);
            const float w1=0.35f+0.07f*static_cast<float>((i+2*k)%4);
            F.bc[k]=B.c+drift+sway;
            F.ba[k]=B.a*hgt*dyn*gain*(B.a>0.0f?1.0f:nk);
            F.bs[k]=B.s*(0.88f+0.12f*std::sin(kTau*w1*time+bp*2.1f));
            F.bk[k]=std::clamp(B.k+0.14f*std::sin(kTau*(0.30f+0.06f*static_cast<float>(k%3))*time+bp*2.6f),-0.58f,0.58f);
        }
        for(int k=nb;k<6;++k){F.bc[k]=0;F.ba[k]=0;F.bs[k]=1;F.bk[k]=0;}
    }
    out.camX=15.0f*std::sin(time*0.21f)+6.5f*std::sin(time*0.47f+1.0f);
    out.brightMul=kBodyMul*(0.56f+0.48f*aEnv);
    out.satK=1.02f+0.10f*(1.0f-gS);
    out.calm=1.0f-gS;
    out.ampDrive=aEnv;
    // 保持原绘制顺序，只在相邻且混合方式相同的丝带之间合并为一次实例化绘制。
    out.runs=0;
    int i=0;
    while(i<kRibbonCount){
        const bool over=kRibbons[i].over;
        int j=i;
        while(j<kRibbonCount&&kRibbons[j].over==over)++j;
        out.runStart[out.runs]=i;
        out.runCount[out.runs]=j-i;
        out.runOver[out.runs]=over?1:0;
        ++out.runs;
        i=j;
    }
    for(int n=0;n<kRibbonCount;++n)out.order[n]=n;
}

// ===================== 常量缓冲区布局（与 HLSL 一致） =====================
struct alignas(16) GlobalData {
    float res[2];float scale;float offsetX;
    float offsetY;float time;float amp;float brightMul;
    float satK;float calm;float camX;float focal;
    float zw;float zk;float zwf;float pad;
};
static_assert(sizeof(GlobalData)==64,"GlobalData layout");
struct alignas(16) RibbonDataCB {
    float vs[kMaxInstances][12][4];
    float ps[kMaxInstances][6][4];
};
static_assert(sizeof(RibbonDataCB)==(kMaxInstances*12+kMaxInstances*6)*16,"RibbonDataCB layout");
struct alignas(16) PostData {
    float thr;float dirX;float dirY;float texelX;
    float texelY;float exposure;float bloomK;float opaque;
};
static_assert(sizeof(PostData)==32,"PostData layout");

// ===================== HLSL 着色器源码 =====================
const char* kCommonHelpers=R"HLSL(
#define PI 3.14159265359
float sstep(float a,float b,float x){ float t=saturate((x-a)/(b-a)); return t*t*(3.0-2.0*t); }
float hash21(float2 p){ p=frac(p*float2(123.34,456.21)); p+=dot(p,p+45.32); return frac(p.x*p.y); }
float vnoise(float2 p){
  float2 i=floor(p),f=frac(p); f=f*f*(3.0-2.0*f);
  float a=hash21(i),b=hash21(i+float2(1.0,0.0)),c=hash21(i+float2(0.0,1.0)),d=hash21(i+float2(1.0,1.0));
  return lerp(lerp(a,b,f.x),lerp(c,d,f.x),f.y);
}
)HLSL";

const char* kBodyCB=R"HLSL(
cbuffer Global : register(b0){
  float2 uRes; float uScale; float uOffsetX;
  float uOffsetY; float uTime; float uAmp; float uBrightMul;
  float uSatK; float uCalm; float uCamX; float uFocal;
  float uZW; float uZK; float uZWF; float uPad0;
};
cbuffer RibbonData : register(b1){ float4 gVS[192]; float4 gPS[96]; };
)HLSL";

// 丝带曲线（从基线拉到波形轮廓的垂纱帆面）+ 顶点着色器
const char* kBodyVS=R"HLSL(
struct VSIn { float2 elev : TEXCOORD0; };
struct VSOut {
  float4 pos : SV_Position; float2 uv : TEXCOORD0; float vY : TEXCOORD1; float vXuc : TEXCOORD2;
  float vDepth : TEXCOORD3; float vQ : TEXCOORD4; float vZ : TEXCOORD5; nointerpolation uint iid : TEXCOORD6;
};
float bumpOne(float x,float c,float a,float s,float k){
  float d=x-c; float ss=s*(d>0.0?1.0+k:1.0-k);
  return a*exp(-0.5*d*d/max(ss*ss,1.0));
}
float silkRipple(float x,float phase,float time){
  float k1=0.0419,w1=15.708,k2=0.0785,w2=19.478;
  float fv=0.90+0.16*frac(phase*0.618);
  float kv=0.88+0.24*frac(phase*0.371);
  return 23.0*sin(x*k1*kv-time*w1*fv+phase*3.1)
       + 11.5*sin(x*k2*kv-time*w2*fv+phase*5.3+1.3);
}
float silkY(float x,float phase,float amp,float time,
            float4 bc4,float4 ba4,float4 bs4,float4 bk4,float4 bc2,float4 ba2,float4 bs2,float4 bk2,int nb){
  float y=bumpOne(x,bc4.x,ba4.x,bs4.x,bk4.x);
  if(nb>1) y+=bumpOne(x,bc4.y,ba4.y,bs4.y,bk4.y);
  if(nb>2) y+=bumpOne(x,bc4.z,ba4.z,bs4.z,bk4.z);
  if(nb>3) y+=bumpOne(x,bc4.w,ba4.w,bs4.w,bk4.w);
  if(nb>4) y+=bumpOne(x,bc2.x,ba2.x,bs2.x,bk2.x);
  if(nb>5) y+=bumpOne(x,bc2.y,ba2.y,bs2.y,bk2.y);
  float rip=silkRipple(x,phase,time)*(0.45+0.55*sqrt(clamp(amp,0.0,1.2)));
  float envR=clamp(abs(y)/34.0,0.16,1.0);
  return y+rip*envR;
}
float silkPinch(float x,float pin0,float pin1){
  return sstep(pin0,pin0+80.0,x)*sstep(pin1,pin1-80.0,x);
}
float silkTail(float x,float pin0,float pin1,float tailR,float time,float phase){
  float allowL=(250.0>=pin0)?1.0:0.0;
  float l=allowL*(1.0-sstep(pin0-90.0,pin0,x));
  float r=sstep(pin1+90.0,pin1,x);
  float wave=0.65+0.35*sin(x*0.043-time*2.6+phase*3.1);
  return tailR*(l+r)*wave*sin(x*0.052-time*3.4+phase*2.3);
}
float silkQ(float x,float yc,float qb,float qa,float time,float phase){
  float q=clamp(qb+0.34*sin(x*0.0210+time*0.52+phase*1.9)
                  +0.28*sin(x*0.0465-time*0.86+phase*3.1),-0.40,0.90)*qa;
  return yc<0.0?q*0.55:q;
}
float2 toClip(float2 v){
  float px=uOffsetX+v.x*uScale;
  float py=uOffsetY+(180.0-v.y)*uScale;
  return float2(px/uRes.x*2.0-1.0,1.0-2.0*py/uRes.y);
}
VSOut main(VSIn inp,uint iid : SV_InstanceID){
  int b=int(iid)*12;
  float4 r0=gVS[b+0],r1=gVS[b+1],r2=gVS[b+2];
  float4 bc4=gVS[b+3],ba4=gVS[b+4],bs4=gVS[b+5],bk4=gVS[b+6];
  float4 bc2=gVS[b+7],ba2=gVS[b+8],bs2=gVS[b+9],bk2=gVS[b+10];
  int nb=int(gVS[b+11].x);
  float xa=r0.x,xb=r0.y,pin0=r0.z,pin1=r0.w;
  float tailR=r1.x,qa=r1.y,qb=r1.z,z=r1.w;
  float zt=r2.x,yaw=r2.y,lean=r2.z,phase=r2.w;
  float t=inp.elev.x,v=inp.elev.y;
  float x=lerp(xa,xb,t);
  float yc=silkY(x,phase,uAmp,uTime,bc4,ba4,bs4,bk4,bc2,ba2,bs2,bk2,nb)*silkPinch(x,pin0,pin1)
          +silkTail(x,pin0,pin1,tailR,uTime,phase);
  float q=silkQ(x,yc,qb,qa,uTime,phase);
  float vr=lerp(q,1.0,v);
  float xp=x+lean*yc;
  float2 p=float2(xp,yc*vr);
  float zz=z+zt*(v-0.5)+uZW*sin(x*uZK+uTime*uZWF+phase*1.7)*(0.30+0.70*v);
  zz*=1.35;
  float cy=cos(yaw),sy=sin(yaw);
  float rx=(p.x-320.0)*cy+zz*sy;
  float rz=-(p.x-320.0)*sy+zz*cy;
  float persp=uFocal/max(uFocal+rz,140.0);
  p=float2(320.0+rx*persp,p.y*persp);
  p.x+=uCamX*(rz/160.0)*persp;
  p.y*=sstep(662.0,626.0,p.x)*sstep(-14.0,20.0,p.x);
  // 其余逐顶点属性与 UV（qx 处采样）
  float qx=x;
  float qy=silkY(qx,phase,uAmp,uTime,bc4,ba4,bs4,bk4,bc2,ba2,bs2,bk2,nb)*silkPinch(qx,pin0,pin1)
          +silkTail(qx,pin0,pin1,tailR,uTime,phase);
  float vQ=silkQ(qx,qy,qb,qa,uTime,phase);
  float vZ=1.35*(z+zt*(v-0.5)+uZW*sin(qx*uZK+uTime*uZWF+phase*1.7)*(0.30+0.70*v));
  VSOut o;
  o.pos=float4(toClip(p),0.0,1.0);
  o.uv=float2(t,v);
  o.vY=p.y;
  o.vDepth=abs(p.y);
  o.vXuc=(p.x-32.0)/576.0;
  o.vQ=vQ;
  o.vZ=vZ;
  o.iid=iid;
  return o;
}
)HLSL";

const char* kBodyPS=R"HLSL(
struct PSIn {
  float4 pos : SV_Position; float2 uv : TEXCOORD0; float vY : TEXCOORD1; float vXuc : TEXCOORD2;
  float vDepth : TEXCOORD3; float vQ : TEXCOORD4; float vZ : TEXCOORD5; nointerpolation uint iid : TEXCOORD6;
};
float4 main(PSIn i) : SV_Target{
  int b=int(i.iid)*6;
  float4 p0=gPS[b+0],p1=gPS[b+1],p2=gPS[b+2],p3=gPS[b+3];
  float3 uCol0=p0.rgb; float uAlpha=p0.a;
  float3 uCol1=p1.rgb; float uPatternN=p1.a;
  float3 uCol2=p2.rgb; float uFiber=p2.a;
  float uPhase=p3.x,uVeil=p3.y,uWh=p3.z;
  float t=i.uv.x, v=saturate(i.uv.y);
  float q=i.vQ;
  float thick=abs(1.0-q);
  float compress=saturate(1.0-thick);
  float uc=sstep(0.0,1.0,i.vXuc);
  float3 col=lerp(lerp(uCol0,uCol1,sstep(0.0,0.5,uc)),uCol2,sstep(0.5,1.0,uc));
  col=saturate(lerp(dot(col,float3(0.299,0.587,0.114)).xxx,col,uSatK));
  float fb=saturate(uFiber);
  float fz=sstep(-130.0,150.0,i.vZ);
  col=lerp(col,float3(0.52,0.66,0.92),0.07*fz);
  float depthDim=lerp(1.10,0.68,fz);
  float softEdge=sstep(0.0,0.025,v)*sstep(1.0,0.975,v);
  float vprof=0.56+0.44*pow(v,1.30);
  float distFade=0.62+0.38*exp(-i.vDepth/150.0);
  float sheen=0.86+0.14*sin(t*5.5-uTime*1.3+uPhase*2.0+1.6*sin(t*2.3-uTime*0.6+uPhase));
  float fw=t*6.2-uTime*1.05+uPhase*2.0+1.1*sin(t*2.7+uPhase*0.8);
  float fold=0.5+0.5*sin(v*11.0+2.6*sin(fw)+0.8*sin(fw*2.13+1.3));
  fold=sstep(0.50,1.05,fold);
  float foldA=fold*sstep(0.18,0.55,v)*sstep(0.985,0.90,v)*lerp(0.68,1.0,sstep(0.25,0.55,fb));
  sheen*=(1.0+0.06*foldA);
  float bigF=0.5+0.5*sin(v*6.2+2.1*sin(t*7.0-uTime*0.75+uPhase*1.9)+0.6*sin(t*15.0+uPhase*3.0));
  float bigA=sstep(0.18,0.9,v)*sstep(0.995,0.90,v)*bigF;
  bigA=bigA*bigA*(1.0-0.45*fz);
  float groove=sstep(0.42,0.92,sin(v*5.2-1.9*sin(t*6.2+uPhase*1.4-uTime*0.55)+uTime*0.35+1.0));
  groove*=sstep(0.10,0.42,v)*sstep(0.995,0.90,v)*(1.0-0.35*fz);
  float nf=max(uPatternN,20.0);
  float warp=0.55*sin(t*6.0-uTime*1.7+uPhase*2.2)+0.22*sin(t*13.0+uTime*0.9+uPhase);
  float vv=v*nf+warp;
  float fr=frac(vv);
  float micro=exp(-pow((fr-0.5)/0.17,2.0));
  float var=0.965+0.035*sin(floor(vv)*12.9898+uPhase*5.0+t*1.5);
  float texK=(0.045+0.28*fb)*(1.0-0.55*fz);
  float tex=1.0-texK+texK*(micro*var+0.15*(1.0-micro));
  float shade=lerp(0.68,1.14,sstep(0.02,0.62,v));
  float topGlow=exp(-pow((1.0-v)/0.19,2.0))*0.34;
  float rimT=exp(-pow((1.0-v)/0.036,2.0));
  float rimB=exp(-pow(v/0.036,2.0));
  float rglow=exp(-(1.0-v)*13.0)+exp(-v*13.0)*0.48;
  float rim=rimT+rimB*0.62;
  float2 bp=float2(t*4.3+0.26*sin(v*2.8+uPhase)-uTime*0.26+uPhase*1.1,
                   v*1.10+uPhase*3.7+0.36*sin(t*4.6-uTime*0.50));
  float2 dx=float2(0.035,0.0);
  float2 bpP=bp+dx, bpM=bp-dx;
  float hx=(vnoise(bpP)*0.72+vnoise(bpP*2.15+13.1)*0.22+vnoise(bpP*4.3+7.7)*0.06)
          -(vnoise(bpM)*0.72+vnoise(bpM*2.15+13.1)*0.22+vnoise(bpM*4.3+7.7)*0.06);
  float2 dy=float2(0.0,0.035);
  float2 bqP=bp+dy, bqM=bp-dy;
  float hy=(vnoise(bqP)*0.72+vnoise(bqP*2.15+13.1)*0.22+vnoise(bqP*4.3+7.7)*0.06)
          -(vnoise(bqM)*0.72+vnoise(bqM*2.15+13.1)*0.22+vnoise(bqM*4.3+7.7)*0.06);
  float3 bn=normalize(float3(-hx*38.0,-hy*27.0,1.0));
  float3 bL=normalize(float3(-0.45,0.55,0.70));
  float bdif=clamp(dot(bn,bL),0.0,1.4)/0.70;
  float bspec=pow(clamp(dot(bn,normalize(float3(-0.30,0.46,0.84))),0.0,1.0),9.0);
  float bMask=sstep(0.03,0.22,v)*sstep(0.995,0.88,v);
  float relief=lerp(1.0,clamp(0.64+0.44*bdif,0.36,1.34),bMask);
  float weave=max(micro-0.50,0.0)*bMask*sstep(0.78,1.22,bdif);
  float bHi=bspec*bMask*0.34+0.10*bMask*sstep(1.15,1.45,bdif)+0.42*weave
          +clamp(uVeil,0.0,1.0)*0.12*micro*bMask*sstep(0.70,1.15,bdif);
  float calK=1.0-0.32*saturate(uCalm);
  float whRim=0.36*rim*calK+0.05*rglow*calK;
  float whInt=0.045+0.07*fb*micro+0.11*foldA+0.10*bigA+0.10*compress+0.40*topGlow*calK+bHi;
  float3 c2=lerp(col,float3(1.0,1.0,1.0),clamp(whRim+whInt*clamp(uWh,0.0,2.0),0.0,0.74));
  float veilK=saturate(uVeil);
  float baseA=lerp(0.54,0.32*(0.88+0.70*micro),veilK);
  float a=uAlpha*softEdge*vprof*distFade*sheen*uBrightMul*tex
         *(baseA+0.68*rim*calK+0.20*rglow*calK+0.30*topGlow*calK+0.10*foldA+0.13*bigA)
         *(1.0+0.72*compress)*depthDim
         *shade*(1.0-0.26*groove)*relief*(1.0+0.22*bHi);
  return float4(c2*a,saturate(a));
}
)HLSL";

// 基线
const char* kBaseVS=R"HLSL(
struct VSIn { float2 base : TEXCOORD0; };
struct VSOut { float4 pos : SV_Position; float vU : TEXCOORD0; float vY : TEXCOORD1; };
VSOut main(VSIn inp){
  float xv=32.0+inp.base.x*576.0;
  float yv=inp.base.y*18.0;
  float px=uOffsetX+xv*uScale;
  float py=uOffsetY+(180.0-yv)*uScale;
  VSOut o;
  o.pos=float4(px/uRes.x*2.0-1.0,1.0-2.0*py/uRes.y,0.0,1.0);
  o.vU=inp.base.x; o.vY=yv;
  return o;
}
)HLSL";

const char* kBasePS=R"HLSL(
struct PSIn { float4 pos : SV_Position; float vU : TEXCOORD0; float vY : TEXCOORD1; };
float3 grad(float u){
  float3 c0=float3(0.66,0.76,1.00),c1=float3(0.90,0.95,1.00),c2=float3(0.98,0.93,0.76);
  float3 c3=float3(1.00,0.90,0.46),c4=float3(0.96,0.88,0.34);
  float3 c=lerp(c0,c1,sstep(0.0,0.26,u));
  c=lerp(c,c2,sstep(0.26,0.55,u));
  c=lerp(c,c3,sstep(0.55,0.82,u));
  c=lerp(c,c4,sstep(0.82,1.0,u));
  return c;
}
float4 main(PSIn i) : SV_Target{
  float vY=i.vY;
  float core=exp(-pow(vY/0.54,2.0));
  float halo=exp(-pow(vY/1.8,2.0))*0.050;
  float wide=exp(-pow(vY/6.0,2.0))*0.0085;
  float taper=sstep(0.0,0.055,i.vU)*sstep(1.0,0.945,i.vU);
  float env0=pow(max(sin(PI*i.vU),0.0),0.55);
  float I=(core+halo+wide)*taper*(0.48+0.52*env0)*(0.26+0.80*uAmp)*0.56;
  return float4(grad(i.vU)*I,1.0);
}
)HLSL";

// 后处理：全屏三角形 + 亮部提取 / 高斯模糊 / 降采样 / 合成
const char* kPostVS=R"HLSL(
struct VSOut { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
VSOut main(uint vid : SV_VertexID){
  float2 p=float2((vid==1)?3.0:-1.0,(vid==2)?3.0:-1.0);
  VSOut o;
  o.pos=float4(p,0.0,1.0);
  o.uv=float2(p.x*0.5+0.5,0.5-p.y*0.5);
  return o;
}
)HLSL";

const char* kPostCB=R"HLSL(
cbuffer Post : register(b0){
  float uThr; float uDirX; float uDirY; float uTexelX;
  float uTexelY; float uExposure; float uBloomK; float uOpaque;
};
)HLSL";

const char* kBrightPS=R"HLSL(
Texture2D uTex : register(t0); SamplerState uSamp : register(s0);
struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target{
  float3 c=uTex.Sample(uSamp,i.uv).rgb;
  float m=max(c.r,max(c.g,c.b));
  float k=clamp((m-uThr)/0.42,0.0,1.0);
  return float4(c*k*k*(3.0-2.0*k),1.0);
}
)HLSL";

const char* kBlurPS=R"HLSL(
Texture2D uTex : register(t0); SamplerState uSamp : register(s0);
struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target{
  float w0=0.1964825501511404,w1=0.2969069646728344,w2=0.09447039785044732,
        w3=0.010381362401148057,w4=0.0003808168970819156;
  float2 dir=float2(uDirX,uDirY);
  float3 s=uTex.Sample(uSamp,i.uv).rgb*w0;
  s+=(uTex.Sample(uSamp,i.uv+dir*1.35).rgb+uTex.Sample(uSamp,i.uv-dir*1.35).rgb)*w1;
  s+=(uTex.Sample(uSamp,i.uv+dir*2.70).rgb+uTex.Sample(uSamp,i.uv-dir*2.70).rgb)*w2;
  s+=(uTex.Sample(uSamp,i.uv+dir*4.05).rgb+uTex.Sample(uSamp,i.uv-dir*4.05).rgb)*w3;
  s+=(uTex.Sample(uSamp,i.uv+dir*5.40).rgb+uTex.Sample(uSamp,i.uv-dir*5.40).rgb)*w4;
  return float4(s,1.0);
}
)HLSL";

const char* kDownPS=R"HLSL(
Texture2D uTex : register(t0); SamplerState uSamp : register(s0);
struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target{
  float2 tx=float2(uTexelX,uTexelY);
  float3 s=uTex.Sample(uSamp,i.uv).rgb*0.25
         +uTex.Sample(uSamp,i.uv+float2(tx.x,tx.y)).rgb*0.1875
         +uTex.Sample(uSamp,i.uv+float2(-tx.x,tx.y)).rgb*0.1875
         +uTex.Sample(uSamp,i.uv+float2(tx.x,-tx.y)).rgb*0.1875
         +uTex.Sample(uSamp,i.uv+float2(-tx.x,-tx.y)).rgb*0.1875;
  return float4(s,1.0);
}
)HLSL";

const char* kCompPS=R"HLSL(
Texture2D uScene : register(t0); Texture2D uBloomA : register(t1); Texture2D uBloomB : register(t2);
SamplerState uSamp : register(s0);
struct PSIn { float4 pos : SV_Position; float2 uv : TEXCOORD0; };
float4 main(PSIn i) : SV_Target{
  float3 scn=uScene.Sample(uSamp,i.uv).rgb;
  float3 bl=uBloomA.Sample(uSamp,i.uv).rgb*0.60+uBloomB.Sample(uSamp,i.uv).rgb*0.52;
  float3 c=scn+bl*uBloomK;
  c=1.0-exp(-c*uExposure);
  if(uOpaque>0.5){
    float ny=1.0-i.uv.y;
    float3 bgTop=float3(10.0,18.0,34.0)/255.0;
    float3 bgBot=float3(5.0,10.0,23.0)/255.0;
    float3 bg=lerp(bgBot,bgTop,pow(ny,1.18));
    float2 gp=float2(i.uv.x-0.055,ny-1.03);
    bg+=float3(12.0,13.0,22.0)/255.0*exp(-dot(gp,gp)/0.052);
    c+=bg;
    float n=frac(sin(dot(i.pos.xy,float2(12.9898,78.233)))*43758.5453)-0.5;
    c+=n/255.0;
    return float4(saturate(c),1.0);
  }else{
    // 透明桌面组件：无底色，亮度即覆盖率，输出预乘颜色。
    float3 col=saturate(c);
    float a=max(col.r,max(col.g,col.b));
    return float4(col,a);
  }
}
)HLSL";

std::string BuildVertexMain(const char* body){
    std::string src=kCommonHelpers;
    src+=kBodyCB;
    src+=body;
    return src;
}
std::string BuildPixelMain(const char* body){
    std::string src=kCommonHelpers;
    src+=kBodyCB;
    src+=body;
    return src;
}

// ===================== 音频包络 =====================
} // namespace

void RibbonAudioFollower::Reset(){
    // 只清零可见包络；自适应参考保留，静音恢复/切歌后不会因参考值过低而瞬间顶格。
    amp_=0.0f;pulse_=0.0f;bands_.fill(0.0f);
}
// 包络参数（内置常量）：
// - 相对响度：FFT RMS 与 21ms 时域 RMS 相对于各自慢速参考（tau 1.4s / 0.9s）的 dB 偏差映射到 0..1，
//   再混合成 0.26+0.85*…，使常见曲目均值≈0.8、随鼓点可冲到 ~1.05、弱拍落到 ~0.7；
// - 频段：线性能量和（Σm²）相对每段慢速参考（tau 0.8s）的 dB 偏差，±10dB 映射满量程；
// - 脉冲：21ms RMS 高出慢速参考的瞬态量，12ms 起、110ms 落；
// - 静音指数衰减到 0。
void RibbonAudioFollower::Step(const std::vector<float>& left,const std::vector<float>& right,unsigned sampleRate,float seconds,float envelope){
    const float dt=std::clamp(seconds,0.0f,0.25f);
    const std::size_t count=std::min(left.size(),right.size());
    bool energy=false;
    for(std::size_t i=0;i<count;++i){
        if(left[i]>1e-5f||right[i]>1e-5f){energy=true;break;}
    }
    if(count<2||sampleRate==0||!energy){
        // 静音/无音频：指数衰减到 0。
        const float k=1.0f-std::exp(-dt/0.12f);
        amp_+=(0.0f-amp_)*k;
        pulse_+=(0.0f-pulse_)*k;
        for(auto& b:bands_)b+=(0.0f-b)*k;
        return;
    }
    const auto follow=[](float cur,float target,float tau,float d){
        return cur+(target-cur)*(1.0f-std::exp(-d/tau));
    };
    double sum=0.0;
    for(std::size_t i=1;i<count;++i){
        const double m=0.5*(static_cast<double>(left[i])+static_cast<double>(right[i]));
        sum+=m*m;
    }
    const float rms=static_cast<float>(std::sqrt(0.5*sum));
    const float db=20.0f*std::log10(rms+1e-7f);
    const float fdb=20.0f*std::log10(std::max(envelope,0.0f)+1e-6f);
    refDb_=follow(refDb_,db,1.4f,dt);
    refFastDb_=follow(refFastDb_,fdb,0.9f,dt);
    const float loudA=std::clamp(0.52f+(db-refDb_)/12.0f,0.0f,1.0f);
    const float loudF=std::clamp(0.52f+(fdb-refFastDb_)/9.0f,0.0f,1.0f);
    const float targetA=0.26f+0.85f*(0.62f*loudA+0.38f*loudF);
    amp_=follow(amp_,targetA,targetA>amp_?0.030f:0.16f,dt);
    const float pt=std::clamp((fdb-refFastDb_+1.0f)/7.0f,0.0f,1.0f);
    pulse_=follow(pulse_,pt,pt>pulse_?0.012f:0.11f,dt);
    constexpr float edges[9]={20,70,160,350,750,1600,3400,6500,12000};
    const float binHz=static_cast<float>(sampleRate)/static_cast<float>(count*2);
    for(std::size_t b=0;b<8;++b){
        std::size_t i0=static_cast<std::size_t>(std::lround(edges[b]/binHz));
        i0=std::min(i0,count-1);
        std::size_t i1=static_cast<std::size_t>(std::lround(edges[b+1]/binHz));
        i1=std::max(i1,i0+1);
        i1=std::min(i1,count);
        double e=0.0;
        for(std::size_t i=i0;i<i1;++i){
            const double m=0.5*(static_cast<double>(left[i])+static_cast<double>(right[i]));
            e+=m*m;
        }
        const float bdb=10.0f*std::log10(static_cast<float>(e)+1e-9f);
        refBandDb_[b]=follow(refBandDb_[b],bdb,0.8f,dt);
        const float target=std::clamp(0.42f+(bdb-refBandDb_[b])/20.0f,0.0f,1.0f);
        bands_[b]=follow(bands_[b],target,target>bands_[b]?0.025f:0.17f,dt);
    }
}

// ===================== D3D11 渲染器 =====================
struct RibbonRenderer::Impl {
    bool ready=false;
    std::string error;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> context;
    ComPtr<ID3D11VertexShader> bodyVS,baseVS,fullVS;
    ComPtr<ID3D11PixelShader> bodyPS,basePS,brightPS,blurPS,downPS,compPS;
    ComPtr<ID3D11InputLayout> layout;
    ComPtr<ID3D11Buffer> bodyVB,bodyIB,baseVB,baseIB,globalCB,ribbonCB,postCB;
    ComPtr<ID3D11BlendState> addBS,overBS;
    ComPtr<ID3D11RasterizerState> raster;
    ComPtr<ID3D11DepthStencilState> depthOff;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11Texture2D> sceneTex,bloomATex,tmpATex,bloomBTex,tmpBTex,outTex,stagingTex;
    ComPtr<ID3D11RenderTargetView> sceneRTV,bloomARTV,tmpARTV,bloomBRTV,tmpBRTV,outRTV;
    ComPtr<ID3D11ShaderResourceView> sceneSRV,bloomASRV,tmpASRV,bloomBSRV,tmpBSRV;
    unsigned curW=0,curH=0,halfW=0,halfH=0,quartW=0,quartH=0;
    SceneFrame scene;

    void ReleaseAll(){
        ready=false;
        bodyVB.Reset();bodyIB.Reset();baseVB.Reset();baseIB.Reset();globalCB.Reset();ribbonCB.Reset();postCB.Reset();
        addBS.Reset();overBS.Reset();raster.Reset();depthOff.Reset();sampler.Reset();layout.Reset();
        bodyVS.Reset();baseVS.Reset();fullVS.Reset();bodyPS.Reset();basePS.Reset();brightPS.Reset();
        blurPS.Reset();downPS.Reset();compPS.Reset();
        ReleaseTargets();
        context.Reset();device.Reset();
    }
    void ReleaseTargets(){
        sceneRTV.Reset();bloomARTV.Reset();tmpARTV.Reset();bloomBRTV.Reset();tmpBRTV.Reset();outRTV.Reset();
        sceneSRV.Reset();bloomASRV.Reset();tmpASRV.Reset();bloomBSRV.Reset();tmpBSRV.Reset();
        sceneTex.Reset();bloomATex.Reset();tmpATex.Reset();bloomBTex.Reset();tmpBTex.Reset();outTex.Reset();stagingTex.Reset();
        curW=curH=halfW=halfH=quartW=quartH=0;
    }
    bool Compile(const char* src,const char* entry,const char* target,ComPtr<ID3DBlob>& blob){
        ComPtr<ID3DBlob> errs;
        const HRESULT hr=D3DCompile(src,std::strlen(src),"ribbon.hlsl",nullptr,nullptr,entry,target,
            D3DCOMPILE_OPTIMIZATION_LEVEL3|D3DCOMPILE_ENABLE_STRICTNESS,0,blob.GetAddressOf(),errs.GetAddressOf());
        if(FAILED(hr)){
            error=std::string("shader ")+entry+" failed";
            if(errs)error+=": "+std::string(static_cast<const char*>(errs->GetBufferPointer()),errs->GetBufferSize());
            return false;
        }
        return true;
    }
    template<typename T>
    bool MakeShader(const char* src,const char* entry,const char* target,ComPtr<T>& out){
        ComPtr<ID3DBlob> blob;
        if(!Compile(src,entry,target,blob))return false;
        HRESULT hr;
        if constexpr(std::is_same_v<T,ID3D11VertexShader>)
            hr=device->CreateVertexShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,out.GetAddressOf());
        else
            hr=device->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,out.GetAddressOf());
        if(FAILED(hr)){error=std::string("CreateShader ")+entry;return false;}
        return true;
    }
    template<typename T>
    static bool MakeCB(ID3D11Device* dev,ComPtr<ID3D11Buffer>& out){
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=sizeof(T);d.Usage=D3D11_USAGE_DYNAMIC;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        return SUCCEEDED(dev->CreateBuffer(&d,nullptr,out.GetAddressOf()));
    }
    bool Ensure(){
        if(ready)return true;
        error.clear();
        D3D_FEATURE_LEVEL levels[]={D3D_FEATURE_LEVEL_11_1,D3D_FEATURE_LEVEL_11_0,D3D_FEATURE_LEVEL_10_1,D3D_FEATURE_LEVEL_10_0};
        D3D_FEATURE_LEVEL got{};
        const UINT flags=D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        HRESULT hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,flags,levels,4,D3D11_SDK_VERSION,device.GetAddressOf(),&got,context.GetAddressOf());
        if(FAILED(hr))hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,flags,levels+1,3,D3D11_SDK_VERSION,device.GetAddressOf(),&got,context.GetAddressOf());
        if(FAILED(hr))hr=D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,flags,levels,4,D3D11_SDK_VERSION,device.GetAddressOf(),&got,context.GetAddressOf());
        if(FAILED(hr)){error="D3D11CreateDevice failed";return false;}
        const std::string bodyVSSrc=BuildVertexMain(kBodyVS);
        const std::string baseVSSrc=BuildVertexMain(kBaseVS);
        const std::string bodyPSSrc=BuildPixelMain(kBodyPS);
        const std::string basePSSrc=BuildPixelMain(kBasePS);
        ComPtr<ID3DBlob> bodyVSBlob;
        if(!Compile(bodyVSSrc.c_str(),"main","vs_5_0",bodyVSBlob)){ReleaseAll();return false;}
        if(FAILED(device->CreateVertexShader(bodyVSBlob->GetBufferPointer(),bodyVSBlob->GetBufferSize(),nullptr,bodyVS.GetAddressOf())))
            {error="CreateVertexShader body";ReleaseAll();return false;}
        if(!MakeShader(baseVSSrc.c_str(),"main","vs_5_0",baseVS)){ReleaseAll();return false;}
        if(!MakeShader(bodyPSSrc.c_str(),"main","ps_5_0",bodyPS)){ReleaseAll();return false;}
        if(!MakeShader(basePSSrc.c_str(),"main","ps_5_0",basePS)){ReleaseAll();return false;}
        if(!MakeShader(kPostVS,"main","vs_5_0",fullVS)){ReleaseAll();return false;}
        std::string pSrc;
        pSrc=std::string("#define PI 3.14159265359\n")+kPostCB+kBrightPS;
        if(!MakeShader(pSrc.c_str(),"main","ps_5_0",brightPS)){ReleaseAll();return false;}
        pSrc=std::string(kPostCB)+kBlurPS;
        if(!MakeShader(pSrc.c_str(),"main","ps_5_0",blurPS)){ReleaseAll();return false;}
        pSrc=std::string(kPostCB)+kDownPS;
        if(!MakeShader(pSrc.c_str(),"main","ps_5_0",downPS)){ReleaseAll();return false;}
        pSrc=std::string(kPostCB)+kCompPS;
        if(!MakeShader(pSrc.c_str(),"main","ps_5_0",compPS)){ReleaseAll();return false;}
        const D3D11_INPUT_ELEMENT_DESC elem{"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
        if(FAILED(device->CreateInputLayout(&elem,1,bodyVSBlob->GetBufferPointer(),bodyVSBlob->GetBufferSize(),layout.GetAddressOf())))
            {error="CreateInputLayout";ReleaseAll();return false;}
        {
            std::vector<float> verts(static_cast<std::size_t>(kSegments+1)*4);
            for(int i=0;i<=kSegments;++i){
                const float t=static_cast<float>(i)/static_cast<float>(kSegments);
                const std::size_t o=static_cast<std::size_t>(i)*4;
                verts[o+0]=t;verts[o+1]=0.0f;verts[o+2]=t;verts[o+3]=1.0f;
            }
            std::vector<std::uint16_t> idx(static_cast<std::size_t>(kSegments)*6);
            for(int i=0;i<kSegments;++i){
                const std::uint16_t a=static_cast<std::uint16_t>(i*2),b=static_cast<std::uint16_t>(a+1),
                    c=static_cast<std::uint16_t>(a+2),d=static_cast<std::uint16_t>(a+3);
                const std::size_t o=static_cast<std::size_t>(i)*6;
                idx[o+0]=a;idx[o+1]=b;idx[o+2]=c;idx[o+3]=b;idx[o+4]=d;idx[o+5]=c;
            }
            D3D11_BUFFER_DESC vd{};vd.ByteWidth=static_cast<UINT>(verts.size()*sizeof(float));vd.Usage=D3D11_USAGE_IMMUTABLE;vd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA vinit{};vinit.pSysMem=verts.data();
            if(FAILED(device->CreateBuffer(&vd,&vinit,bodyVB.GetAddressOf()))){error="bodyVB";ReleaseAll();return false;}
            D3D11_BUFFER_DESC id{};id.ByteWidth=static_cast<UINT>(idx.size()*sizeof(std::uint16_t));id.Usage=D3D11_USAGE_IMMUTABLE;id.BindFlags=D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA iinit{};iinit.pSysMem=idx.data();
            if(FAILED(device->CreateBuffer(&id,&iinit,bodyIB.GetAddressOf()))){error="bodyIB";ReleaseAll();return false;}
        }
        {
            constexpr float baseVerts[8]={0,-1, 0,1, 1,-1, 1,1};
            constexpr std::uint16_t baseIdx[6]={0,1,2, 1,3,2};
            D3D11_BUFFER_DESC vd{};vd.ByteWidth=static_cast<UINT>(sizeof(baseVerts));vd.Usage=D3D11_USAGE_IMMUTABLE;vd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
            D3D11_SUBRESOURCE_DATA vinit{};vinit.pSysMem=baseVerts;
            if(FAILED(device->CreateBuffer(&vd,&vinit,baseVB.GetAddressOf()))){error="baseVB";ReleaseAll();return false;}
            D3D11_BUFFER_DESC id{};id.ByteWidth=static_cast<UINT>(sizeof(baseIdx));id.Usage=D3D11_USAGE_IMMUTABLE;id.BindFlags=D3D11_BIND_INDEX_BUFFER;
            D3D11_SUBRESOURCE_DATA iinit{};iinit.pSysMem=baseIdx;
            if(FAILED(device->CreateBuffer(&id,&iinit,baseIB.GetAddressOf()))){error="baseIB";ReleaseAll();return false;}
        }
        if(!MakeCB<GlobalData>(device.Get(),globalCB)||!MakeCB<RibbonDataCB>(device.Get(),ribbonCB)||!MakeCB<PostData>(device.Get(),postCB))
            {error="constant buffer";ReleaseAll();return false;}
        {
            D3D11_BLEND_DESC bd{};
            bd.RenderTarget[0].BlendEnable=TRUE;
            bd.RenderTarget[0].SrcBlend=D3D11_BLEND_ONE;bd.RenderTarget[0].DestBlend=D3D11_BLEND_ONE;bd.RenderTarget[0].BlendOp=D3D11_BLEND_OP_ADD;
            bd.RenderTarget[0].SrcBlendAlpha=D3D11_BLEND_ONE;bd.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_ONE;bd.RenderTarget[0].BlendOpAlpha=D3D11_BLEND_OP_ADD;
            bd.RenderTarget[0].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
            if(FAILED(device->CreateBlendState(&bd,addBS.GetAddressOf()))){error="addBS";ReleaseAll();return false;}
            bd.RenderTarget[0].DestBlend=D3D11_BLEND_INV_SRC_ALPHA;
            bd.RenderTarget[0].DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
            if(FAILED(device->CreateBlendState(&bd,overBS.GetAddressOf()))){error="overBS";ReleaseAll();return false;}
        }
        {
            D3D11_RASTERIZER_DESC rd{};
            rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=FALSE;
            if(FAILED(device->CreateRasterizerState(&rd,raster.GetAddressOf()))){error="raster";ReleaseAll();return false;}
            D3D11_DEPTH_STENCIL_DESC dd{};
            dd.DepthEnable=FALSE;dd.StencilEnable=FALSE;
            if(FAILED(device->CreateDepthStencilState(&dd,depthOff.GetAddressOf()))){error="depth";ReleaseAll();return false;}
            D3D11_SAMPLER_DESC sd{};
            sd.Filter=D3D11_FILTER_MIN_MAG_MIP_LINEAR;
            sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
            sd.MaxLOD=D3D11_FLOAT32_MAX;
            if(FAILED(device->CreateSamplerState(&sd,sampler.GetAddressOf()))){error="sampler";ReleaseAll();return false;}
        }
        ready=true;
        return true;
    }
    bool MakeColorTarget(unsigned w,unsigned h,ComPtr<ID3D11Texture2D>& tex,ComPtr<ID3D11RenderTargetView>& rtv,ComPtr<ID3D11ShaderResourceView>& srv){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;d.SampleDesc.Count=1;
        d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(device->CreateTexture2D(&d,nullptr,tex.GetAddressOf())))return false;
        if(FAILED(device->CreateRenderTargetView(tex.Get(),nullptr,rtv.GetAddressOf())))return false;
        if(FAILED(device->CreateShaderResourceView(tex.Get(),nullptr,srv.GetAddressOf())))return false;
        return true;
    }
    bool CreateTargets(unsigned w,unsigned h){
        ReleaseTargets();
        curW=w;curH=h;
        halfW=std::max(1u,w/2);halfH=std::max(1u,h/2);
        quartW=std::max(1u,w/4);quartH=std::max(1u,h/4);
        bool ok=true;
        ok=ok&&MakeColorTarget(w,h,sceneTex,sceneRTV,sceneSRV);
        ok=ok&&MakeColorTarget(halfW,halfH,bloomATex,bloomARTV,bloomASRV);
        ok=ok&&MakeColorTarget(halfW,halfH,tmpATex,tmpARTV,tmpASRV);
        ok=ok&&MakeColorTarget(quartW,quartH,bloomBTex,bloomBRTV,bloomBSRV);
        ok=ok&&MakeColorTarget(quartW,quartH,tmpBTex,tmpBRTV,tmpBSRV);
        if(ok){
            D3D11_TEXTURE2D_DESC d{};
            d.Width=w;d.Height=h;d.MipLevels=1;d.ArraySize=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;d.SampleDesc.Count=1;
            d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_RENDER_TARGET;
            ok=SUCCEEDED(device->CreateTexture2D(&d,nullptr,outTex.GetAddressOf()));
            if(ok)ok=SUCCEEDED(device->CreateRenderTargetView(outTex.Get(),nullptr,outRTV.GetAddressOf()));
            if(ok){
                D3D11_TEXTURE2D_DESC s{};
                s.Width=w;s.Height=h;s.MipLevels=1;s.ArraySize=1;s.Format=DXGI_FORMAT_B8G8R8A8_UNORM;s.SampleDesc.Count=1;
                s.Usage=D3D11_USAGE_STAGING;s.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                ok=SUCCEEDED(device->CreateTexture2D(&s,nullptr,stagingTex.GetAddressOf()));
            }
        }
        if(!ok){error="create render targets";ReleaseTargets();}
        return ok;
    }
    template<typename T>
    bool WriteCB(ID3D11Buffer* buffer,const T& value){
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(context->Map(buffer,0,D3D11_MAP_WRITE_DISCARD,0,&mapped)))return false;
        std::memcpy(mapped.pData,&value,sizeof(T));
        context->Unmap(buffer,0);
        return true;
    }
    void FillRibbonCB(const RibbonState& st,int runStart,int runCount,RibbonDataCB& cb)const{
        std::memset(&cb,0,sizeof(cb));
        for(int s=0;s<runCount;++s){
            const int i=runStart+s;
            const RibbonDef& R=kRibbons[i];
            const RibbonFrame& F=scene.ribbons[i];
            const FamilyDef& Fam=kFamilies[R.fam];
            const float drift=7.0f*std::sin(kTau*0.055f*st.time+R.ph*1.3f);
            float c0[3],c1[3],c2[3];
            HsvToRgb(Fam.h0+drift,Fam.s,Fam.v,c0);
            HsvToRgb(Fam.h1+drift,Fam.s,Fam.v,c1);
            HsvToRgb(Fam.h2+drift,Fam.s,Fam.v,c2);
            const float lean=0.28f*std::sin(R.ph*1.7f+st.time*0.23f);
            const float uAlpha=Fam.alpha*R.alpha*1.0f*F.alphaK*kBodyMul*0.62f*(1.20f-0.30f*Fam.fib)*R.op;
            float* vs=&cb.vs[s][0][0];
            vs[0]=8.0f;vs[1]=652.0f;vs[2]=R.pin0;vs[3]=R.pin1;
            vs[4]=R.tailR;vs[5]=R.qa;vs[6]=R.qb;vs[7]=R.z;
            vs[8]=R.zt;vs[9]=R.yaw;vs[10]=lean;vs[11]=R.ph;
            for(int k=0;k<4;++k){vs[12+k]=F.bc[k];vs[16+k]=F.ba[k];vs[20+k]=F.bs[k];vs[24+k]=F.bk[k];}
            for(int k=0;k<2;++k){vs[28+k]=F.bc[4+k];vs[32+k]=F.ba[4+k];vs[36+k]=F.bs[4+k];vs[40+k]=F.bk[4+k];}
            vs[44]=static_cast<float>(F.nb);vs[45]=0;vs[46]=0;vs[47]=0;
            float* ps=&cb.ps[s][0][0];
            ps[0]=c0[0];ps[1]=c0[1];ps[2]=c0[2];ps[3]=uAlpha;
            ps[4]=c1[0];ps[5]=c1[1];ps[6]=c1[2];ps[7]=kStrands;
            ps[8]=c2[0];ps[9]=c2[1];ps[10]=c2[2];ps[11]=Fam.fib;
            ps[12]=R.ph;ps[13]=R.veil;ps[14]=R.wh;ps[15]=0.0f;
        }
    }
    bool Render(unsigned width,unsigned height,const RibbonState& state,bool opaque,WidgetBitmap& out){
        unsigned rw=std::max(8u,width),rh=std::max(8u,height);
        constexpr unsigned kMaxDim=1600;
        if(rw>kMaxDim||rh>kMaxDim){
            const float f=static_cast<float>(kMaxDim)/static_cast<float>(std::max(rw,rh));
            rw=std::max(8u,static_cast<unsigned>(std::lround(static_cast<float>(rw)*f)));
            rh=std::max(8u,static_cast<unsigned>(std::lround(static_cast<float>(rh)*f)));
        }
        if(!Ensure())return false;
        if(rw!=curW||rh!=curH){if(!CreateTargets(rw,rh))return false;}
        Modulate(state.time,state.amp,state.bands,state.pulse,scene);
        const float fw=static_cast<float>(rw),fh=static_cast<float>(rh);
        const float scale=std::min(fw/kVirtualW,fh/kVirtualH);
        const float offX=(fw-kVirtualW*scale)*0.5f;
        const float offY=(fh-kVirtualH*scale)*0.5f;
        GlobalData gd{};
        gd.res[0]=fw;gd.res[1]=fh;gd.scale=scale;gd.offsetX=offX;gd.offsetY=offY;
        gd.time=state.time;gd.amp=scene.ampDrive;gd.brightMul=scene.brightMul;
        gd.satK=scene.satK;gd.calm=scene.calm;gd.camX=scene.camX;gd.focal=kFocal;
        gd.zw=kDepthWrap;gd.zk=kDepthK;gd.zwf=kDepthFreq;gd.pad=0.0f;
        if(!WriteCB(globalCB.Get(),gd)){error="map global";return false;}

        ID3D11DeviceContext* ctx=context.Get();
        const float clear[4]={0,0,0,0};
        ctx->ClearRenderTargetView(sceneRTV.Get(),clear);
        D3D11_VIEWPORT vp{0,0,fw,fh,0.0f,1.0f};
        ctx->RSSetViewports(1,&vp);
        ctx->RSSetState(raster.Get());
        ctx->OMSetDepthStencilState(depthOff.Get(),0);
        ctx->OMSetRenderTargets(1,sceneRTV.GetAddressOf(),nullptr);
        ctx->IASetInputLayout(layout.Get());
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(bodyVS.Get(),nullptr,0);
        ctx->PSSetShader(bodyPS.Get(),nullptr,0);
        const UINT stride=sizeof(float)*2,offset=0;
        ID3D11Buffer* vb=bodyVB.Get();
        ctx->IASetVertexBuffers(0,1,&vb,&stride,&offset);
        ctx->IASetIndexBuffer(bodyIB.Get(),DXGI_FORMAT_R16_UINT,0);
        ID3D11Buffer* cbs[2]={globalCB.Get(),ribbonCB.Get()};
        ctx->VSSetConstantBuffers(0,2,cbs);
        ctx->PSSetConstantBuffers(0,2,cbs);
        for(int r=0;r<scene.runs;++r){
            RibbonDataCB cb;
            FillRibbonCB(state,scene.runStart[r],scene.runCount[r],cb);
            if(!WriteCB(ribbonCB.Get(),cb)){error="map ribbon";return false;}
            const float blendFactor[4]={0,0,0,0};
            ctx->OMSetBlendState(scene.runOver[r]?overBS.Get():addBS.Get(),blendFactor,0xffffffffu);
            ctx->DrawIndexedInstanced(static_cast<UINT>(kSegments*6),static_cast<UINT>(scene.runCount[r]),0,0,0);
        }
        // 基线
        {
            const float blendFactor[4]={0,0,0,0};
            ctx->OMSetBlendState(addBS.Get(),blendFactor,0xffffffffu);
            ctx->VSSetShader(baseVS.Get(),nullptr,0);
            ctx->PSSetShader(basePS.Get(),nullptr,0);
            ID3D11Buffer* bvb=baseVB.Get();
            const UINT bstride=sizeof(float)*2,boffset=0;
            ctx->IASetVertexBuffers(0,1,&bvb,&bstride,&boffset);
            ctx->IASetIndexBuffer(baseIB.Get(),DXGI_FORMAT_R16_UINT,0);
            ctx->DrawIndexed(6,0,0);
        }
        // 后处理：每个 pass 前先解绑目标、绑定输入、结束后清空 SRV，避免同资源 SRV/RTV 冲突被运行时自动解绑。
        ID3D11RenderTargetView* noRt=nullptr;
        ctx->OMSetRenderTargets(1,&noRt,nullptr);
        ctx->OMSetBlendState(nullptr,nullptr,0xffffffffu);
        ctx->VSSetShader(fullVS.Get(),nullptr,0);
        ctx->IASetInputLayout(nullptr);
        ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
        ID3D11Buffer* postB=postCB.Get();
        ctx->PSSetConstantBuffers(0,1,&postB);
        const auto renderPass=[&](ID3D11PixelShader* ps,ID3D11ShaderResourceView* const* srvs,UINT nSrv,
                                  ID3D11RenderTargetView* rtv,unsigned w,unsigned h){
            ID3D11RenderTargetView* none[1]={nullptr};
            ctx->OMSetRenderTargets(1,none,nullptr);
            if(nSrv>0)ctx->PSSetShaderResources(0,nSrv,srvs);
            D3D11_VIEWPORT v{0,0,static_cast<float>(w),static_cast<float>(h),0.0f,1.0f};
            ctx->RSSetViewports(1,&v);
            ctx->OMSetRenderTargets(1,&rtv,nullptr);
            ctx->PSSetShader(ps,nullptr,0);
            ctx->Draw(3,0);
            if(nSrv>0){
                ID3D11ShaderResourceView* noneSrv[3]={nullptr,nullptr,nullptr};
                ctx->PSSetShaderResources(0,nSrv,noneSrv);
            }
        };
        // bright: scene → bloomA(half)
        {
            PostData pd{};pd.thr=0.30f;
            if(!WriteCB(postCB.Get(),pd)){error="map post";return false;}
            ID3D11ShaderResourceView* s[1]={sceneSRV.Get()};
            renderPass(brightPS.Get(),s,1,bloomARTV.Get(),halfW,halfH);
        }
        const auto blurPass=[&](ID3D11ShaderResourceView* src,ID3D11RenderTargetView* dst,float dx,float dy,unsigned w,unsigned h){
            PostData pd{};pd.dirX=dx/static_cast<float>(w);pd.dirY=dy/static_cast<float>(h);
            if(!WriteCB(postCB.Get(),pd))return;
            ID3D11ShaderResourceView* s[1]={src};
            renderPass(blurPS.Get(),s,1,dst,w,h);
        };
        // blur H/V on bloomA
        blurPass(bloomASRV.Get(),tmpARTV.Get(),1,0,halfW,halfH);
        blurPass(tmpASRV.Get(),bloomARTV.Get(),0,1,halfW,halfH);
        // down: bloomA → bloomB(quarter)
        {
            PostData pd{};pd.texelX=1.0f/static_cast<float>(halfW);pd.texelY=1.0f/static_cast<float>(halfH);
            if(!WriteCB(postCB.Get(),pd)){error="map post";return false;}
            ID3D11ShaderResourceView* s[1]={bloomASRV.Get()};
            renderPass(downPS.Get(),s,1,bloomBRTV.Get(),quartW,quartH);
        }
        blurPass(bloomBSRV.Get(),tmpBRTV.Get(),1,0,quartW,quartH);
        blurPass(tmpBSRV.Get(),bloomBRTV.Get(),0,1,quartW,quartH);
        blurPass(bloomBSRV.Get(),tmpBRTV.Get(),1,0,quartW,quartH);
        blurPass(tmpBSRV.Get(),bloomBRTV.Get(),0,1,quartW,quartH);
        // comp
        {
            PostData pd{};pd.exposure=kExposure;pd.bloomK=kBloom;pd.opaque=opaque?1.0f:0.0f;
            if(!WriteCB(postCB.Get(),pd)){error="map post";return false;}
            ID3D11ShaderResourceView* s[3]={sceneSRV.Get(),bloomASRV.Get(),bloomBSRV.Get()};
            renderPass(compPS.Get(),s,3,outRTV.Get(),rw,rh);
        }
        {
            ID3D11ShaderResourceView* nullViews[3]={nullptr,nullptr,nullptr};
            ctx->PSSetShaderResources(0,3,nullViews);
        }
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->IASetVertexBuffers(0,0,nullptr,nullptr,nullptr);
        ctx->IASetIndexBuffer(nullptr,DXGI_FORMAT_UNKNOWN,0);
        ctx->CopyResource(stagingTex.Get(),outTex.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        if(FAILED(ctx->Map(stagingTex.Get(),0,D3D11_MAP_READ,0,&mapped))){
            error="map staging";
            ReleaseAll();
            return false;
        }
        out.width=rw;out.height=rh;out.pixels.resize(static_cast<std::size_t>(rw)*rh);
        const unsigned char* src=static_cast<const unsigned char*>(mapped.pData);
        for(unsigned y=0;y<rh;++y){
            std::memcpy(out.pixels.data()+static_cast<std::size_t>(y)*rw,src+static_cast<std::size_t>(y)*mapped.RowPitch,
                        static_cast<std::size_t>(rw)*4);
        }
        ctx->Unmap(stagingTex.Get(),0);
        return true;
    }
};

RibbonRenderer::RibbonRenderer():impl_(std::make_unique<Impl>()){}
RibbonRenderer::~RibbonRenderer()=default;
bool RibbonRenderer::Render(unsigned width,unsigned height,const RibbonState& state,bool opaque,WidgetBitmap& out){
    return impl_->Render(width,height,state,opaque,out);
}
void RibbonRenderer::Reset(){impl_->ReleaseAll();}
bool RibbonRenderer::Ready()const{return impl_->ready;}
const std::string& RibbonRenderer::LastError()const{return impl_->error;}

} // namespace lume::platform::windows
