"""Mini sistema operativo sobre Unicorn: corre el codigo real del kernel y del user del V2000 con los servicios
SCI_* simulados (hilos, señales, memoria). La RAM inicial sale de ejecutar el descompresor del propio kernel."""
import struct,collections
from unicorn import *
from unicorn.arm_const import *
REGS=[UC_ARM_REG_R0,UC_ARM_REG_R1,UC_ARM_REG_R2,UC_ARM_REG_R3,UC_ARM_REG_R4,UC_ARM_REG_R5,UC_ARM_REG_R6,UC_ARM_REG_R7,UC_ARM_REG_R8,UC_ARM_REG_R9,UC_ARM_REG_R10,UC_ARM_REG_R11,UC_ARM_REG_R12,UC_ARM_REG_SP,UC_ARM_REG_LR,UC_ARM_REG_PC,UC_ARM_REG_CPSR]
STOP=0x9f000000
class Th: pass
class Emu:
    def __init__(s,kernel,user,ram,log=False):
        s.log=log; s.trace=[]
        uc=s.uc=Uc(UC_ARCH_ARM,UC_MODE_ARM); 
        uc.ctl_set_cpu_model(UC_CPU_ARM_CORTEX_A15)
        uc.mem_map(0x80000000,0x3000000); uc.mem_write(0x80a05e00,kernel)
        uc.mem_write(0x81700000,ram)
        uc.mem_map(0x88000000,0x1000000); uc.mem_write(0x88000000,user)
        uc.mem_map(0x90000000,0x4000000); uc.mem_map(0x9f000000,0x1000)
        s.heap=0x90000000; s.stk=0x93000000; s.blocks={}
        s.threads=[]; s.cur=None; s.tick=1000; s.events={}; s.nid=0x5000; s.hooks={}
        uc.hook_add(UC_HOOK_CODE,s._code)      # en cada instruccion: con ganchos por direccion, emu_stop() para tarde
        uc.hook_add(UC_HOOK_MEM_INVALID,s._bad)
        s.err=None
    # --- util
    def r(s,i): return s.uc.reg_read(REGS[i])
    def w(s,i,v): s.uc.reg_write(REGS[i],v&0xffffffff)
    def u32(s,a): return struct.unpack('<I',s.uc.mem_read(a,4))[0]
    def p32(s,a,v): s.uc.mem_write(a,struct.pack('<I',v&0xffffffff))
    def rd(s,a,n): return bytes(s.uc.mem_read(a,n))
    def cstr(s,a,n=200):
        try: b=s.rd(a,n)
        except Exception: return None
        return b.split(b'\0')[0].decode('latin1')
    def sarg(s,i): return s.u32(s.r(13)+4*i)
    def alloc(s,n,why=''):
        a=s.heap; s.heap+=(n+0x4f)&~0x1f; s.uc.mem_write(a,b'\0'*n); s.blocks[a]=(n,why); return a
    def hook(s,a,f):
        s.hooks[a&~1]=f
    def ret(s,v=None):
        if v is not None: s.w(0,v)
        lr=s.r(14); cp=s.uc.reg_read(UC_ARM_REG_CPSR)
        cp=(cp|0x20) if lr&1 else cp&~0x20
        s.uc.reg_write(UC_ARM_REG_CPSR,cp); s.uc.reg_write(UC_ARM_REG_PC,lr)   # lr con bit0
    def _bad(s,uc,t,a,sz,v,d): s.err=f'mem invalida {a:#x} pc={s.r(15):#x} lr={s.r(14):#x} hilo={s.cur and s.cur.name}'; return False
    def _code(s,uc,a,sz,d):
        f=s.hooks.get(a)
        if f: f(s)
    # --- hilos
    def thread(s,name,entry,args=(),stk=0x8000):
        t=Th(); t.name=name; t.id=s.nid; s.nid+=1; top=s.stk+stk-0x100; s.stk+=stk
        t.ctx=[0]*17; t.ctx[13]=top; t.ctx[14]=STOP|1; t.ctx[15]=entry&~1; t.ctx[16]=0x13|(0x20 if entry&1 else 0)
        for i,x in enumerate(args[:4]): t.ctx[i]=x&0xffffffff
        for i,x in enumerate(args[4:]): s.p32(top+4*i,x)
        t.wait=None; t.q=collections.deque(); t.ev=0; t.done=False; t.ready=True; t.result=None
        s.threads.append(t); return t
    def save(s): s.cur.ctx=[s.uc.reg_read(x) for x in REGS]
    def load(s,t):
        cp=t.ctx[16]
        s.uc.reg_write(UC_ARM_REG_CPSR,cp)
        for i in range(15): s.uc.reg_write(REGS[i],t.ctx[i])
    def block(s,cond,val=None):
        # el hilo queda esperando; al cumplirse cond() se pone val() en r0 y vuelve a lr
        s.cur.wait=(cond,val); s.uc.emu_stop()
    def run(s,main=None,steps=4000,insn=3_000_000):
        for _ in range(steps):
            t=None
            for x in s.threads:
                if x.done or not x.ready: continue
                if x.wait is None or x.wait[0](): t=x; break
            if t is None: return 'todos esperando'
            s.cur=t; s.load(t); pc=t.ctx[15]
            if t.wait:
                val=t.wait[1]; t.wait=None
                if val is not None: s.w(0,val() if callable(val) else val)
                lr=t.ctx[14]; pc=lr&~1
                th=lr&1
            else: th=(t.ctx[16]>>5)&1
            s.stopped=False
            try: s.uc.emu_start(pc|(1 if th else 0),STOP,count=insn)
            except UcError as e: raise RuntimeError(f'{e} {s.err} pc={s.r(15):#x} lr={s.r(14):#x} hilo={t.name}')
            s.save()
            if s.r(15)&~1==STOP: t.done=True; t.result=s.r(0)
            elif t.wait is None and not getattr(s,'yielded',False): raise RuntimeError(f'limite de instrucciones hilo={t.name} pc={s.r(15):#x}')
            # rotar para equidad
            s.threads.remove(t); s.threads.append(t)
            if main is not None and main.done: return main.result
        return 'pasos agotados'
    def call(s,f,*args,steps=4000):
        pila,n0=s.stk,len(s.threads)
        t=s.thread(f'call_{f:x}',f,args); s.threads.remove(t); s.threads.insert(0,t)
        r=s.run(t,steps); 
        if not t.done: raise RuntimeError(f'{f:#x} no termino: {r}; '+', '.join(f'{x.name}:{"done" if x.done else x.wait is not None}' for x in s.threads))
        s.threads.remove(t)
        if len(s.threads)==n0: s.stk=pila      # no nacio ningun hilo: reusar la pila
        return t.result
    def say(s,*a):
        t=' '.join(str(x) for x in a); s.trace.append(t)
        if s.log: print(f'[{s.cur.name if s.cur else "-"}]',t)
    def fmt(s,f,args):
        import re
        out='';i=0;k=0
        for g in re.finditer(r'%(-?\d*)l?([dxXuspc%])',f):
            out+=f[i:g.start()]; i=g.end()
            if g.group(2)=='%': out+='%'; continue
            v=args(k); k+=1
            c=g.group(2)
            out+= str(v-(1<<32) if v>>31 else v) if c in 'd' else f'{v:x}' if c in 'xXp' else str(v) if c=='u' else (s.cstr(v) or f'<{v:x}>') if c=='s' else chr(v&255)
        return out+f[i:]
