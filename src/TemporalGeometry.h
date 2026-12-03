#pragma once
#include "MeshPicking.h"
#include <array>
#include <cmath>
namespace TemporalGeometry {
    struct Corner {float x{},y{},depth{};};
    using Quad=std::array<Corner,4>; // TL TR BR BL, top-down normalized display
    inline bool Valid(const Quad& q) {
        float area=0,sign=0;
        for(unsigned i=0;i<4;++i) {
            const auto& a=q[i];const auto& b=q[(i+1)%4];const auto& c=q[(i+2)%4];
            if(!std::isfinite(a.x)||!std::isfinite(a.y)||!std::isfinite(a.depth)||
                a.depth<=.01f||a.x<0||a.x>1||a.y<0||a.y>1) return false;
            const float cross=(b.x-a.x)*(c.y-b.y)-(b.y-a.y)*(c.x-b.x);
            if(!std::isfinite(cross)||std::abs(cross)<.00001f) return false;
            if(i==0) sign=cross;else if(sign*cross<=0) return false;
            area+=a.x*b.y-b.x*a.y;
        }
        return std::abs(area)*.5f>=.005f && std::abs(area)*.5f<=.95f;
    }
    // Only use a real UV rectangle that lies on an affine plane. Reject curved
    // screens, duplicate conflicting corners, and arbitrary non-screen meshes.
    inline bool PlanarCorners(const std::vector<MeshPicking::Vertex>& vertices,
        std::array<MeshPicking::Vec,4>& out) {
        using namespace MeshPicking;
        if(vertices.size()<4||vertices.size()>256) return false;
        constexpr float uv[4][2]={{0,0},{1,0},{1,1},{0,1}};
        bool found[4]{};
        for(const auto& v:vertices) {
            if(!Finite(v.p)||!std::isfinite(v.u)||!std::isfinite(v.v)) return false;
            for(unsigned i=0;i<4;++i) {
                if(std::abs(v.u-uv[i][0])>.002f||std::abs(v.v-uv[i][1])>.002f) continue;
                if(found[i] && Dot(Sub(v.p,out[i]),Sub(v.p,out[i]))>.0001f) return false;
                out[i]=v.p;found[i]=true;
            }
        }
        for(bool f:found) if(!f) return false;
        const auto u=Sub(out[1],out[0]),v=Sub(out[3],out[0]);
        const float extent=std::max(Dot(u,u),Dot(v,v));
        if(!std::isfinite(extent)||extent<.0001f) return false;
        for(const auto& a:vertices) {
            Vec expect{out[0].x+a.u*u.x+a.v*v.x,out[0].y+a.u*u.y+a.v*v.y,out[0].z+a.u*u.z+a.v*v.z};
            const auto delta=Sub(a.p,expect);
            if(Dot(delta,delta)>extent*.0001f) return false;
        }
        return true;
    }
}
