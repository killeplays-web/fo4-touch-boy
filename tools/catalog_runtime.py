#!/usr/bin/env python3
"""Read-only MSVC x64 PE RTTI inventory for an owned Fallout4.exe.
No binary copies, executable contents or disassembly are emitted.
"""
import argparse, hashlib, json, struct
from pathlib import Path

CLASSES = ["LockpickingMenu","ExamineMenu","PipboyMenu","LoadingMenu","LevelUpMenu","BarterMenu","ContainerMenu","MainMenu","PauseMenu","TerminalMenu","ButtonBarMenu","Inventory3DManager","PipboyManager","NiCamera","MenuCursor","UI","WorkbenchMenuBase","GameMenuBase","NiControllerSequence","NiControllerManager","PlayerControls","BSInputEventReceiver","CursorMenu","ExamineConfirmMenu","MessageBoxMenu","CookingMenu"]
MENUS = set(CLASSES[:11]) | {'CursorMenu','ExamineConfirmMenu','MessageBoxMenu','CookingMenu','WorkbenchMenuBase','GameMenuBase'}
LOCK = {'advance':(0x106b200,19),'pin_delta':(0x106cdf0,26),'turn_input':(0x106d740,22),'cylinder_delta':(0x106d480,26),'turn_callsite':(0x106d801,30),'cylinder_clamp':(0x106d4b9,15),'animation_update':(0x106d6b0,24)}
GLOBALS = {'turn_speed':0x2f3ad08,'frame_delta':0x339f434,'open_angle':0x2f3ad20}
class PE:
    def __init__(self,b):
        self.b=b
        pe=self.u32(0x3c)
        if b[:2]!=b'MZ' or b[pe:pe+4]!=b'PE\0\0' or self.u16(pe+4)!=0x8664: raise ValueError('not x64 PE')
        count=self.u16(pe+6); opt=pe+24
        if self.u16(opt)!=0x20b: raise ValueError('not PE32+')
        self.base=self.u64(opt+24);self.size=self.u32(opt+56)
        self.sections=[]
        for n in range(count):
            o=opt+self.u16(pe+20)+40*n
            name=b[o:o+8].split(b'\0')[0].decode('ascii');vs,r,raw,f=struct.unpack_from('<4I',b,o+8);flags=self.u32(o+36)
            if f+raw>len(b): raise ValueError('truncated section')
            self.sections.append((name,r,vs,f,raw,flags))
    def u16(self,o):return struct.unpack_from('<H',self.b,o)[0]
    def u32(self,o):return struct.unpack_from('<I',self.b,o)[0]
    def u64(self,o):return struct.unpack_from('<Q',self.b,o)[0]
    def section(self,r,n=1):
        for sec in self.sections:
            _,start,vs,_,raw,_=sec
            if start<=r and n<=max(vs,raw)-(r-start):return sec
        return None
    def off(self,r,n=1):
        sec=self.section(r,n)
        if not sec or r-sec[1]+n>sec[4]:raise ValueError(f'unbacked RVA {r:#x}')
        return sec[3]+r-sec[1]
    def rva(self,o):
        for _,r,_,f,raw,_ in self.sections:
            if f<=o<f+raw:return r+o-f
        raise ValueError('offset outside sections')
    def hits(self,p,sec):
        _,_,_,f,raw,_=sec;end=f+raw;pos=f
        while (pos:=self.b.find(p,pos,end))>=0:
            yield pos;pos+=1
    def executable(self,r):
        s=self.section(r);return bool(s and s[5]&0x20000000)
    def fingerprint(self,r,n):
        o=self.off(r,n);return hashlib.sha256(self.b[o:o+n]).hexdigest()
    def tables(self,name):
        data=[s for s in self.sections if s[0] in ('.data','.rdata')]; rd=next(s for s in data if s[0]=='.rdata'); out=[]
        for sec in data:
            for pos in self.hits(b'.?AV'+name.encode()+b'@@\0',sec):
                if pos<sec[3]+16:continue
                td=self.rva(pos-16)
                for o in self.hits(struct.pack('<I',td),rd):
                    col=o-12
                    if col<rd[3] or col+24>rd[3]+rd[4]:continue
                    sig,sub,cd,t,ch,selfr=struct.unpack_from('<6I',self.b,col)
                    if sig!=1 or t!=td or selfr!=self.rva(col) or not self.section(ch,16):continue
                    for v in self.hits(struct.pack('<Q',self.base+selfr),rd):
                        if v%8 or v+8+8*5>rd[3]+rd[4]:continue
                        entries=[self.u64(v+8+8*n)-self.base for n in range(5)]
                        if not all(self.executable(r) for r in entries):continue
                        row={'subobject_offset':sub,'vtable_rva':hex(self.rva(v+8)),'col_rva':hex(selfr),'first_five_rvas':[hex(r) for r in entries]}
                        if name in MENUS and sub==0:row['advance_candidate_rva']=hex(entries[4])
                        out.append(row)
        return sorted(out,key=lambda x:(x['subobject_offset'],int(x['vtable_rva'],16)))
def main():
    ap=argparse.ArgumentParser(description=__doc__);ap.add_argument('exe',type=Path);ap.add_argument('--output',type=Path);ap.add_argument('--verify',type=Path);a=ap.parse_args()
    b=a.exe.read_bytes();pe=PE(b);digest=hashlib.sha256(b).hexdigest()
    result={'schema':1,'sha256':digest,'image_base':hex(pe.base),'size_of_image':hex(pe.size),'classes':{n:pe.tables(n) for n in CLASSES}}
    if digest=='fdcef37ac1230af6d0b0050eb2142b139ef3a867b37b9211fb6edfcc646072f8':
        result['lock_functions']={n:{'rva':hex(r),'length':length,'sha256':pe.fingerprint(r,length)} for n,(r,length) in LOCK.items()}
        result['lock_globals']={n:{'rva':hex(r),'section':pe.section(r,4)[0]} for n,r in GLOBALS.items()}
    if a.verify:
        if result!=json.loads(a.verify.read_text()):raise SystemExit('catalog mismatch')
        print('catalog verified');return
    s=json.dumps(result,indent=2)+'\n'
    if a.output:a.output.write_text(s)
    else:print(s,end='')
if __name__=='__main__':main()
