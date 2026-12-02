#pragma once
#include <string>
#include <filesystem>

// Include after Windows.h. Resolve the actual loaded DLL, not the process CWD.
namespace ModulePath {
    inline std::filesystem::path FromAddress(LPCWSTR address) {
        HMODULE self=nullptr;
        if(!::GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
            GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,address,&self)) return {};
        std::wstring buffer(32768,L'\0');
        const auto n=::GetModuleFileNameW(self,buffer.data(),static_cast<DWORD>(buffer.size()));
        if(!n || n>=buffer.size()) return {};
        buffer.resize(n);
        return std::filesystem::path(buffer);
    }
}
