#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace LockTouchPolicy {
    enum class Role {none,pin,lock};
    inline Role Classify(float distance,float height,float angle,float fromPin,float radius,float hitDegrees,bool pinOwned,bool lockOwned) noexcept {
        if(!std::isfinite(distance)||!std::isfinite(height)||!std::isfinite(angle)||!std::isfinite(fromPin)||height<=0||distance<0) return Role::none;
        // Projected shaft corridor: approximate the visible straight pin
        // using its native angle, not the entire upper screen. The model
        // pointers in CommonLib are opaque, so this is not mesh picking.
        const float core=std::clamp(radius,.05f,.45f)*height;
        const float radians=fromPin*.017453292519943295f;
        const float along=distance*std::cos(radians);
        const float across=std::abs(distance*std::sin(radians));
        const float reach=std::min(.60f,std::max(radius+.20f,.48f))*height;
        const float tolerance=std::min(.035f*height, std::max(.016f*height,core*.12f));
        const bool onPin=fromPin<=hitDegrees && along>=.085f*height &&
            along<=reach && across<=tolerance;
        if(onPin) return pinOwned?Role::none:Role::pin;
        // Require the initial contact to be on the body, outside the
        // polar singularity at its exact center.
        if(!lockOwned && distance>=.035f*height && distance<=core) return Role::lock;
        return Role::none;
    }
    inline float RelativePin(float start,float delta) noexcept {
        if(!std::isfinite(start)||!std::isfinite(delta)) return 0.f;
        return std::clamp(start+delta,-90.f,90.f);
    }
    inline float Wrap(float angle) noexcept {
        if(!std::isfinite(angle)) return 0.f;
        angle=std::fmod(angle,360.f);
        if(angle>180.f) angle-=360.f;
        if(angle< -180.f) angle+=360.f;
        return angle;
    }
    // Fixed angular grab offset; any point along the shaft can be held.
    // Moving radially along the same bearing must never rotate the model.
    struct PolarGrab {
        float offset{},target{};
        bool valid{},rebase{};
        void Begin(float finger,float model) noexcept {
            target=model;offset=Wrap(model-finger);valid=true;rebase=false;
        }
        float Move(float finger,float distance,float height,float lo,float hi) noexcept {
            if(!valid || !std::isfinite(finger)||!std::isfinite(distance)||height<=0) return target;
            if(distance<.035f*height) {rebase=true;return target;}
            if(rebase) {offset=Wrap(target-finger);rebase=false;return target;}
            target=std::clamp(Wrap(finger+offset),lo,hi);
            return target;
        }
    };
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
