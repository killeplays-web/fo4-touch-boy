#pragma once
#include <cmath>
#include <cstdint>
#include <algorithm>
namespace MobileSwipe
{
    struct Point {float x{},y{};};
    inline Point Delta(Point a,Point b) {return {a.x-b.x,a.y-b.y};}
    inline float Length(Point p) {return std::hypot(p.x,p.y);}
    inline bool Valid(Point p) {return std::isfinite(p.x)&&std::isfinite(p.y);}
    enum class Axis {undecided,horizontal,vertical};
    inline Axis Lock(Point d,float slop) {
        if(!Valid(d)||Length(d)<slop) return Axis::undecided;
        const float x=std::abs(d.x),y=std::abs(d.y);
        if(x>=1.4f*y) return Axis::horizontal;
        if(y>=1.2f*x||Length(d)>=2.5f*slop) return Axis::vertical;
        return Axis::undecided;
    }
    inline int Direction(Point a,Point b,float threshold) {
        if(!Valid(a)||!Valid(b)||a.x*b.x<=0) return 0;
        const float ax=std::abs(a.x),bx=std::abs(b.x);
        if(ax<threshold||bx<threshold||ax<1.25f*std::abs(a.y)||bx<1.25f*std::abs(b.y)) return 0;
        if(std::abs(a.x-b.x)>std::max(24.f,.60f*std::max(ax,bx))||
            std::abs(a.y-b.y)>std::max(24.f,.55f*std::max(ax,bx))) return 0;
        return a.x<0?1:-1;
    }
    struct Pair {
        std::uint32_t id[2]{},started{},joined{},firstUp{};
        Point start[2]{},last[2]{};
        bool candidate=false,active=false,bad=false,up[2]{};
        void Reset() {*this={};}
        void Begin(std::uint32_t i,Point p,std::uint32_t ms) {
            Reset();id[0]=i;start[0]=last[0]=p;started=ms;candidate=Valid(p);
        }
        bool Join(std::uint32_t i,Point p,std::uint32_t ms) {
            if(!candidate||active||id[0]==i||!Valid(p)||ms-started>300||
                Length(Delta(last[0],start[0]))>28||Length(Delta(p,last[0]))<24) return false;
            active=true;joined=ms;start[0]=last[0];id[1]=i;start[1]=last[1]=p;return true;
        }
        void Move(std::uint32_t i,Point p) {
            if(!Valid(p)) {bad=true;candidate=false;return;}
            for(int k=0;k<(active?2:1);++k) if(id[k]==i&&!up[k]) last[k]=p;
            if(!active&&Length(Delta(last[0],start[0]))>28) candidate=false;
        }
        int End(std::uint32_t i,Point p,std::uint32_t ms) {
            if(!active) {Reset();return 0;}
            for(int k=0;k<2;++k) if(id[k]==i&&!up[k]) {
                Move(i,p);
                if(!up[0]&&!up[1]) firstUp=ms;
                up[k]=true;
            }
            if(!up[0]||!up[1]) return 0;
            int result=!bad&&ms-joined<=1000&&ms-firstUp<=350?
                Direction(Delta(last[0],start[0]),Delta(last[1],start[1]),36.f):0;
            Reset();return result;
        }
    };
}
