#pragma once
// NativeRuntime: versioned image validation and typed engine capabilities.
// Research-only addresses belong in runtime/1.11.240.json, not here.
#include "NativeRuntimePolicy.h"
#include "RuntimePicker.h"
#include <Windows.h>
#include <algorithm>
#include <cstdint>
#include <cstring>

namespace RE { class LockpickingMenu; class Inventory3DManager; class NiPoint2; class LoadingMenu; }

namespace NativeRuntime {
    inline constexpr std::uint32_t kImageSize=0x425a000;
    enum class Access {code,data};
    class Image {
        std::uintptr_t base_{};
        std::uint32_t size_{};
        const IMAGE_SECTION_HEADER* sections_{};
        std::uint16_t count_{};
        static bool Page(std::uintptr_t base,std::uintptr_t address,std::size_t count,Access access) noexcept {
            MEMORY_BASIC_INFORMATION m{};
            if(!::VirtualQuery(reinterpret_cast<void*>(address),&m,sizeof(m))||
                m.State!=MEM_COMMIT||m.Type!=MEM_IMAGE||
                reinterpret_cast<std::uintptr_t>(m.AllocationBase)!=base||
                (m.Protect&(PAGE_GUARD|PAGE_NOACCESS))||
                !NativeRuntimePolicy::Contains(reinterpret_cast<std::uintptr_t>(m.BaseAddress),m.RegionSize,address,count)) return false;
            const auto p=m.Protect&0xffu;
            if(access==Access::code) return p==PAGE_EXECUTE_READ||p==PAGE_EXECUTE_READWRITE||p==PAGE_EXECUTE_WRITECOPY;
            return p==PAGE_READONLY||p==PAGE_READWRITE||p==PAGE_WRITECOPY;
        }
    public:
        static Image Current() noexcept {
            Image out{};
            const auto base=reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
            if(!base||!Page(base,base,sizeof(IMAGE_DOS_HEADER),Access::data)) return out;
            const auto* dos=reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
            if(dos->e_magic!=IMAGE_DOS_SIGNATURE||dos->e_lfanew<sizeof(IMAGE_DOS_HEADER)||dos->e_lfanew>0x10000) return out;
            const auto ntAddr=base+static_cast<std::uint32_t>(dos->e_lfanew);
            if(!Page(base,ntAddr,sizeof(IMAGE_NT_HEADERS64),Access::data)) return out;
            const auto* nt=reinterpret_cast<const IMAGE_NT_HEADERS64*>(ntAddr);
            if(nt->Signature!=IMAGE_NT_SIGNATURE||nt->FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64||
                nt->OptionalHeader.Magic!=IMAGE_NT_OPTIONAL_HDR64_MAGIC||
                nt->FileHeader.SizeOfOptionalHeader!=sizeof(IMAGE_OPTIONAL_HEADER64)||
                nt->OptionalHeader.SizeOfImage!=kImageSize||
                !nt->FileHeader.NumberOfSections||nt->FileHeader.NumberOfSections>32) return out;
            const auto* first=reinterpret_cast<const IMAGE_SECTION_HEADER*>(
                ntAddr+sizeof(DWORD)+sizeof(IMAGE_FILE_HEADER)+nt->FileHeader.SizeOfOptionalHeader);
            const auto bytes=sizeof(IMAGE_SECTION_HEADER)*nt->FileHeader.NumberOfSections;
            if(!Page(base,reinterpret_cast<std::uintptr_t>(first),bytes,Access::data)) return out;
            out.base_=base;out.size_=nt->OptionalHeader.SizeOfImage;
            out.sections_=first;out.count_=nt->FileHeader.NumberOfSections;
            return out;
        }
        explicit operator bool() const noexcept {return base_!=0;}
        std::uintptr_t Address(std::uint32_t rva,std::size_t bytes,Access access) const noexcept {
            if(!base_||!NativeRuntimePolicy::Contains(0,size_,rva,bytes)) return 0;
            for(std::uint16_t i=0;i<count_;++i) {
                const auto& s=sections_[i];
                const auto extent=std::max(s.Misc.VirtualSize,s.SizeOfRawData);
                if(!NativeRuntimePolicy::Contains(s.VirtualAddress,extent,rva,bytes)) continue;
                const auto flags=s.Characteristics;
                const bool execute=(flags&IMAGE_SCN_MEM_EXECUTE)!=0;
                if(!(flags&IMAGE_SCN_MEM_READ)||execute!=(access==Access::code)) return 0;
                const auto address=base_+rva;
                return Page(base_,address,bytes,access)?address:0;
            }
            return 0;
        }
        std::uintptr_t CheckedAddress(std::uint32_t rva,std::size_t bytes,Access access) const noexcept {
            const auto expected=Address(rva,bytes,access);
            try {return RuntimePicker::NativeAddress(rva,expected);} catch(...) {return 0;}
        }
        template<std::size_t N>
        bool Match(std::uint32_t rva,const unsigned char (&signature)[N]) const noexcept {
            const auto address=Address(rva,N,Access::code);
            return address&&std::memcmp(reinterpret_cast<const void*>(address),signature,N)==0;
        }
    };
    // Secondary input slots, including the turningLock guard.
    inline bool LockInputEntries(std::uintptr_t stick,std::uintptr_t mouse) noexcept {
        const auto image=Image::Current();
        constexpr unsigned char entry[]{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x80,0xb9,0xa2,0x01,0x00,0x00};
        return image&&stick==image.CheckedAddress(0x106b3d0,sizeof(entry),Access::code)&&
            mouse==image.CheckedAddress(0x106b480,sizeof(entry),Access::code)&&
            image.Match(0x106b3d0,entry)&&image.Match(0x106b480,entry);
    }
    using LockAngleFn=void (*)(RE::LockpickingMenu*,float);
    struct LockFunctions {
        LockAngleFn pin{},turnInput{},cylinder{};
        const float* turnSpeed{};
        const float* frameDelta{};
        const float* openAngle{};
        explicit operator bool() const noexcept {
            return pin&&turnInput&&cylinder&&turnSpeed&&frameDelta&&openAngle;
        }
    };
    // Caller must also enforce F4SE runtime 1.11.240 and native lifecycle guards.
    inline LockFunctions ResolveLock(std::uintptr_t originalAdvance) noexcept {
        const auto image=Image::Current();
        if(!image) return {};
        constexpr unsigned char advance[]={0x40,0x53,0x48,0x83,0xec,0x30,0x0f,0x29,0x74,0x24,0x20,0x48,0x8b,0xd9,0xe8,0x7d,0xe2,0xaa,0x00};
        constexpr unsigned char pin[]={0x48,0x8b,0xc4,0x53,0x48,0x81,0xec,0xa0,0x00,0x00,0x00,0x0f,0x29,0x70,0xe8,0x48,0x8b,0xd9,0xf3,0x0f,0x10,0xb1,0x88,0x01,0x00,0x00};
        constexpr unsigned char turn[]={0x40,0x53,0x48,0x83,0xec,0x40,0x0f,0x29,0x74,0x24,0x30,0x48,0x8b,0xd9,0x0f,0x29,0x7c,0x24,0x20,0x0f,0x28,0xf1};
        constexpr unsigned char cylinder[]={0x40,0x53,0x48,0x81,0xec,0x80,0x00,0x00,0x00,0x48,0x83,0x3d,0x0f,0x5c,0x2a,0x02,0x00,0x48,0x8b,0xd9,0x0f,0x85,0x00,0x02,0x00,0x00};
        constexpr unsigned char turnCall[]={0x0f,0x54,0xf7,0x48,0x8b,0xcb,0xf3,0x0f,0x59,0x35,0xf9,0xd4,0xec,0x01,0xf3,0x0f,0x59,0x35,0x1d,0x1c,0x33,0x02,0x0f,0x28,0xce,0xe8,0x61,0xfc,0xff,0xff};
        constexpr unsigned char limit[]={0xf3,0x0f,0x58,0xc1,0x0f,0x57,0xff,0xf3,0x0f,0x10,0x89,0x90,0x01,0x00,0x00};
        if(originalAdvance!=image.CheckedAddress(0x106b200,sizeof(advance),Access::code)||
            !image.Match(0x106b200,advance)||!image.Match(0x106cdf0,pin)||
            !image.Match(0x106d740,turn)||!image.Match(0x106d480,cylinder)||
            !image.Match(0x106d801,turnCall)||!image.Match(0x106d4b9,limit)) return {};
        LockFunctions out{
            reinterpret_cast<LockAngleFn>(image.CheckedAddress(0x106cdf0,sizeof(pin),Access::code)),
            reinterpret_cast<LockAngleFn>(image.CheckedAddress(0x106d740,sizeof(turn),Access::code)),
            reinterpret_cast<LockAngleFn>(image.CheckedAddress(0x106d480,sizeof(cylinder),Access::code)),
            reinterpret_cast<const float*>(image.CheckedAddress(0x2f3ad08,sizeof(float),Access::data)),
            reinterpret_cast<const float*>(image.CheckedAddress(0x339f434,sizeof(float),Access::data)),
            reinterpret_cast<const float*>(image.CheckedAddress(0x2f3ad20,sizeof(float),Access::data))
        };
        return out?out:LockFunctions{};
    }
    using PreviewVectorFn=void (*)(RE::Inventory3DManager*,const RE::NiPoint2&);
    using PreviewZoomFn=void (*)(RE::Inventory3DManager*,float);
    struct InspectFunctions {
        PreviewVectorFn pan{},rotate{};
        PreviewZoomFn zoom{};
        const float* minFactor{};
        const float* maxFactor{};
        std::uintptr_t vtable{},loadedEntry{},advanceEntry{};
        explicit operator bool() const noexcept {
            return pan&&rotate&&zoom&&minFactor&&maxFactor&&vtable&&loadedEntry&&advanceEntry;
        }
    };
    inline InspectFunctions ResolveInspect() noexcept {
        const auto image=Image::Current();
        constexpr unsigned char pan[]{0x40,0x57,0x48,0x83,0xec,0x50,0x83,0x79,0x40,0x00,0x48,0x8b,0xfa,0x0f,0x84,0xf4,0x00,0x00,0x00,0x8b,0x41,0x40,0x48,0x89};
        constexpr unsigned char rotate[]{0x4c,0x8b,0xdc,0x55,0x56,0x49,0x8d,0xab,0x48,0xfe,0xff,0xff,0x48,0x81,0xec,0xa8,0x02,0x00,0x00,0x83,0x79,0x40,0x00,0x48};
        constexpr unsigned char zoom[]{0x48,0x83,0xec,0x48,0x83,0x79,0x40,0x00,0x0f,0x28,0xd1,0x74,0x61,0x8b,0x41,0x40,0xff,0xc8,0x48,0x8d,0x14,0x80,0x48,0x8b};
        constexpr unsigned char loaded[]{0x40,0x53,0x48,0x83,0xec,0x20,0x48,0x8b,0xd9,0x48,0x81,0xc1,0x10,0x01,0x00,0x00,0xe8,0x5b,0x71,0x5f,0x00};
        constexpr unsigned char advance[]{0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x18,0x57,0x48,0x83,0xec,0x50,0x33,0xf6,0x0f,0x29,0x74,0x24,0x40};
        constexpr unsigned char zoomCall[]{0x0f,0x28,0xce,0x49,0x8d,0x8e,0x10,0x01,0x00,0x00,0xf3,0x0f,0x5c,0xca,0xe8,0xbd,0xe0,0x5f,0x00,0xf3,0x41,0x0f,0x11,0xb6};
        if(!image||!image.Match(0x105d130,pan)||!image.Match(0x105df70,rotate)||
            !image.Match(0x105d250,zoom)||!image.Match(0xa66160,loaded)||
            !image.Match(0xa5e220,advance)||!image.Match(0xa5f180,zoomCall)) return {};
        InspectFunctions out{
            reinterpret_cast<PreviewVectorFn>(image.CheckedAddress(0x105d130,sizeof(pan),Access::code)),
            reinterpret_cast<PreviewVectorFn>(image.CheckedAddress(0x105df70,sizeof(rotate),Access::code)),
            reinterpret_cast<PreviewZoomFn>(image.CheckedAddress(0x105d250,sizeof(zoom),Access::code)),
            reinterpret_cast<const float*>(image.CheckedAddress(0x2f2c800,sizeof(float),Access::data)),
            reinterpret_cast<const float*>(image.CheckedAddress(0x2f2c7e8,sizeof(float),Access::data)),
            image.CheckedAddress(0x2536370,0x35*sizeof(std::uintptr_t),Access::data),
            image.CheckedAddress(0xa66160,sizeof(loaded),Access::code),
            image.CheckedAddress(0xa5e220,sizeof(advance),Access::code)
        };
        return out?out:InspectFunctions{};
    }

    struct PipboyPreviewEntry {
        std::uintptr_t vtable{},advance{},autoRotateCall{};
        explicit operator bool() const noexcept {return vtable&&advance&&autoRotateCall;}
    };
    inline PipboyPreviewEntry ResolvePipboyPreview() noexcept {
        const auto image=Image::Current();
        constexpr unsigned char frame[]{0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x30,0xf3,0x0f,0x10,0x05,0x66,0x91,0x44,0x02};
        constexpr unsigned char call[]{0xe8,0x54,0x97,0x57,0x00};
        if(!image||!image.Match(0xae47d0,frame)||!image.Match(0xae4817,call)) return {};
        PipboyPreviewEntry out{image.CheckedAddress(0x253cb90,5*sizeof(std::uintptr_t),Access::data),
            image.CheckedAddress(0xae47d0,sizeof(frame),Access::code),
            image.Address(0xae4817,sizeof(call),Access::code)};
        return out?out:PipboyPreviewEntry{};
    }

    using LoadingScalarFn=void (*)(RE::LoadingMenu*,float);
    using LoadingVectorFn=void (*)(RE::LoadingMenu*,const RE::NiPoint2&);
    struct LoadingFunctions {
        LoadingScalarFn rotate{},zoom{};
        LoadingVectorFn pan{};
        std::uintptr_t vtable{},advance{},stick{};
        explicit operator bool() const noexcept {
            return rotate&&zoom&&pan&&vtable&&advance&&stick;
        }
    };
    struct LoadingPoll {
        std::uintptr_t call{},slot{};
        explicit operator bool() const noexcept {return call&&slot;}
    };
    inline LoadingPoll ResolveLoadingPoll() noexcept {
        const auto image=Image::Current();
        constexpr unsigned char poll[]{0xb9,0x01,0x00,0x00,0x00,0xff,0x15,0x04,0x9b,0x3d,0x01,0x66,0x85,0xc0,0x74,0x61};
        constexpr unsigned char cursor[]{0xff,0x15,0xa1,0x9b,0x3d,0x01,0x8b,0x84,0x24,0xe0,0x00,0x00,0x00};
        if(!image||!image.Match(0x1066fa1,poll)||!image.Match(0x1066f71,cursor)) return {};
        return {image.Address(0x1066fa6,6,Access::code),
                image.Address(0x2440ab0,sizeof(std::uintptr_t),Access::data)};
    }
    inline LoadingFunctions ResolveLoading() noexcept {
        const auto image=Image::Current();
        constexpr unsigned char advance[]{0x48,0x8b,0xc4,0x53,0x57,0x48,0x81,0xec,0xc8,0x00,0x00,0x00,0x48,0x89,0x68,0x10,0x48,0x8b,0xf9};
        constexpr unsigned char rotate[]{0x40,0x53,0x48,0x83,0xec,0x60,0x48,0x8b,0x81,0x18,0x01,0x00,0x00,0x48,0x8b,0xd9,0x48,0x85,0xc0,0x0f,0x84,0x54,0x03,0x00,0x00};
        constexpr unsigned char pan[]{0x40,0x53,0x56,0x41,0x54,0x41,0x56,0x48,0x83,0xec,0x48,0x48,0x89,0x6c,0x24,0x40,0x4c,0x8b,0xf1};
        constexpr unsigned char zoom[]{0x40,0x57,0x48,0x83,0xec,0x60,0xf3,0x0f,0x10,0x99,0xac,0x01,0x00,0x00,0x33,0xc0,0xf3,0x0f,0x10,0x91,0xb4,0x01,0x00,0x00};
        constexpr unsigned char stick[]{0x48,0x89,0x5c,0x24,0x08,0x57,0x48,0x83,0xec,0x20,0x8b,0x42,0x30,0x48,0x8b,0xfa,0x48,0x8b,0xd9};
        if(!image) {REX::WARN("loading resolver: image rejected");return {};}
        const bool a=image.Match(0x1066b40,advance),r=image.Match(0x10687d0,rotate),
            p=image.Match(0x1068b50,pan),z=image.Match(0x1068d50,zoom),s=image.Match(0x10674e0,stick);
        if(!(a&&r&&p&&z&&s)) {
            REX::WARN("loading resolver: signature mismatch advance={} rotate={} pan={} zoom={} stick={}",a,r,p,z,s);
            return {};
        }
        LoadingFunctions out{
            reinterpret_cast<LoadingScalarFn>(image.CheckedAddress(0x10687d0,sizeof(rotate),Access::code)),
            reinterpret_cast<LoadingScalarFn>(image.CheckedAddress(0x1068d50,sizeof(zoom),Access::code)),
            reinterpret_cast<LoadingVectorFn>(image.CheckedAddress(0x1068b50,sizeof(pan),Access::code)),
            image.CheckedAddress(0x25b0458,5*sizeof(std::uintptr_t),Access::data),
            image.CheckedAddress(0x1066b40,sizeof(advance),Access::code),
            image.CheckedAddress(0x10674e0,sizeof(stick),Access::code)
        };
        if(!out) REX::WARN("loading resolver: address rejected rotate={} zoom={} pan={} vtable={} advance={} stick={}",
            out.rotate!=nullptr,out.zoom!=nullptr,out.pan!=nullptr,out.vtable!=0,out.advance!=0,out.stick!=0);
        return out?out:LoadingFunctions{};
    }

}
