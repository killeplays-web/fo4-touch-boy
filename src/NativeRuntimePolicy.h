#pragma once
#include <cstddef>
#include <cstdint>

namespace NativeRuntimePolicy {
    // Half-open interval validation without overflow or signed arithmetic.
    constexpr bool Contains(std::uintptr_t begin,std::size_t extent,
                            std::uintptr_t address,std::size_t count) noexcept {
        return count!=0 && address>=begin && address-begin<extent &&
            count<=extent-(address-begin);
    }
}
