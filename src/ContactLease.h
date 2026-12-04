#pragma once
#include "ContactStorage.h"
#include "TouchInput.h"
#include <cmath>

// One active contact group belongs to one menu instance and transition epoch.
// Only fresh primary down can begin a group; secondary contacts must join it.
namespace ContactLease {
    enum class Route {ignore,accept,cancel,restart};
    class Group {
        Contacts::Set contacts;
        std::uintptr_t owner{};
        std::uint32_t epoch{};
    public:
        void Clear() noexcept {contacts.clear();}
        void Bind(std::uintptr_t identity,std::uint32_t current) noexcept {
            if(owner!=identity||epoch!=current) {Clear();owner=identity;epoch=current;}
        }
        Route Admit(const TouchInput::Event& e) noexcept {
            using Type=TouchInput::Type;
            if(!owner||!e.touch||e.epoch!=epoch) return Route::ignore;
            if(e.type==Type::kCancel||!std::isfinite(e.x)||!std::isfinite(e.y)) {
                Clear();return Route::cancel;
            }
            if(e.type==Type::kDown) {
                const bool restart=e.primary&&!contacts.empty();
                if(restart) Clear();
                if(!e.primary&&(contacts.empty()||contacts.contains(e.id))) return Route::ignore;
                if(!contacts.insert(e.id)) {Clear();return Route::cancel;}
                return restart?Route::restart:Route::accept;
            }
            if(!contacts.contains(e.id)) return Route::ignore;
            if(e.type==Type::kUp) contacts.erase(e.id);
            return Route::accept;
        }
    };
}
