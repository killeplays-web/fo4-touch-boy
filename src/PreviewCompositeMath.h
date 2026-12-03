#pragma once
#include <algorithm>
#include <cmath>

namespace PreviewCompositeMath {
    // Exactly two float4 registers, matching the shader constant buffer.
    struct Layer {float x,y,scale,weight;};
    struct alignas(16) Params {Layer outgoing,incoming;};
    static_assert(sizeof(Layer)==16 && sizeof(Params)==32);
    inline Params Transition(float direction,float progress) noexcept {
        if(!std::isfinite(progress)) progress=0.f;
        const float t=std::clamp(progress,0.f,1.f);
        const float q=t*t*(3.f-2.f*t);
        const float dir=direction<0.f?-1.f:1.f;
        return {{-dir*.24f*q,0.f,1.f-.62f*q,1.f-q},
                {dir*.24f*(1.f-q),0.f,.38f+.62f*q,q}};
    }
}
