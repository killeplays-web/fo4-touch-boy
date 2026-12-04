#pragma once
#include <cmath>
#include <algorithm>
#include <cstdint>

namespace LoadingMotion
{
    struct Delta { float x{}, y{}; };
    struct Motion {float rotate{},panX{},panY{},zoom{};};
    // Window thread publishes relative motion; native LoadingMenu frame
    // consumes it exactly once. No synthetic held rate or model pointer.
    class Batch {
        Motion pending{};
        std::uint32_t epoch{},updated{},released{};
        bool active{},tail{};
    public:
        void Begin(std::uint32_t e) noexcept {
            epoch=e;pending={};active=true;tail=false;
        }
        void ClearMotion() noexcept {pending={};}
        void Release(std::uint32_t e,std::uint32_t now,bool cancel) noexcept {
            if(epoch!=e) return;
            if(cancel) pending={};
            active=false;tail=true;released=now;
        }
        bool Owns(std::uint32_t e,std::uint32_t now) const noexcept {
            return epoch==e&&(active||(tail&&now-released<=80u));
        }
        void Add(std::uint32_t e,std::uint32_t now,Motion d) noexcept {
            if(epoch!=e||!active||!std::isfinite(d.rotate)||!std::isfinite(d.panX)||
                !std::isfinite(d.panY)||!std::isfinite(d.zoom)) return;
            if(now-updated>120u) pending={};
            pending.rotate=std::clamp(pending.rotate+d.rotate,-160.f,160.f);
            pending.panX=std::clamp(pending.panX+d.panX,-160.f,160.f);
            pending.panY=std::clamp(pending.panY+d.panY,-160.f,160.f);
            pending.zoom=std::clamp(pending.zoom+d.zoom,-.35f,.35f);
            updated=now;
        }
        Motion Take(std::uint32_t e,std::uint32_t now) noexcept {
            if(epoch!=e) return {};
            const auto out=now-updated<=120u?pending:Motion{};
            pending={};return out;
        }
    };
    inline bool LostMouseRelease(bool down,bool touch,bool heldFlag) noexcept {return down && touch && !heldFlag;}
    // Each contact starts at its own absolute location. No rotation on down,
    // tap jitter, or crossing the drag threshold; only subsequent relative motion.
    struct DragGate
    {
        float originX{}, originY{}, lastX{}, lastY{};
        bool dragging{};
        void Reset(float x,float y) noexcept
        {
            originX=lastX=x;originY=lastY=y;dragging=false;
        }
        Delta Update(float x,float y,float slop) noexcept
        {
            if(!std::isfinite(x)||!std::isfinite(y)) return {};
            if(!dragging) {
                dragging=std::hypot(x-originX,y-originY)>=slop;
                lastX=x;lastY=y;
                return {};
            }
            const Delta d{x-lastX,y-lastY};
            lastX=x;lastY=y;
            return d;
        }
    };
}
