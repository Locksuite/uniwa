"""Servicios del sistema operativo del kernel V05 (SCI_*), simulados."""
from emu import *
A5=dict(mallocex=0x810e339c,alloc1=0x810e35a8,alloc2=0x810e30f4,free=0x810e3706,free2=0x810e36ce,ident=0x810e0a7e,send=0x810df500,getsig=0x810deba0,
 getev=0x810e1278,setev=0x810e1234,trace=0x810e795e,traceid=0x810e7a88,mcreate=0x810e1e7c,mdel=0x810e1fa8,mget=0x810e20b2,mput=0x810e217a,
 gcreate=0x810df184,gdel=0x810df3dc,gget=0x810df2ca,gset=0x810df24a,assert1=0x810e52b2,assert2=0x810e6f56,assertmsg=0x810e6eae,
 tcreate=0x810dffec,tresume=0x810e0bca,tterm=0x810e0bfa,tdel=0x810de58c,tick=0x810e2a0a,sleep=0x810e11f6,lock=0x810de8dc,unlock=0x810de88c)
def install(e,A=A5):
    h=lambda k,f: e.hook(A[k],f)
    def mex(e): n=e.r(0); a=e.alloc(n,(e.cstr(e.r(2)),e.r(3))); e.ret(a)
    def al(e): n=e.r(0); a=e.alloc(n,(e.cstr(e.r(1)),e.r(2))); e.ret(a)
    def fr(e): e.blocks.pop(e.r(0),None); e.ret(0)
    h('mallocex',mex); h('alloc1',al); h('alloc2',al); h('free',fr); h('free2',fr)
    h('ident',lambda e:e.ret(e.cur.id))
    def th(i): return next((t for t in e.threads if t.id==i),None)
    e.svc_ids={}
    def send(e):
        sig,tid=e.r(0),e.r(1); t=th(e.svc_ids.get(tid,tid))
        w=struct.unpack('<HH',e.rd(sig,4)); n=max(0x14,min(w[1],0x60))
        e.say(f'SendSignal {w[0]:#x} tam={w[1]:#x} -> tarea {tid:#x} ({t.name if t else "?"}) cuerpo+0xC:',[hex(x) for x in struct.unpack(f'<{(n-0xc)//4}I',e.rd(sig+0xc,(n-0xc)//4*4))])
        if t: t.q.append(sig)
        e.ret(0)
    h('send',send)
    def gs(e):
        t=e.cur; e.block(lambda:len(t.q)>0,lambda:t.q.popleft())
    h('getsig',gs)
    def se(e):
        t=th(e.r(0)); 
        if t: t.ev|=e.r(1)
        e.ret(0)
    h('setev',se)
    def ge(e):
        t=e.cur; mask=e.r(1); act=e.r(3)
        def v(): e.p32(act,t.ev&mask); t.ev&=~mask; return 0
        e.block(lambda:t.ev&mask,v)
    h('getev',ge)
    def tr(e):
        f=e.cstr(e.r(0),300); 
        a=lambda k: e.r(k+1) if k<3 else e.sarg(k-3)
        e.say('LOG:',e.fmt(f,a)); e.ret(0)
    h('trace',tr); h('traceid',lambda e:e.ret(0))
    e.objs=[0x7000]; e.grp={}
    def mk(e): e.objs[0]+=1; e.ret(e.objs[0])
    for k in('mcreate',): h(k,mk)
    for k in('mdel','mget','mput','lock','unlock','tresume','tterm','tdel'): h(k,lambda e:e.ret(0))
    def gc(e): e.objs[0]+=1; e.grp[e.objs[0]]=0; e.ret(e.objs[0])
    h('gcreate',gc); h('gdel',lambda e:e.ret(0))
    def gset(e):
        g,fl,op=e.r(0),e.r(1),e.r(2); e.grp[g]=e.grp.get(g,0)&fl if op in(2,3) else e.grp.get(g,0)|fl; e.ret(0)
    h('gset',gset)
    def gget(e):
        g,fl,op,act=e.r(0),e.r(1),e.r(2),e.r(3); 
        need=(lambda: e.grp.get(g,0)&fl==fl) if op in(2,3) else (lambda: e.grp.get(g,0)&fl)
        def v():
            x=e.grp[g]&fl; e.p32(act,x)
            if op in(1,3): e.grp[g]&=~fl
            return 0
        e.block(need,v)
    h('gget',gget)
    def asr(e): raise_=f'ASSERT {e.cstr(e.r(0))} {e.cstr(e.r(1))}:{e.r(2)}'; e.say(raise_); e.err=raise_; e.uc.emu_stop(); e.w(15,0x9e000000)
    h('assert1',asr); h('assert2',asr)
    def am(e): e.say('ASSERTMSG',e.cstr(e.r(0))); e.ret(e.r(0))
    h('assertmsg',am)
    def tc(e):
        name=e.cstr(e.r(0)); entry=e.r(2); argc=e.r(3); argv=e.sarg(0); st=e.sarg(1); q=e.sarg(2); pr=e.sarg(3)
        t=e.thread(name,entry,(argc,argv),max(st,0x4000)+0x1000); e.say(f'CreateThread {name} entrada={entry:#x} pila={st:#x} cola={q} prio={pr}'); e.ret(t.id)
    h('tcreate',tc)
    h('tick',lambda e:(setattr(e,'tick',e.tick+1),e.ret(e.tick)))
    def sl(e):
        until=e.tick+1; e.tick+=e.r(0); e.ret(0)
    h('sleep',sl)
