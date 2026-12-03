#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace LockTouchPolicy {
    enum class Role {none,pin,lock};
    inline Role Classify(float distance,float height,float angle,float fromPin,float radius,float hitDegrees,bool pinOwned,bool lockOwned) noexcept {
        if(!std::isfinite(distance)||!std::isfinite(height)||!std::isfinite(angle)||!std::isfinite(fromPin)||height<=0||distance<0) return Role::none;
        const float core=radius*height;
        const float outer=std::min(.80f,std::max(radius+.20f,.60f))*height;
        if(distance>outer) return Role::none;
        if(!pinOwned && distance>.04f*height &&
            ((std::abs(angle)<=90.f && fromPin<=hitDegrees) ||
             (distance>core && std::abs(angle)<=100.f))) return Role::pin;
        if(!lockOwned && distance<=outer) return Role::lock;
        return Role::none;
    }
    inline float RelativePin(float start,float delta) noexcept {
        if(!std::isfinite(start)||!std::isfinite(delta)) return 0.f;
        return std::clamp(start+delta,-90.f,90.f);
    }
    inline bool CurrentEpoch(std::uint32_t event,std::uint32_t current) noexcept {return event==current;}
}
