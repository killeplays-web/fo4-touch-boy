#pragma once
#include <cmath>

namespace LoadingMotion
{
    struct Delta { float x{}, y{}; };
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
