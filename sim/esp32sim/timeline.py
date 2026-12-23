#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Readable timeline of the emulated board's motors, drivers, magnets and pieces.

    timeline.py FILE.tl [FILE.log] [--from SECONDS] [--to SECONDS]

Driver registers are decoded (TMC2209 datasheet rev 1.09) and shown only when a
value changes. With the console log, the Bluetooth commands appear as ">>>".
"""
import sys,re
A=[a for a in sys.argv[1:] if not a.startswith('--')]
def opt(n,d):
    return float(sys.argv[sys.argv.index(n)+1]) if n in sys.argv else d
t0,t1=opt('--from',0),opt('--to',1e9); A=[a for a in A if not re.fullmatch(r'[\d.]+',a)]
RS=0.11
def amps(cs,vs): return (cs+1)/32*(0.18 if vs else 0.325)/(RS+0.02)/1.41421*1000
class M:
    def __init__(s): s.r={0:0x41,0x6c:0x10000053}; s.shown={}
    def facts(s):
        g,c=s.r.get(0,0),s.r.get(0x6c,0); h=s.r.get(0x10,0); vs=c>>17&1
        f={'mode':'SpreadCycle' if g&4 else 'StealthChop','microsteps':1<<(8-min(c>>24&15,8)),'interpolate':c>>28&1,'toff':c&15,'blank':c>>15&3,'hstrt':c>>4&7,'hend':c>>7&15}
        if 0x10 in s.r: f['run_mA']=round(amps(h>>8&31,vs)); f['hold_mA']=round(amps(h&31,vs)); f['hold_delay']=h>>16&15
        for a,n in((0x11,'TPOWERDOWN'),(0x13,'TPWMTHRS'),(0x14,'TCOOLTHRS'),(0x40,'SGTHRS'),(0x42,'COOLCONF'),(0x22,'VACTUAL')):
            if a in s.r: f[n]=s.r[a]
        return f
m={1:M(),2:M()}; ev=[]; pend={}
def flush(now,force=False):
    for k in list(pend):
        if force or now-pend[k]>0.012:
            f=m[k].facts(); d={x:v for x,v in f.items() if m[k].shown.get(x)!=v}
            if d: ev.append((pend[k],'driver %d  '%k+'  '.join(f'{x}={v}' for x,v in d.items())))
            m[k].shown=f; del pend[k]
for l in open(A[0]):
    p=l.split(None,2)
    if len(p)<2: continue
    try: t=float(p[0])
    except ValueError: continue
    k=p[1]; r=p[2].strip() if len(p)>2 else ''
    flush(t)
    if k=='tmc':
        q=dict(x.split('=') for x in r.split()); i=int(q['m']); m[i].r[int(q['reg'],16)]=int(q['value'],16); pend[i]=t
    elif k in('sg','at'): continue
    elif k=='move':
        s=re.search(r'from=([\d.]+) .*pulses=(\S+) belt=(\S+) x=(\S+) y=(\S+) lost=(\d+)',r); st=float(s[1])
        ev.append((st,f'move {t-st:.2f}s  x {s[4]}  y {s[5]}  pulses {s[2]}  peak belt {s[3]} mm/s'+(f'  lost {s[6]}' if s[6]!='0' else '')))
    else: ev.append((t,k+' '+r))
flush(1e9,True)
if len(A)>1:
    for l in open(A[1],errors='replace'):
        s=re.search(r'\[script\] t=([\d.]+)s (.*)',l) or re.search(r'\[ble\] t=([\d.]+)s (.*)',l)
        if s and 'Analog' not in s[2]: ev.append((float(s[1]),'>>> '+s[2].strip()[:170]))
for t,x in sorted(ev,key=lambda e:e[0]):
    if t0<=t<=t1: print(f'{t:9.3f}  {x}')
