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
    // Scale-only disappearance. Never submit a zero/negative scale.
    inline constexpr float kMinSlideScale=.05f;
    inline float SlideScale(float recede) noexcept {
        if(!std::isfinite(recede)) return 1.f;
        const float t=std::clamp(recede,0.f,1.f);
        return std::max(kMinSlideScale,1.f-(1.f-kMinSlideScale)*t);
    }
    inline bool SameScale(float actual,float written,float baseline) noexcept {
        return std::isfinite(actual)&&std::isfinite(written)&&std::isfinite(baseline)&&
            actual>0.f&&written>0.f&&baseline>0.f&&
            std::abs(actual-written)<std::max(.000001f,baseline*.0005f);
    }
    struct Delta {float x{},y{};};
    inline Delta InspectPan(Delta pixels,float height) noexcept {
        if(!std::isfinite(height)||height<=0||!std::isfinite(pixels.x)||!std::isfinite(pixels.y)) return {};
        return {std::clamp(2.f*pixels.x/height,-.25f,.25f),std::clamp(-2.f*pixels.y/height,-.25f,.25f)};
    }
    inline Delta InspectRotation(Delta pixels,float height) noexcept {
        if(!std::isfinite(height)||height<=0||!std::isfinite(pixels.x)||!std::isfinite(pixels.y)) return {};
        return {std::clamp(-4.f*pixels.x/height,-.08f,.08f),std::clamp(4.f*pixels.y/height,-.08f,.08f)};
    }
    inline bool InspectZoomTarget(float current,float low,float high,float pinch,float& target) noexcept {
        if(!std::isfinite(current)||!std::isfinite(low)||!std::isfinite(high)||!std::isfinite(pinch)||
            low>=high||current<low-.001f||current>high+.001f) return false;
        target=std::clamp(current-(high-low)*std::clamp(pinch,-.24f,.24f)*.65f,low,high);
        return std::isfinite(target);
    }
    struct WorldDelta {float x{},y{},z{};};
    // Minimum-norm world displacement for a desired projected offset.
    // The two rows of the local projection Jacobian are measured from
    // the live camera; no assumed right/up axes or fixed FOV.
    inline bool ScreenToWorld(WorldDelta u,WorldDelta v,Delta wanted,WorldDelta& out) noexcept {
        auto dot=[](WorldDelta a,WorldDelta b){return a.x*b.x+a.y*b.y+a.z*b.z;};
        const float uu=dot(u,u),vv=dot(v,v),uv=dot(u,v);
        const float det=uu*vv-uv*uv;
        if(!std::isfinite(det)||uu<=0||vv<=0||det<=uu*vv*1e-5f) return false;
        const float a=(vv*wanted.x-uv*wanted.y)/det,b=(uu*wanted.y-uv*wanted.x)/det;
        out={a*u.x+b*v.x,a*u.y+b*v.y,a*u.z+b*v.z};
        return std::isfinite(out.x)&&std::isfinite(out.y)&&std::isfinite(out.z);
    }
    inline float PanCoordinate(float base,float delta) noexcept {
        if(!std::isfinite(base)||!std::isfinite(delta)) return base;
        return std::clamp(base+delta,std::min(base,.06f),std::max(base,.94f));
    }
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
    // Pair recognition uses cumulative displacement after joining, not the
    // interleaving of individual WM_POINTER samples. Mode stays locked until lift.
    enum class InspectPairMode { undecided, rotateFirst, rotateSecond, pinch };
    inline InspectPairMode InspectPair(Delta a,Delta b,Delta initialAxis,std::uint32_t elapsed) noexcept {
        const float da=std::hypot(a.x,a.y),db=std::hypot(b.x,b.y);
        const float length=std::hypot(initialAxis.x,initialAxis.y);
        if(!std::isfinite(da)||!std::isfinite(db)||!std::isfinite(length)||length<12.f) return InspectPairMode::undecided;
        const float ax=initialAxis.x/length,ay=initialAxis.y/length;
        const float ra=a.x*ax+a.y*ay,rb=b.x*ax+b.y*ay;
        if(da>=6.f && db>=6.f && ra*rb<0.f && std::abs(ra)>=4.f && std::abs(rb)>=4.f &&
            std::abs(rb-ra)>=12.f) return InspectPairMode::pinch;
        // A short grace period allows the second pointer's first move to arrive.
        if(elapsed>=75u) {
            if(da>=14.f && db<=7.f) return InspectPairMode::rotateFirst;
            if(db>=14.f && da<=7.f) return InspectPairMode::rotateSecond;
        }
        return InspectPairMode::undecided;
    }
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
