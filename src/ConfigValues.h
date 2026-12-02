#pragma once
#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <string_view>
#include <type_traits>

namespace ConfigValues {
    inline std::string_view Trim(std::string_view s) {
        const auto a=s.find_first_not_of(" \t\r\n");
        if(a==s.npos) return {};
        return s.substr(a,s.find_last_not_of(" \t\r\n")-a+1);
    }
    template<class T> T Parse(std::string_view raw,T fallback) {
        auto s=Trim(raw);
        if(!s.empty() && s.front()=='+') s.remove_prefix(1);
        if(s.empty()) return fallback;
        T value{};
        auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),value);
        if(ec!=std::errc{} || end!=s.data()+s.size()) return fallback;
        if constexpr (std::is_floating_point_v<T>) if(!std::isfinite(value)) return fallback;
        return value;
    }
    constexpr std::uint32_t Milliseconds(int value,int low,int high) {
        return static_cast<std::uint32_t>(std::clamp(value,low,high));
    }
}
