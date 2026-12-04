#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

namespace MeshPicking
{
    struct Vec { float x{},y{},z{}; };
    struct Vertex { Vec p; float u{},v{}; };
    struct Hit { float u{},v{},depth=std::numeric_limits<float>::infinity(); };
    inline Vec Sub(Vec a,Vec b) { return {a.x-b.x,a.y-b.y,a.z-b.z}; }
    inline Vec Cross(Vec a,Vec b) { return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x}; }
    inline float Dot(Vec a,Vec b) { return a.x*b.x+a.y*b.y+a.z*b.z; }
    inline bool Finite(Vec p) { return std::isfinite(p.x)&&std::isfinite(p.y)&&std::isfinite(p.z); }
    inline float Half(std::uint16_t v) {
        const unsigned exp=(v>>10)&31, frac=v&1023;
        const float a=exp==31?(frac?std::numeric_limits<float>::quiet_NaN():std::numeric_limits<float>::infinity()):
            exp==0?std::ldexp(float(frac),-24):std::ldexp(float(1024+frac),int(exp)-25);
        return v&0x8000?-a:a;
    }
    inline bool Decode(const std::uint8_t* data,std::size_t bytes,std::size_t stride,std::size_t uvOffset,bool full,
        std::size_t count,std::vector<Vertex>& out) {
        out.clear();
        const std::size_t posBytes=full?12:6;
        if(!data||!count||count>8192||stride<posBytes||stride>64||uvOffset<posBytes||uvOffset>stride || stride-uvOffset<4||count>bytes/stride) return false;
        out.reserve(count);
        for(std::size_t i=0;i<count;++i) {
            const auto* p=data+i*stride;
            Vertex a{};
            if(full) {float xyz[3];std::memcpy(xyz,p,12);a.p={xyz[0],xyz[1],xyz[2]};}
            else {std::uint16_t xyz[3];std::memcpy(xyz,p,6);a.p={Half(xyz[0]),Half(xyz[1]),Half(xyz[2])};}
            std::uint16_t uv[2];std::memcpy(uv,p+uvOffset,4);a.u=Half(uv[0]);a.v=Half(uv[1]);
            if(!Finite(a.p)||!std::isfinite(a.u)||!std::isfinite(a.v)||a.u<-.01f||a.u>1.01f||a.v<-.01f||a.v>1.01f) {out.clear();return false;}
            out.push_back(a);
        }
        return true;
    }
    struct Point2 {float x{},y{};};
    inline float SegmentDistance2(Point2 p,Point2 a,Point2 b) {
        const float dx=b.x-a.x,dy=b.y-a.y,l=dx*dx+dy*dy;
        const float t=l>1e-8f?std::clamp(((p.x-a.x)*dx+(p.y-a.y)*dy)/l,0.f,1.f):0.f;
        const float x=p.x-a.x-t*dx,y=p.y-a.y-t*dy;return x*x+y*y;
    }
    inline float TriangleDistance2(Point2 p,Point2 a,Point2 b,Point2 c) {
        auto cross=[](Point2 x,Point2 y,Point2 z){return (y.x-x.x)*(z.y-x.y)-(y.y-x.y)*(z.x-x.x);};
        const float area=cross(a,b,c),u=cross(a,b,p),v=cross(b,c,p),w=cross(c,a,p);
        if(std::abs(area)>1e-5f && ((u>=0&&v>=0&&w>=0)||(u<=0&&v<=0&&w<=0))) return 0.f;
        return std::min({SegmentDistance2(p,a,b),SegmentDistance2(p,b,c),SegmentDistance2(p,c,a)});
    }
    inline int LockSurface(float pin2,float lock2,float tolerance,bool pinOwned,bool lockOwned) {
        if(pin2<=tolerance*tolerance && (lock2>tolerance*tolerance || pin2<=lock2 || pin2<=100.f))
            return pinOwned?1:2;
        if(lock2<=tolerance*tolerance) return lockOwned?1:3;
        return 1;
    }
    // Ray/triangle intersection in local or world space; closest valid surface wins.
    // UVs use the actual barycentric weights, not screen-space interpolation.
    inline bool Triangle(Vec origin,Vec dir,const Vertex& a,const Vertex& b,const Vertex& c,Hit& hit) {
        if(!Finite(origin)||!Finite(dir)||!Finite(a.p)||!Finite(b.p)||!Finite(c.p)) return false;
        const Vec e1=Sub(b.p,a.p),e2=Sub(c.p,a.p),p=Cross(dir,e2);
        const float det=Dot(e1,p);
        if(!std::isfinite(det)||std::abs(det)<1e-9f) return false;
        const Vec t=Sub(origin,a.p),q=Cross(t,e1);
        const float w1=Dot(t,p)/det,w2=Dot(dir,q)/det,d=Dot(e2,q)/det,w0=1-w1-w2;
        if(!std::isfinite(d)||!std::isfinite(w1)||!std::isfinite(w2)||w0<0||w1<0||w2<0||d<=.001f||d>=hit.depth) return false;
        const float u=w0*a.u+w1*b.u+w2*c.u,v=w0*a.v+w1*b.v+w2*c.v;
        if(!std::isfinite(u)||!std::isfinite(v)||u<-.0001f||u>1.0001f||v<-.0001f||v>1.0001f) return false;
        hit={std::clamp(u,0.f,1.f),std::clamp(v,0.f,1.f),d};return true;
    }
}
