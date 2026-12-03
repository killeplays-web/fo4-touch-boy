#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace PreviewMotion {
    inline bool Fresh(std::uint32_t now,std::uint32_t submitted) noexcept {return now-submitted<=150u;}
    inline bool RepeatNativeSwipe(bool continuous,bool slideEnabled,bool follow) noexcept {
        return continuous && !(slideEnabled && follow);
    }
    inline float SlideX(float base,float fraction) noexcept {
        if(!std::isfinite(base)||!std::isfinite(fraction)||fraction==0) return base;
        const float target=base+std::clamp(fraction,-.24f,.24f);
        // Never snap an engine baseline inward merely because it is near an edge.
        return std::clamp(target,std::min(base,.05f),std::max(base,.95f));
    }
    // Scale is a visual recession, not opacity. Keep a nonzero native scale.
    inline float SlideScale(float recede) noexcept {
        if(!std::isfinite(recede)) return 1.f;
        const float t=std::clamp(recede,0.f,1.f);
        return 1.f-.62f*t;
    }
    struct Delta {float x{},y{};};
    // Aggregate relative displacement, not a synthetic absolute mouse position.
    // Bound each dispatch so a delayed batch cannot spin the preview wildly.
    class Batch {
        Delta pending{};
    public:
        void Clear() noexcept {pending={};}
        void Add(float x,float y) noexcept {
            if(!std::isfinite(x)||!std::isfinite(y)) return;
            pending.x=std::clamp(pending.x+x,-120.0f,120.0f);
            pending.y=std::clamp(pending.y+y,-120.0f,120.0f);
        }
        Delta Take() noexcept {auto d=pending;Clear();return d;}
    };
    struct PinchDelta {float x{},y{},logScale{};};
    class PinchBatch {
        PinchDelta pending{};
    public:
        void Add(float x,float y,float logScale) noexcept {
            if(!std::isfinite(x)||!std::isfinite(y)||!std::isfinite(logScale)) return;
            pending.x=std::clamp(pending.x+x,-0.5f,0.5f);
            pending.y=std::clamp(pending.y+y,-0.5f,0.5f);
            pending.logScale=std::clamp(pending.logScale+logScale,-0.7f,0.7f);
        }
        PinchDelta Take() noexcept {auto d=pending;pending={};return d;}
    };
}
