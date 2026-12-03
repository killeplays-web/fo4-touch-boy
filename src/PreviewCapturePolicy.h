#pragma once
#include <cstdint>

namespace PreviewCapturePolicy {
    constexpr int kTargetCount=100; // pinned RenderTargetManager metadata slots
    constexpr std::uint64_t kMaxBytes=16ull*1024*1024;
    constexpr bool ValidTarget(int n) noexcept {return n>=0 && n<kTargetCount;}
    constexpr bool SeparateTarget(int item,int itemSwap,int menu,int menuSwap) noexcept {
        return ValidTarget(item) && ValidTarget(menu) && item!=menu && item!=menuSwap &&
            (!ValidTarget(itemSwap) || (itemSwap!=menu && itemSwap!=menuSwap));
    }
    constexpr bool SafeShape(std::uint32_t width,std::uint32_t height,
        std::uint32_t mips,std::uint32_t layers,std::uint32_t samples,
        std::uint32_t quality,bool rgba8) noexcept {
        return rgba8 && width>0 && height>0 && width<=2048 && height<=2048 &&
            std::uint64_t(width)*height*4<=kMaxBytes && mips==1 && layers==1 &&
            samples==1 && quality==0;
    }
    constexpr bool Fresh(std::uint32_t now,std::uint32_t submitted) noexcept {
        return now-submitted<=150u;
    }
    struct AttemptGate {
        std::uint32_t serial{};
        bool seen=false;
        bool Take(std::uint32_t s) noexcept {
            if(seen && serial==s) return false;
            serial=s;seen=true;return true;
        }
        void Reset() noexcept {seen=false;serial=0;}
    };
}
