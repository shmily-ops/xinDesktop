// Source used to generate dock_genie_shaders.h. Run generate-genie-shaders.ps1 after edits.
cbuffer Scene : register(b0) {
    float4 windowRect, iconRect;
    float2 canvasSize;
    float progress, edge;
    float zoom;
};
struct Vertex { float4 pos : SV_POSITION; float2 uv : TEXCOORD; };
float ease(float t) { t=saturate(t); return t*t*(3-2*t); }
Vertex vs(uint id : SV_VertexID) {
    float row=(id/2)/96.0;
    float column=id%2;
    bool side=edge>=2;
    float2 uv=side ? float2(row,column) : float2(column,row);
    float2 source=windowRect.xy+uv*windowRect.zw;
    float2 target=iconRect.xy+uv*iconRect.zw;
    float2 xy=lerp(source,target,ease(progress));
    if (zoom<.5) {
        // Measure depth from the far edge of the window toward the icon.
        // Each border follows a smooth shoulder, a bend, and a narrow neck.
        bool reverse=edge==1 || edge==2;
        float depth=reverse ? 1-row : row;
        float gather=ease(progress/.52);
        float feed=ease((progress-.20)/.80);
        float along=lerp(depth,1,feed);
        float neck=smoothstep(.13,.93,along);
        neck=neck*neck*(3-2*neck);
        float crossMix=gather*neck;
        if (side) xy.y=lerp(source.y,target.y,crossMix);
        else xy.x=lerp(source.x,target.x,crossMix);

        float start=side ? windowRect.x : windowRect.y;
        float finish=side ? iconRect.x : iconRect.y;
        float extent=side ? windowRect.z : windowRect.w;
        float iconExtent=side ? iconRect.z : iconRect.w;
        float farEdge=reverse ? start+extent : start;
        float lip=reverse ? start : start+extent;
        float targetFar=reverse ? finish+iconExtent : finish;
        float targetLip=reverse ? finish : finish+iconExtent;
        // A deeply overlapping window can extend beyond the icon. Keep its
        // sections in order even when the mouth travels back into the window.
        float travel=(targetLip-lip)*(reverse ? -1 : 1);
        float reach=lerp(feed,ease(progress/.64),saturate(1+travel/max(extent,1)));
        float axial=lerp(lerp(farEdge,targetFar,feed),lerp(lip,targetLip,reach),depth);
        if (side) xy.x=axial; else xy.y=axial;
    }
    Vertex v;
    v.pos=float4(xy/canvasSize*float2(2,-2)+float2(-1,1),0,1);
    v.uv=uv;
    return v;
}
Texture2D picture : register(t0);
SamplerState linearClamp : register(s0);
float4 ps(Vertex v) : SV_TARGET {
    float2 size=lerp(windowRect.zw,iconRect.zw,ease(progress));
    float radius=min(8.0,min(size.x,size.y)*.15);
    float2 q=abs((v.uv-.5)*size)-size*.5+radius;
    float mask=saturate(.5-(length(max(q,0))+min(max(q.x,q.y),0)-radius));
    if (zoom<.5) mask*=1-ease((progress-.86)/.14);
    return float4(picture.Sample(linearClamp,v.uv).rgb*mask,mask);
}
