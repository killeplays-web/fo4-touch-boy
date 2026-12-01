#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <cstdint>
#include <cstddef>
int wmain(int argc,wchar_t** argv)
{
    if(argc!=2) return 1;
    auto dll=LoadLibraryW(argv[1]);
    if(!dll) return 2;
    using Abi=unsigned (*)();
    using Resolve=int (*)(const wchar_t*,const std::uint64_t*,std::size_t,std::uintptr_t*,std::uint32_t*,int);
    auto abi=reinterpret_cast<Abi>(GetProcAddress(dll,"TouchBoyRD_ABI"));
    auto resolve=reinterpret_cast<Resolve>(GetProcAddress(dll,"TouchBoyRD_Resolve"));
    if(!abi || abi()!=1 || !resolve) return 3;
    if(resolve(nullptr,nullptr,0,nullptr,nullptr,0)!=-1) return 4;
    std::uint64_t id=2249729;
    std::uintptr_t addr=123;
    std::uint32_t status=123;
    // Missing database fails before attempting to access Fallout4.exe.
    if(resolve(L"__touchboy_nonexistent_database__.bin",&id,1,&addr,&status,0)!=-3 || addr || status) return 5;
    FreeLibrary(dll);
    return 0;
}
