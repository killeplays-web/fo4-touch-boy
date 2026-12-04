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
    // Raw client coordinates: independent of the Pip-Boy's projected mesh.
    inline bool InspectEdge(Point p,float width,float height) {
        if(!Valid(p)||!std::isfinite(width)||!std::isfinite(height)||width<=0||height<=0||
            p.x<0||p.x>width||p.y<0||p.y>height) return false;
        const float band=.10f*std::min(width,height);
        return p.x<=band||p.x>=width-band||p.y<=band;
    }
    inline bool InspectBackTap(Point start,Point end,float width,float height,std::uint32_t elapsed) {
        return elapsed<=350 && InspectEdge(start,width,height) && InspectEdge(end,width,height) &&
            Length(Delta(end,start))<=12.f;
    }
    inline bool BottomEdge(Point p,float height) {
        return Valid(p)&&std::isfinite(height)&&height>0&&p.y>=height*.96f&&p.y<=height;
    }
    inline bool CloseSwipe(Point start,Point end,float height) {
        if(!BottomEdge(start,height)||!Valid(end)||end.y<0) return false;
        const float up=start.y-end.y;
        return up>=height*.33f&&up>=1.5f*std::abs(end.x-start.x);
    }
    inline constexpr float kSwipeThreshold=26.f;
    inline int SingleDirection(Point d,float threshold=kSwipeThreshold) {
        if(!Valid(d)||std::abs(d.x)<threshold||std::abs(d.x)<1.35f*std::abs(d.y)) return 0;
        return d.x<0?1:-1;
    }
    inline int Direction(Point a,Point b,float threshold=kSwipeThreshold) {
        if(!Valid(a)||!Valid(b)||a.x*b.x<=0) return 0;
        const float ax=std::abs(a.x),bx=std::abs(b.x);
        if(ax<threshold||bx<threshold||!SingleDirection({(a.x+b.x)*.5f,(a.y+b.y)*.5f},threshold)) return 0;
        if(std::abs(a.x-b.x)>std::max(24.f,.50f*std::max(ax,bx))||
            std::abs(a.y-b.y)>std::max(48.f,.85f*std::max(ax,bx))) return 0;
        return a.x<0?1:-1;
    }
    // Rendering tolerance is deliberately independent of the release threshold.
    // WM_POINTER delivers the two contacts separately; an incoherent sample
    // holds the last coherent visual position instead of resetting the page.
    enum class PairVisual { hold, neutral, track };
    inline PairVisual VisualDelta(Point a,Point b,float& x) {
        x=0.f;
        if(!Valid(a)||!Valid(b)) return PairVisual::hold;
        if(Length(a)<8.f && Length(b)<8.f) return PairVisual::neutral;
        if(!Direction(a,b,8.f)) return PairVisual::hold;
        x=(a.x+b.x)*.5f;
        return PairVisual::track;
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
            if(!candidate||active||id[0]==i||!Valid(p)||ms-started>280||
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
            int result=!bad&&ms-joined<=1000&&ms-firstUp<=280?
                Direction(Delta(last[0],start[0]),Delta(last[1],start[1])):0;
            Reset();return result;
        }
    };
}
