#include "RuntimePicker.h"
#include "Config.h"
#include <F4SE/F4SE.h>
#include <filesystem>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Windows.h>

namespace RuntimePicker
{
    namespace
    {
        using ResolveFn = int (*)(const wchar_t*,const std::uint64_t*,std::size_t,
            std::uintptr_t*,std::uint32_t*,int);
        using VersionFn = unsigned (*)();
        // No C++ objects cross the independent CommonLib ABI boundary.
        int SafeResolve(ResolveFn fn,const wchar_t* path,const std::uint64_t* requests,
            std::size_t count,std::uintptr_t* out,std::uint32_t* status,int patterns)
        {
            __try {return fn(path,requests,count,out,status,patterns);}
            __except(EXCEPTION_EXECUTE_HANDLER) {return -10;}
        }
        struct Selection
        {
            Addresses addresses{};
            Decision decision{Decision::baseline};
            Selection()
            {
                const auto& cfg=Config::Get();
                Addresses baseline{},rd{};
                Statuses statuses{};
                for(std::size_t i=0;i<ids.size();++i)
                    baseline[i]=REL::Relocation<std::uintptr_t>{REL::ID(ids[i])}.address();
                const auto mode=cfg.runtimeDatabaseMode;
                if(mode!=0) {
                    std::error_code ec;
                    const auto db=std::filesystem::absolute(
                        L"Data/F4SE/Plugins/f4rd-runtime.bin",ec);
                    if(!ec && std::filesystem::is_regular_file(db,ec) && !ec) {
                        HMODULE self=nullptr;
                        wchar_t path[32768]{};
                        if(::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(&SafeResolve),&self)) {
                            const auto n=::GetModuleFileNameW(self,path,32768);
                            if(n>0 && n<32768) {
                                auto helper=std::filesystem::path(path).parent_path()/
                                    L"FO4TouchBoy"/L"FO4TouchBoyRD.dll";
                                // Absolute path; helper is intentionally outside the
                                // root F4SE plugin scan. Keep it loaded for process life.
                                auto dll=::LoadLibraryExW(helper.c_str(),nullptr,
                                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                                if(dll) {
                                    auto version=reinterpret_cast<VersionFn>(::GetProcAddress(dll,"TouchBoyRD_ABI"));
                                    auto resolve=reinterpret_cast<ResolveFn>(::GetProcAddress(dll,"TouchBoyRD_Resolve"));
                                    if(version && resolve && version()==1) {
                                        const int result=SafeResolve(resolve,db.c_str(),ids.data(),ids.size(),
                                            rd.data(),statuses.data(),cfg.runtimeDatabasePatterns?1:0);
                                        REX::INFO("F4RD picker batch result={} patterns={}",result,cfg.runtimeDatabasePatterns);
                                        if(result!=0) rd.fill(0);
                                        for(std::size_t i=0;i<ids.size();++i)
                                            REX::INFO("F4RD picker ID {} status={} addressLibrary={:X} runtimeDatabase={:X} match={}",
                                                ids[i],statuses[i],baseline[i],rd[i],rd[i]!=0 && rd[i]==baseline[i]);
                                    } else REX::WARN("F4RD picker: missing or incompatible helper ABI");
                                } else REX::WARN("F4RD picker: optional helper unavailable (Win32 {})",::GetLastError());
                            }
                        }
                    } else REX::INFO("F4RD picker: runtime database not installed or inaccessible");
                }
                decision=Select(mode,baseline,rd);
                addresses=decision==Decision::verifiedRD?rd:baseline;
                REX::INFO("F4RD picker backend: {} (mode={})",
                    decision==Decision::verifiedRD?"Runtime Database (all 21 addresses agree)":
                    decision==Decision::disabled?"disabled (strict cross-check failed)":"Address Library",mode);
            }
        };
        Selection& GetSelection(){static Selection s;return s;}
    }
    bool Enabled(){return GetSelection().decision!=Decision::disabled;}
    std::uintptr_t Address(std::uint64_t id)
    {
        const auto& s=GetSelection();
        for(std::size_t i=0;i<ids.size();++i) if(ids[i]==id) return s.addresses[i];
        return 0;
    }
}
