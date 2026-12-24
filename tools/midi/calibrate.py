#!/usr/bin/env python3
"""Compare the level of each program with FluidSynth and write the corrections for make_bank.py.

calibrate.py <font> <bank> <host engine> <trim.json>: run it with a bank built without --trim.
"""
import json, struct, sys, subprocess, ctypes as C
from multiprocessing import Pool
import numpy as np
FONT,BANK,ENGINE,OUT=sys.argv[1:5]; RATE=24000
L=C.CDLL("libfluidsynth.so.3"); L.new_fluid_settings.restype=L.new_fluid_synth.restype=C.c_void_p
def reference(prog,keys,ch):
    st=C.c_void_p(L.new_fluid_settings()); L.fluid_settings_setnum(st,b"synth.sample-rate",C.c_double(RATE)); L.fluid_settings_setnum(st,b"synth.gain",C.c_double(.5))
    for n in(b"synth.reverb.active",b"synth.chorus.active"): L.fluid_settings_setint(st,n,0)
    L.fluid_settings_setint(st,b"synth.dynamic-sample-loading",1); sy=C.c_void_p(L.new_fluid_synth(st)); L.fluid_synth_sfload(sy,FONT.encode(),1); L.fluid_synth_program_change(sy,ch,prog%128)
    r=[]
    for k in keys:
        a=np.zeros(2*RATE,np.int16); p=a.ctypes.data_as(C.c_void_p); L.fluid_synth_noteon(sy,ch,k,100); L.fluid_synth_write_s16(sy,RATE*3//4,p,0,2,p,1,2); L.fluid_synth_all_sounds_off(sy,ch); r.append(level(a[:RATE*3//2].reshape(-1,2)))
        L.fluid_synth_write_s16(sy,RATE//2,p,0,2,p,1,2)
    return r
def level(x): return 10*np.log10((x.astype(float)**2).sum(1).mean()+1e-2)
def job(a):
    p,zones=a; ch=9 if p==128 else 0; keys=[min(max((lo+hi)//2,lo),hi) if p==128 else int(np.clip((max(lo,28)+min(hi,100))/2,lo,hi)) for lo,hi in zones]
    ev="".join("%d %d %d\n%d %d %d %d\n%d %d %d 100\n%d %d 120 0\n"%(i*RATE*5//4,0xc0|ch,p&127 if p<128 else 0,i*RATE*5//4,0xb0|ch,91,0,i*RATE*5//4,0x90|ch,k,i*RATE*5//4+RATE*3//4,0xb0|ch) for i,k in enumerate(keys))
    x=np.frombuffer(subprocess.run([ENGINE,str(len(keys)*RATE*5//4)],input=ev.encode(),capture_output=True,check=True).stdout,np.int16).reshape(-1,2)
    e=[level(x[i*RATE*5//4:i*RATE*5//4+RATE*3//4]) for i in range(len(keys))]; return p,keys,[a-b for a,b in zip(e,reference(p,keys,ch))]
if __name__=="__main__":
    d=open(BANK,"rb").read(); zo=struct.unpack_from("<I",d,8)[0]; ix=struct.unpack_from("<130I",d,24); W=[]
    for p in range(129): W.append((p,sorted({struct.unpack_from("<BB",d,zo+40*i+32) for i in range(ix[p],ix[p+1])})))
    with Pool(8) as q: R=q.map(job,W)
    m=float(np.median([v for p,_,o in R for v in o])); T={}
    for (p,z),(_,_,o) in zip(W,R):
        for (lo,_),v in zip(z,o): T["%d:%d"%(p,lo)]=round(float(np.clip(m-v,-12,12)),1)
    a=np.array([v-m for p,_,o in R for v in o]); print("median offset %.1f dB, spread %.1f dB, beyond 12 dB: %d"%(m,a.std(),(abs(a)>12).sum())); json.dump(T,open(OUT,"w"),indent=0)
