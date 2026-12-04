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
        // Deck log: 349px at 8 degrees and 440px at 5 degrees
        // missed the old 28px/400px corridor. Allow finger-pad width
        // and the tip of the shaft, without capturing empty quadrants.
        const float reach=std::min(.70f,std::max(radius+.32f,.62f))*height;
        const float tolerance=std::clamp(core*.24f,.045f*height,.070f*height);
        // The rendered pin may lag or differ from the native angle field.
        // Use a generous finger-pad corridor outside the lock body, while
        // preserving the narrow distinction where the shaft overlaps the lock.
        const bool outer=distance>core;
        const float angleTolerance=outer?std::max(hitDegrees,32.f):hitDegrees;
        const float pixelTolerance=outer?std::max(tolerance,.22f*height):tolerance;
        const bool onPin=fromPin<=angleTolerance && along>=.085f*height &&
            along<=reach && across<=pixelTolerance;
        if(onPin) return pinOwned?Role::none:Role::pin;
        // Require the initial contact to be on the body, outside the
        // polar singularity at its exact center.
        if(!lockOwned && distance>=.035f*height && distance<=core) return Role::lock;
        return Role::none;
    }
    // Camera unavailable: allow the upper outer area to regrab the pin.
    // Keep the core cylinder distinct, and never acquire an owned role.
    inline Role FallbackGrip(float distance,float height,float angle,float fromPin,float radius,float hitDegrees,bool pinOwned,bool lockOwned) noexcept {
        if(!std::isfinite(distance)||!std::isfinite(height)||!std::isfinite(angle)||height<=0||distance<0) return Role::none;
        const float core=std::clamp(radius,.05f,.45f)*height;
        if(distance>core && distance<=.70f*height && std::abs(angle)<=100.f)
            return pinOwned?Role::none:Role::pin;
        return Classify(distance,height,angle,fromPin,radius,hitDegrees,pinOwned,lockOwned);
    }
    struct Stick {float x{},y{};};
    inline Stick PinStick(float nativeAngle) noexcept {
        if(!std::isfinite(nativeAngle)) return {};
        const float a=std::clamp(-nativeAngle,-90.f,90.f)*.017453292519943295f;
        return {std::sin(a),std::cos(a)};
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
    // Native pin angle increases counterclockwise as seen by the player.
    // Keep screen-space gestures clockwise; convert at the engine boundary.
    inline float ScreenPin(float nativeAngle) noexcept {
        return std::clamp(-nativeAngle,-90.f,90.f);
    }
    inline float NativePin(float screenAngle) noexcept {
        return std::clamp(-screenAngle,-90.f,90.f);
    }
    inline float LimitTravel(float actual,float target) noexcept {
        // Never advance the native lock, only limit positive travel.
        if(!std::isfinite(actual)||!std::isfinite(target)||actual<0.f) return actual;
        return std::min(actual,std::max(0.f,target));
    }
    // Fixed angular grab offset; any point along the shaft can be held.
    // Moving radially along the same bearing must never rotate the model.
    struct PolarGrab {
        float lastFinger{},raw{},target{};
        bool valid{},rebase{};
        void Begin(float finger,float model) noexcept {
            target=raw=model;lastFinger=finger;valid=std::isfinite(finger)&&std::isfinite(model);rebase=false;
        }
        float Move(float finger,float distance,float height,float lo,float hi,bool noWindup=false) noexcept {
            if(!valid || !std::isfinite(finger)||!std::isfinite(distance)||height<=0) return target;
            if(distance<.10f*height) {rebase=true;return target;}
            if(rebase) {raw=target;lastFinger=finger;rebase=false;return target;}
            const float step=Wrap(finger-lastFinger);
            // A near-pivot crossing or discontinuous pointer update must
            // not spin the model by a large angle in one input sample.
            if(std::abs(step)>75.f) {raw=target;lastFinger=finger;return target;}
            raw=std::clamp(raw+step,noWindup?lo:lo-180.f,noWindup?hi:hi+180.f);
            lastFinger=finger;target=std::clamp(raw,lo,hi);
            return target;
        }
    };
    // Native lock movement is rate-based (about 80 degrees/s in the
    // RC.15 Deck log). Use actual angle feedback, not a permanent full stick.
    // Do not write the native lock angle or force progress through resistance.
    inline float AnchorDrive(float target,float actual,float openAngle,float lead=.9f) noexcept {
        if(!std::isfinite(target)||!std::isfinite(actual)||!std::isfinite(openAngle)||!std::isfinite(lead)||
            openAngle<=0.f||actual<0.f||target<=.1f) return 0.f;
        target=std::clamp(target,0.f,openAngle);
        if(target>=openAngle-.01f) return 1.f; // allow the real unlock threshold
        return target-actual>std::clamp(lead,0.f,3.f)?1.f:0.f;
    }
    // Signed increment into the native cylinder routine. Preserve requests
    // beyond resistance: the original function clamps and applies damage.
    inline float NativeCylinderDelta(float target,float actual,float openAngle) noexcept {
        if(!std::isfinite(target)||!std::isfinite(actual)||!std::isfinite(openAngle)||openAngle<=0.f||actual<0.f) return 0.f;
        return std::clamp(target,0.f,openAngle)-actual;
    }
    inline float NativePinDelta(float target,float actual) noexcept {
        if(!std::isfinite(target)||!std::isfinite(actual)) return 0.f;
        return actual-std::clamp(target,-90.f,90.f);
    }
    inline bool AnchorTurnHeld(float target,bool moved) noexcept {
        return moved&&std::isfinite(target)&&target>.1f;
    }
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
