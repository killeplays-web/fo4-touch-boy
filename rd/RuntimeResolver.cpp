// Independently linked CommonLibF4RD helper. No F4SE entry point and no
// game object access across the module boundary. Pinned upstream source.
#include <F4SE/F4SE.h>
#include "RuntimeDatabase.h"
#include <algorithm>
#include <cstdint>
#include <filesystem>

extern "C" __declspec(dllexport) unsigned TouchBoyRD_ABI() noexcept {return 1;}

// 0: batch processed (individual IDs may be absent); negative: batch failed.
// status: 0=unresolved, 1=known RVA, 2=pattern, 3=other resolved source.
// Never call IDDatabase::get(): its loader can terminate on malformed files.
extern "C" __declspec(dllexport) int TouchBoyRD_Resolve(
    const wchar_t* path,const std::uint64_t* ids,std::size_t count,
    std::uintptr_t* addresses,std::uint32_t* statuses,int patterns) noexcept
{
    if(!path || !ids || !addresses || !statuses || !count || count>64) return -1;
    std::fill_n(addresses,count,std::uintptr_t{});
    std::fill_n(statuses,count,std::uint32_t{});
    try {
        // Direct nonfatal database loader; malformed/unsupported files throw.
        auto db=REL::RuntimeDatabase::load(std::filesystem::path(path));
        const auto& module=REL::Module::get();
        const auto version=module.version();
        // Retain the existing menu ABI contract. RD alone does not prove
        // struct layouts, call conventions, or the picker state transaction.
        if(version!=REL::Version{1,11,240,0}) return -2;
        using DB=REL::RuntimeDatabase;
        for(std::size_t i=0;i<count;++i) {
            auto result=db->resolve_detailed(ids[i],version,module,
                patterns?DB::ResolveMode::kNormal:DB::ResolveMode::kKnownOnly);
            if(!result.rva || !*result.rva || *result.rva>=module.image_size()) continue;
            addresses[i]=module.base()+*result.rva;
            statuses[i]=result.source==DB::ResolveSource::kKnownRVA?1:
                result.source==DB::ResolveSource::kPattern?2:3;
        }
        return 0;
    } catch(...) {
        std::fill_n(addresses,count,std::uintptr_t{});
        std::fill_n(statuses,count,std::uint32_t{});
        return -3;
    }
}
