#pragma once
// Independently authored, minimal SM5 shader. The input is straight-alpha
// RGBA; output is premultiplied. The private experiment does NOT establish
// that Bethesda's actual target has this alpha convention.
namespace PreviewCompositeShader {
inline constexpr char Source[]=R"hlsl(
Texture2D<float4> outgoingTex : register(t0);
Texture2D<float4> incomingTex : register(t1);
SamplerState linearClamp : register(s0);
cbuffer Transition : register(b0) { float4 outgoingLayer; float4 incomingLayer; };
struct Vertex { float4 position : SV_POSITION; float2 uv : TEXCOORD0; };
Vertex VSMain(uint id : SV_VertexID) {
    Vertex v;
    v.uv=float2((id << 1) & 2, id & 2);
    v.position=float4(v.uv.x*2-1,1-v.uv.y*2,0,1);
    return v;
}
float2 sourceUV(float2 uv,float4 layer) {
    return (uv-float2(.5,.5)-layer.xy)/max(layer.z,.01)+float2(.5,.5);
}
float4 weighted(float4 rgba,float2 uv,float weight) {
    if(any(uv<0) || any(uv>1)) return float4(0,0,0,0);
    rgba.rgb*=rgba.a;
    return rgba*saturate(weight);
}
float4 PSMain(Vertex v) : SV_TARGET {
    float2 a=sourceUV(v.uv,outgoingLayer),b=sourceUV(v.uv,incomingLayer);
    return weighted(outgoingTex.SampleLevel(linearClamp,a,0),a,outgoingLayer.w)
        +weighted(incomingTex.SampleLevel(linearClamp,b,0),b,incomingLayer.w);
}
)hlsl";
}
