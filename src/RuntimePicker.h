#pragma once
#include <array>
#include <cstddef>
#include <cstdint>

namespace RuntimePicker
{
    // One manifest for every private screen-picker entry, shared by the
    // baseline and the optional isolated CommonLibF4RD resolver.
    inline constexpr std::array<std::uint64_t,21> ids{
        2249729,2249730,2249727,2249728,2701727,2701726,
        2665232,2665233,2701724,2701725,2701737,2701738,
        4784682,4784684,4784811,4784813,4804454,2787932,2787933,
        2224181,2224614
    };
    using Addresses = std::array<std::uintptr_t,ids.size()>;
    using Statuses = std::array<std::uint32_t,ids.size()>;
    enum class Decision { baseline, verifiedRD, disabled };
    constexpr Decision Select(int mode,const Addresses& baseline,const Addresses& rd) noexcept
    {
        if(mode==0) return Decision::baseline;
        for(std::size_t i=0;i<ids.size();++i)
            if(!baseline[i] || !rd[i] || rd[i]!=baseline[i])
                return mode==2?Decision::disabled:Decision::baseline;
        return Decision::verifiedRD;
    }
    std::uintptr_t Address(std::uint64_t id);
    void Install(); // game-data-ready, before any UI input hook
    bool Enabled();
}
