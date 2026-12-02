#pragma once
#include <algorithm>
#include <cmath>

namespace PreviewMotion {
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
}
