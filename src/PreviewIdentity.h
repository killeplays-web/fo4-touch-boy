#pragma once
#include <cstdint>
#include <cstddef>

// Identity is observed from a live owner, never used to dereference retained
// pointers. A changed allocation, item, stack or native load invalidates motion.
namespace PreviewIdentity {
    struct Key {
        const void* manager{};
        const void* item{};
        const void* ref{};
        const void* models{};
        std::size_t count{};
        std::uint32_t extra{};
        constexpr bool Ready() const noexcept {return manager&&item&&models&&count!=0;}
        constexpr bool operator==(const Key&) const noexcept=default;
    };
}
