"""SF2 reader: flattens a preset into zones with absolute generator values."""
import struct
from collections import namedtuple
import numpy as np
Sample=namedtuple("Sample","name start end ls le rate root corr link type")
DEF={8:13500,9:0,17:0,21:-12000,22:0,23:-12000,24:0,25:-12000,26:-12000,27:-12000,28:-12000,29:0,30:-12000,33:-12000,34:-12000,35:-12000,36:-12000,37:0,38:-12000,48:0,51:0,52:0,54:0,56:100,57:0,58:-1}
ABS={0,1,2,3,4,12,43,44,45,46,47,50,54,57,58}   # instrument level only
class SF2:
    def __init__(s,path):
        d=open(path,"rb").read(); c={}
        def walk(o,e):
            while o<e-8:
                i=d[o:o+4]; n=struct.unpack_from("<I",d,o+4)[0]
                if i in(b"RIFF",b"LIST"): walk(o+12,o+8+n)
                else: c.setdefault(i.decode("latin1"),(o+8,n))
                o+=8+n+(n&1)
        walk(0,len(d))
        rd=lambda k,f:[struct.unpack_from(f,d,c[k][0]+i) for i in range(0,c[k][1],struct.calcsize(f))]
        s.pcm=np.frombuffer(d,np.int16,c["smpl"][1]//2,c["smpl"][0])
        s.shdr=[Sample(a[0].split(b"\0")[0].decode("latin1"),*a[1:]) for a in rd("shdr","<20sIIIIIBbHH")][:-1]
        ph,pb,pg=rd("phdr","<20sHHHIII"),rd("pbag","<HH"),rd("pgen","<HH")
        ih,ib,ig=rd("inst","<20sH"),rd("ibag","<HH"),rd("igen","<HH")
        s.presets={(p[2],p[1]):s.zones(pb,pg,p[3],q[3],41) for p,q in zip(ph,ph[1:])}
        s.names={(p[2],p[1]):p[0].split(b"\0")[0].decode("latin1") for p in ph[:-1]}
        s.inst=[s.zones(ib,ig,a[1],b[1],53) for a,b in zip(ih,ih[1:])]
    @staticmethod
    def zones(bag,gen,a,b,term):
        g0={}; out=[]
        for i in range(a,b):
            g={}
            for k,v in gen[bag[i][0]:bag[i+1][0]]: g[k]=(v&255,v>>8) if k in(43,44) else (v if k in(41,53,54,57,58,46,47) else v-65536*(v>32767))
            if term in g: out.append({**g0,**g})
            elif i==a: g0=g
        return out
    def flat(s,bank,prog):
        out=[]
        for p in s.presets[bank,prog]:
            pk,pv=p.get(43,(0,127)),p.get(44,(0,127))
            for z in s.inst[p[41]]:
                k,v=z.get(43,(0,127)),z.get(44,(0,127))
                k=(max(k[0],pk[0]),min(k[1],pk[1])); v=(max(v[0],pv[0]),min(v[1],pv[1]))
                if k[0]>k[1] or v[0]>v[1]: continue
                g={i:z.get(i,DEF.get(i,0))+(0 if i in ABS else p.get(i,0)) for i in set(DEF)|set(z)|set(p) if i not in(41,43,44,53)}
                g["key"],g["vel"],g["smp"]=k,v,z[53]; out.append(g)
        return out
