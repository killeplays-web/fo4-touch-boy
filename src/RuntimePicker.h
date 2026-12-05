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
    // Reverse-mapped against both supplied databases for the exact 1.11.240 image.
    // Instruction callsites and the import slot are intentionally not IDs.
    struct NativeEntry {std::uint32_t rva;std::uint64_t id;};
    inline constexpr std::array<NativeEntry,25> nativeIds{{
        {0x106b200,2249257}, // lockAdvance
        {0x106cdf0,2249276}, // pin
        {0x106d740,2249280}, // turn
        {0x106d480,4486497}, // cylinder
        {0x106b3d0,2249259}, // lockStick
        {0x106b480,2249260}, // lockMouse
        {0x2f3ad08,2665071}, // turnSpeed
        {0x339f434,2703182}, // frameDelta
        {0x2f3ad20,2665073}, // openAngle
        {0x105d130,2249090}, // inspectPan
        {0x105df70,2249111}, // inspectRotate
        {0x105d250,2249091}, // inspectZoom
        {0x2536370,1032946}, // inspectVtable
        {0xa66160,2223060}, // inspectLoaded
        {0xa5e220,2223001}, // inspectAdvance
        {0x2f2c800,208003}, // inspectMin
        {0x2f2c7e8,1131869}, // inspectMax
        {0x10687d0,2249233}, // loadRotate
        {0x1068b50,2249234}, // loadPan
        {0x1068d50,2249235}, // loadZoom
        {0x1066b40,2249218}, // loadAdvance
        {0x10674e0,2249221}, // loadStick
        {0x25b0458,172552}, // loadVtable
        {0xae47d0,2224183}, // pipboyAdvance
        {0x253cb90,5497}, // pipboyVtable
    }};
    inline constexpr auto requestIds=[] {
        std::array<std::uint64_t,ids.size()+nativeIds.size()> all{};
        for(std::size_t i=0;i<ids.size();++i) all[i]=ids[i];
        for(std::size_t i=0;i<nativeIds.size();++i) all[ids.size()+i]=nativeIds[i].id;
        return all;
    }();
    static_assert(requestIds.size()<=64);
    constexpr std::uintptr_t NativeChoice(int mode,std::uintptr_t expected,std::uintptr_t baseline,std::uintptr_t rd) noexcept {
        if(!expected||baseline!=expected) return 0;
        if(mode==2 && rd!=expected) return 0;
        return mode!=0&&rd==expected?rd:baseline;
    }
    std::uintptr_t NativeAddress(std::uint32_t rva,std::uintptr_t expected);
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
