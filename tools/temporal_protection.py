#!/usr/bin/env python3
"""Offline SDR protection experiment, NOT a MAKO plugin.
Use manually aligned real/generated/real PPM frames and explicit geometry samples.
No runtime files, configuration, GPU imports or frame-generation policy changes.
"""
import argparse
import json
import math
import re
from pathlib import Path

def read_ppm(path):
    with open(path, "rb") as f:
        if f.readline().strip() != b"P6":
            raise ValueError("need binary P6 PPM")
        w, h = map(int, f.readline().split())
        if not 0 < w <= 4096 or not 0 < h <= 4096 or f.readline().strip() != b"255":
            raise ValueError("invalid PPM extent/range")
        data = f.read(w*h*3+1)
        if len(data) != w*h*3:
            raise ValueError("invalid pixel count")
        return w,h,data

def write_ppm(path,w,h,data):
    Path(path).write_bytes(f"P6\n{w} {h}\n255\n".encode()+data)

def parse_log(path):
    pat = re.compile(r"temporal geometry: v1 session=(\d+) sample=(\d+) tick=(\d+) epoch=(\d+) slide=(\d+) fraction=([-\d.]+) recede=([-\d.]+) q=(\S+)")
    rows=[]
    for line in Path(path).read_text(errors="replace").splitlines():
        m=pat.search(line)
        if m:
            session,sample,tick,epoch,slide=map(int,m.groups()[:5])
            q=[[float(x) for x in p.split(",")] for p in m[8].split(";")]
            if valid(q):
                rows.append(dict(session=session,sample=sample,tick=tick,epoch=epoch,
                    slide=slide,fraction=float(m[6]),recede=float(m[7]),quad=q))
    return rows

def valid(q):
    if len(q)!=4 or any(len(p)!=3 or not all(math.isfinite(x) for x in p) or not (0<=p[0]<=1 and 0<=p[1]<=1 and p[2]>.01) for p in q):
        return False
    crosses=[]
    area=0
    for i,a in enumerate(q):
        b,c=q[(i+1)%4],q[(i+2)%4]
        crosses.append((b[0]-a[0])*(c[1]-b[1])-(b[1]-a[1])*(c[0]-b[0]))
        area+=a[0]*b[1]-b[0]*a[1]
    return .005<=abs(area)/2<=.95 and (min(crosses)>1e-5 or max(crosses)<-1e-5)

def interpolate(a,b,t):
    # Linear projected homogeneous coordinates are a hypothesis, not measured pose.
    return [[((1-t)*p[j]*p[2]+t*q[j]*q[2])/((1-t)*p[2]+t*q[2]) for j in (0,1)]+[(1-t)*p[2]+t*q[2]] for p,q in zip(a,b)]

def barycentric(x,y,a,b,c):
    d=(b[1]-c[1])*(a[0]-c[0])+(c[0]-b[0])*(a[1]-c[1])
    if abs(d)<1e-12: return None
    u=((b[1]-c[1])*(x-c[0])+(c[0]-b[0])*(y-c[1]))/d
    v=((c[1]-a[1])*(x-c[0])+(a[0]-c[0])*(y-c[1]))/d
    w=1-u-v
    return (u,v,w) if min(u,v,w)>=-1e-8 else None

def map_point(x,y,target,source):
    uv=((0,0),(1,0),(1,1),(0,1))
    for tri in ((0,1,2),(0,2,3)):
        weights=barycentric(x,y,*(target[i] for i in tri))
        if weights is None: continue
        inv=[w/target[i][2] for w,i in zip(weights,tri)]
        total=sum(inv)
        if total<=0: return None
        weights=[v/total for v in inv]
        u,v=[sum(w*uv[i][j] for w,i in zip(weights,tri)) for j in (0,1)]
        # Inset avoids bezel edges; there is no visibility/occlusion mask yet.
        if not (.025<=u<=.975 and .025<=v<=.975): return None
        depth=sum(w*source[i][2] for w,i in zip(weights,tri))
        return tuple(sum(w*source[i][j]*source[i][2] for w,i in zip(weights,tri))/depth for j in (0,1))
    return None

def protect(w,h,real_a,generated,real_b,a,b,t=.5):
    if not (0<=t<=1 and valid(a) and valid(b)): raise ValueError("invalid geometry")
    if max(math.hypot(p[0]-q[0],p[1]-q[1]) for p,q in zip(a,b))>.025:
        return generated,0
    target=interpolate(a,b,t)
    if not valid(target): return generated,0
    src,source=(real_a,a) if t<.5 else (real_b,b)
    out=bytearray(generated);n=0
    # Only visit the tight bounding region. Nearest sampling deliberately
    # avoids averaging two different text strings. This is an offline reference.
    xmin=max(0,int(min(p[0] for p in target)*w))
    xmax=min(w,math.ceil(max(p[0] for p in target)*w))
    ymin=max(0,int(min(p[1] for p in target)*h))
    ymax=min(h,math.ceil(max(p[1] for p in target)*h))
    for y in range(ymin,ymax):
        for x in range(xmin,xmax):
            p=map_point((x+.5)/w,(y+.5)/h,target,source)
            if p is None: continue
            sx,sy=int(p[0]*w),int(p[1]*h)
            if 0<=sx<w and 0<=sy<h:
                i=(y*w+x)*3;j=(sy*w+sx)*3
                out[i:i+3]=src[j:j+3];n+=1
    return bytes(out),n

def mae(a,b):
    return sum(abs(x-y) for x,y in zip(a,b))/len(a)

def self_test():
    q=[[.2,.2,1],[.8,.2,1],[.8,.8,1],[.2,.8,1]]
    w=h=20
    a=bytes([0,255,0])*(w*h);b=bytes([255,0,0])*(w*h);g=bytes([30,30,30])*(w*h)
    out,n=protect(w,h,a,g,b,q,q,.5)
    assert n>0 and out[:3]==g[:3] and out[(10*w+10)*3:(10*w+10)*3+3]==b[:3]
    moved=[[p[0]+.1,p[1],p[2]] for p in q]
    assert protect(w,h,a,g,b,q,moved)==(g,0)
    assert not valid([q[0],q[2],q[1],q[3]])
    print("offline protection tests passed")

def main():
    p=argparse.ArgumentParser(description=__doc__)
    sub=p.add_subparsers(dest="cmd",required=True)
    ex=sub.add_parser("extract");ex.add_argument("log");ex.add_argument("output")
    sub.add_parser("self-test")
    run=sub.add_parser("protect")
    for name in ("a","generated","b","geometry","output"): run.add_argument(name)
    run.add_argument("--t",type=float,default=.5)
    run.add_argument("--reference",help="optional aligned real high-FPS reference PPM")
    args=p.parse_args()
    if args.cmd=="self-test": self_test();return
    if args.cmd=="extract":
        rows=parse_log(args.log);Path(args.output).write_text(json.dumps(rows,indent=2))
        print(f"{len(rows)} input-time samples; not presentation-aligned");return
    w,h,a=read_ppm(args.a);wg,hg,g=read_ppm(args.generated);wb,hb,b=read_ppm(args.b)
    if (w,h)!=(wg,hg) or (w,h)!=(wb,hb): raise ValueError("extent mismatch")
    q=json.loads(Path(args.geometry).read_text())
    out,n=protect(w,h,a,g,b,q["a"],q["b"],args.t)
    write_ppm(args.output,w,h,out)
    print(f"replaced {n} pixels; offline, not a live MAKO integration")
    if args.reference:
        wr,hr,ref=read_ppm(args.reference)
        if (wr,hr)!=(w,h): raise ValueError("reference extent mismatch")
        print(f"whole-frame RGB MAE before={mae(g,ref):.3f} after={mae(out,ref):.3f}")

if __name__=="__main__": main()
