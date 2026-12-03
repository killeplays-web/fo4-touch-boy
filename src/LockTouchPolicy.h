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
    struct Stick {float x{},y{};};
    // RC.4 runtime log shows a velocity input, with inverted X sign.
    struct PinServo {
        float target{},lastError{};
        bool seeded{},settled{};
        void Reset() noexcept {target=lastError=0;seeded=settled=false;}
        Stick Update(float desired,float actual) noexcept {
            if(!std::isfinite(desired)||!std::isfinite(actual)) {Reset();return {};}
            const float error=std::clamp(desired,-90.f,90.f)-actual;
            if(!seeded || std::abs(desired-target)>2.5f) {
                seeded=true;target=desired;settled=false;lastError=error;
            }
            if(std::abs(error)<=2.5f || (lastError*error<0 && std::abs(error)<=6.f)) settled=true;
            if(std::abs(error)>7.f) settled=false;
            lastError=error;
            if(settled) return {};
            const float strength=std::clamp(.28f+.009f*(std::abs(error)-2.5f),.28f,.72f);
            return {error>0?-strength:strength,0.f};
        }
    };
    inline bool TurnHeld(float degrees,bool held,float threshold) noexcept {
        if(!std::isfinite(degrees)||!std::isfinite(threshold)) return false;
        const float enter=std::max(6.f,threshold);
        return degrees >= (held?std::max(2.f,enter*.4f):enter);
    }
    inline float Torque(float degrees,bool held,bool follow,float openAngle) noexcept {
        if(!held || !std::isfinite(degrees) || !std::isfinite(openAngle) || openAngle<=0.f) return 0.f;
        (void)follow;return 1.f;
    }
    inline bool Lease(bool active,bool finger,std::uint32_t now,std::uint32_t issued,std::uint32_t epoch,std::uint32_t current) noexcept {
        return active && finger && epoch==current && now-issued<=120u;
    }
    inline bool CurrentEpoch(std::uint32_t event,std::uint32_t current) noexcept {return event==current;}
}
