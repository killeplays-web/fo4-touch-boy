#include "RuntimePicker.h"
#include "Config.h"
#include <F4SE/F4SE.h>
#include <filesystem>
#include <optional>
#include <atomic>
#include <mutex>
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#define NOGDI
#include <Windows.h>
#include "ModulePath.h"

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
            std::array<std::uintptr_t,nativeIds.size()> native{};
            Selection()
            {
                const auto& cfg=Config::Get();
                std::array<std::uintptr_t,requestIds.size()> baseline{},rd{};
                std::array<std::uint32_t,requestIds.size()> statuses{};
                for(std::size_t i=0;i<requestIds.size();++i)
                    baseline[i]=REL::Relocation<std::uintptr_t>{REL::ID(requestIds[i])}.address();
                const auto mode=cfg.runtimeDatabaseMode;
                if(mode!=0) {
                    std::error_code ec;
                    const auto module=ModulePath::FromAddress(reinterpret_cast<LPCWSTR>(&SafeResolve));
                    const auto dir=module.parent_path();
                    const auto db=dir/L"f4rd-runtime.bin";
                    if(!module.empty() && std::filesystem::is_regular_file(db,ec) && !ec) {
                        auto helper=dir/L"FO4TouchBoy"/L"FO4TouchBoyRD.dll";
                        // Absolute module-relative paths. Keep the isolated helper loaded.
                                auto dll=::LoadLibraryExW(helper.c_str(),nullptr,
                                    LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR|LOAD_LIBRARY_SEARCH_DEFAULT_DIRS);
                                if(dll) {
                                    auto version=reinterpret_cast<VersionFn>(::GetProcAddress(dll,"TouchBoyRD_ABI"));
                                    auto resolve=reinterpret_cast<ResolveFn>(::GetProcAddress(dll,"TouchBoyRD_Resolve"));
                                    if(version && resolve && version()==1) {
                                        const int result=SafeResolve(resolve,db.c_str(),requestIds.data(),requestIds.size(),
                                            rd.data(),statuses.data(),cfg.runtimeDatabasePatterns?1:0);
                                        REX::INFO("F4RD picker batch result={} patterns={}",result,cfg.runtimeDatabasePatterns);
                                        if(result!=0) rd.fill(0);
                                        for(std::size_t i=0;i<requestIds.size();++i)
                                            REX::INFO("F4RD {} ID {} status={} addressLibrary={:X} runtimeDatabase={:X} match={}",
                                                i<ids.size()?"picker":"native",requestIds[i],statuses[i],baseline[i],rd[i],rd[i]!=0 && rd[i]==baseline[i]);
                                    } else REX::WARN("F4RD picker: missing or incompatible helper ABI");
                                } else REX::WARN("F4RD picker: optional helper unavailable (Win32 {})",::GetLastError());
                    } else REX::INFO("F4RD picker: runtime database not installed or inaccessible");
                }
                Addresses pickerBase{},pickerRD{};
                for(std::size_t i=0;i<ids.size();++i) {pickerBase[i]=baseline[i];pickerRD[i]=rd[i];}
                decision=Select(mode,pickerBase,pickerRD);
                addresses=decision==Decision::verifiedRD?pickerRD:pickerBase;
                const auto base=reinterpret_cast<std::uintptr_t>(::GetModuleHandleW(nullptr));
                std::size_t accepted=0,agreed=0;
                for(std::size_t i=0;i<nativeIds.size();++i) {
                    const auto q=i+ids.size();
                    const auto expected=base?base+nativeIds[i].rva:0;
                    native[i]=NativeChoice(mode,expected,baseline[q],rd[q]);
                    accepted+=native[i]!=0;agreed+=expected!=0&&baseline[q]==expected&&rd[q]==expected;
                }
                REX::INFO("native runtime: {} of {} ID addresses accepted; {} three-way agreements (mode={})",
                    accepted,nativeIds.size(),agreed,mode);
                REX::INFO("F4RD picker backend: {} (mode={})",
                    decision==Decision::verifiedRD?"Runtime Database (all 21 addresses agree)":
                    decision==Decision::disabled?"disabled (strict cross-check failed)":"Address Library",mode);
            }
        };
        std::optional<Selection> g_selection;
        std::once_flag g_once;
        std::atomic<bool> g_ready{false};
    }
    void Install(){
        std::call_once(g_once,[]{
            try {g_selection.emplace();g_ready.store(true,std::memory_order_release);}
            catch(...) {REX::WARN("runtime address initialization failed; native capabilities unavailable");}
        });
    }
    std::uintptr_t NativeAddress(std::uint32_t rva,std::uintptr_t expected) {
        if(!expected) return 0;
        Install();
        if(!g_ready.load(std::memory_order_acquire)) return 0;
        for(std::size_t i=0;i<nativeIds.size();++i)
            if(nativeIds[i].rva==rva) return g_selection->native[i]==expected?expected:0;
        return 0;
    }
    bool Enabled(){return g_ready.load(std::memory_order_acquire) && g_selection->decision!=Decision::disabled;}
    std::uintptr_t Address(std::uint64_t id)
    {
        if(!Enabled()) return 0;
        const auto& s=*g_selection;
        for(std::size_t i=0;i<ids.size();++i) if(ids[i]==id) return s.addresses[i];
        return 0;
    }
}
