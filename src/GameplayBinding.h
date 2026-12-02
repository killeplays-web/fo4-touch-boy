#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <string>
#include <cctype>

namespace GameplayBinding {
    // Keep the original numeric INI assignments. Named settings take precedence.
    enum Action : int { None=0, Pipboy=1, Flashlight=2, Pause=3, View=4, Favorites=5,
        A=6,B=7,X=8,Y=9,LB=10,RB=11,LT=12,RT=13,L3=14,R3=15,
        DpadUp=16,DpadDown=17,DpadLeft=18,DpadRight=19,Start=20,Fire=21 };
    struct Button {std::uint16_t mask{};std::uint8_t lt{},rt{};
        constexpr explicit operator bool() const {return mask||lt||rt;}};
    inline constexpr std::array<std::string_view,22> names={"none","pipboy","flashlight","pause","view","favorites",
        "a","b","x","y","lb","rb","lt","rt","l3","r3","dpadup","dpaddown","dpadleft","dpadright","start","fire"};
    constexpr std::string_view Name(int a) {
        return a>=0 && static_cast<std::size_t>(a)<names.size()?names[a]:"invalid";
    }
    inline int Parse(std::string_view raw,int legacy) {
        std::string s;for(unsigned char c:raw) if(c!=' ' && c!='_' && c!='-' && c!='\t') s+=static_cast<char>(std::tolower(c));
        if(s.empty() || s=="legacy") return legacy>=0 && legacy<=2?legacy:None;
        if(s=="back" || s=="select") return View;
        if(s=="menu") return Start;
        if(s=="light" || s=="pipboylight") return Flashlight;
        for(std::size_t i=0;i<names.size();++i) if(s==names[i]) return static_cast<int>(i);
        return None; // typo must never produce an action
    }
    constexpr Button FromMask(std::uint32_t mask) {
        switch(mask) {
            case 0x9:return {0,255,0};case 0xA:return {0,0,255};
            case 1:case 2:case 4:case 8:case 0x10:case 0x20:case 0x40:case 0x80:
            case 0x100:case 0x200:case 0x1000:case 0x2000:case 0x4000:case 0x8000:
                return {static_cast<std::uint16_t>(mask),0,0};
            default:return {};
        }
    }
    constexpr Button Raw(int a) {
        switch(a) {
            case View:return FromMask(0x20);case Start:return FromMask(0x10);
            case A:return FromMask(0x1000);case B:return FromMask(0x2000);
            case X:return FromMask(0x4000);case Y:return FromMask(0x8000);
            case LB:return FromMask(0x100);case RB:return FromMask(0x200);
            case LT:return FromMask(9);case RT:return FromMask(10);
            case L3:return FromMask(0x40);case R3:return FromMask(0x80);
            case DpadUp:return FromMask(1);case DpadDown:return FromMask(2);
            case DpadLeft:return FromMask(4);case DpadRight:return FromMask(8);
            default:return {};
        }
    }
    constexpr std::uint32_t HoldMs(int a) {return a==Flashlight?900u:70u;}
    constexpr const char* Event(int a) {
        switch(a) {
            case Pipboy:case Flashlight:return "Pipboy";case Fire:return "PrimaryAttack";
            case Pause:return "Pause";case Favorites:return "Quickkeys";
            default:return nullptr;
        }
    }
}
