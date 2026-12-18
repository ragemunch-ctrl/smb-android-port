#!/usr/bin/env python3
"""Static x86 -> C translator for a PE32 executable."""
import struct, collections, capstone
from capstone import x86


class PE:
    def __init__(s, path):
        d = s.d = open(path, 'rb').read()
        pe = struct.unpack_from('<I', d, 0x3c)[0]
        n = struct.unpack_from('<H', d, pe+6)[0]
        opt = struct.unpack_from('<H', d, pe+20)[0]
        s.base = struct.unpack_from('<I', d, pe+52)[0]
        s.entry = s.base + struct.unpack_from('<I', d, pe+40)[0]
        s.sec = {}
        for i in range(n):
            o = pe+24+opt+40*i
            vs, va, rs, ro = struct.unpack_from('<IIII', d, o+8)
            s.sec[d[o:o+8].rstrip(b'\0').decode()] = (va+s.base, vs, d[ro:ro+min(rs, vs)])
        ta, _, s.code = s.sec['.text']
        s.t0, s.t1 = ta, ta+len(s.code)
        s.relocs = set()
        r = s.sec['.reloc'][2]
        o = 0
        while o+8 <= len(r):
            page, size = struct.unpack_from('<II', r, o)
            if not size:
                break
            for k in range((size-8)//2):
                e = struct.unpack_from('<H', r, o+8+2*k)[0]
                if e >> 12 == 3:
                    s.relocs.add(s.base+page+(e & 0xfff))
            o += size

    def u32(s, a):
        for va, _, data in s.sec.values():
            if va <= a and a+4 <= va+len(data):
                return struct.unpack_from('<I', data, a-va)[0]

    def intext(s, a):
        return s.t0 <= a < s.t1


class Unsupported(Exception):
    pass


REG32 = {'eax': 0, 'ecx': 1, 'edx': 2, 'ebx': 3, 'esp': 4, 'ebp': 5, 'esi': 6, 'edi': 7}
REG16 = {'ax': 0, 'cx': 1, 'dx': 2, 'bx': 3, 'sp': 4, 'bp': 5, 'si': 6, 'di': 7}
REG8L = {'al': 0, 'cl': 1, 'dl': 2, 'bl': 3}
REG8H = {'ah': 0, 'ch': 1, 'dh': 2, 'bh': 3}
CC = {'o': 'of', 'no': '!of', 'b': 'cf', 'ae': '!cf', 'e': 'zf', 'ne': '!zf', 'be': '(cf||zf)',
      'a': '(!cf&&!zf)', 's': 'sf', 'ns': '!sf', 'p': 'pf', 'np': '!pf', 'l': '(sf!=of)',
      'ge': '(sf==of)', 'le': '(zf||sf!=of)', 'g': '(!zf&&sf==of)'}
M = {1: '0xffu', 2: '0xffffu', 4: '0xffffffffu'}

md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
md.detail = True


def zsp(n):
    return 'zf=r==0; sf=(r>>%d)&1; pf=parity(r);' % (8*n-1)


class Translator:
    def __init__(s, pe):
        s.pe = pe
        s.entries = set()
        s.cache = {}
        s.gaps = collections.Counter()
        s.extra_seeds = set()

    def decode(s, a):
        i = s.cache.get(a)
        if i is None:
            o = a - s.pe.t0
            i = next(md.disasm(s.pe.code[o:o+16], a, 1), None)
            s.cache[a] = i
        return i

    # ---- function discovery
    def discover(s):
        pe = s.pe
        seeds = {pe.entry}
        sk = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
        sk.skipdata = True
        for _, _, mn, op in sk.disasm_lite(pe.code, pe.t0):
            if mn == 'call' and op.startswith('0x') and pe.intext(int(op, 16)):
                seeds.add(int(op, 16))
        for r in pe.relocs:   # code pointers in data and code (vtables, callbacks)
            v = pe.u32(r)
            if v and pe.intext(v) and (v % 16 == 0 or pe.code[v-pe.t0-1] in (0xcc, 0xc3) or pe.code[v-pe.t0-3] == 0xc2):
                seeds.add(v)
        seeds |= s.extra_seeds   # more entry points, found by find_extra_entries()
        s.entries = seeds

    def jumptable(s, ins):
        op = ins.operands[0]
        if op.type == x86.X86_OP_MEM and op.mem.scale == 4 and op.mem.index and not op.mem.base:
            t = op.mem.disp & 0xffffffff
            out = []
            b = t-4
            while b in s.pe.relocs and s.pe.intext(s.pe.u32(b) or 0):
                out.append(s.pe.u32(b))
                b -= 4
            if t not in s.pe.relocs:   # table whose slot 0 is never used
                t += 4
            while t in s.pe.relocs and s.pe.intext(s.pe.u32(t) or 0):
                out.append(s.pe.u32(t))
                t += 4
            return out
        return []

    def walk(s, entry):
        """instructions reachable inside one function"""
        todo = [entry]
        body = {}
        labels = set()
        while todo:
            a = todo.pop()
            while a not in body:
                if not s.pe.intext(a):
                    raise Unsupported('leaves .text')
                i = s.decode(a)
                if i is None:
                    raise Unsupported('undecodable')
                body[a] = i
                m = i.mnemonic
                nxt = a + i.size
                if m in ('ret', 'int3', 'repz ret'):
                    break
                if m == 'jmp':
                    op = i.operands[0]
                    if op.type == x86.X86_OP_IMM:
                        t = op.imm & 0xffffffff
                        if t == entry or t not in s.entries:
                            labels.add(t)
                            todo.append(t)
                    else:
                        for t in s.jumptable(i):
                            labels.add(t)
                            todo.append(t)
                    break
                if m[0] == 'j' or m.startswith('loop'):
                    t = i.operands[0].imm & 0xffffffff
                    labels.add(t)
                    todo.append(t)
                a = nxt
        return body, labels

    # ---- operands
    def ea(s, i, op, seg=True):
        m = op.mem
        p = []
        if m.base:
            p.append('R32(%d)' % REG32[i.reg_name(m.base)])
        if m.index:
            p.append('R32(%d)*%du' % (REG32[i.reg_name(m.index)], m.scale))
        p.append('0x%xu' % (m.disp & 0xffffffff))
        if m.segment and seg:
            r = i.reg_name(m.segment)
            if r == 'fs':
                p.append('c->fs_base')
            elif r == 'gs':
                raise Unsupported('gs segment')
        return '(uint32_t)(' + '+'.join(p) + ')'

    def rd(s, i, op, n=None):
        n = n or op.size
        if op.type == x86.X86_OP_IMM:
            return '((uint32_t)0x%xu)' % (op.imm & ((1 << 8*n)-1))
        if op.type == x86.X86_OP_MEM:
            if n not in (1, 2, 4):
                raise Unsupported('wide operand')
            return 'rd%d(%s)' % (8*n, s.ea(i, op))
        r = i.reg_name(op.reg)
        for tab, f in ((REG32, 'R32'), (REG16, 'R16'), (REG8L, 'R8L'), (REG8H, 'R8H')):
            if r in tab:
                return '%s(%d)' % (f, tab[r])
        raise Unsupported('register ' + r)

    def wr(s, i, op, v):
        if op.type == x86.X86_OP_MEM:
            if op.size not in (1, 2, 4):
                raise Unsupported('wide operand')
            return 'wr%d(%s,%s);' % (8*op.size, s.ea(i, op), v)
        r = i.reg_name(op.reg)
        if r in REG32:
            return 'R32(%d)=%s;' % (REG32[r], v)
        for tab, f in ((REG16, 'W16'), (REG8L, 'W8L'), (REG8H, 'W8H')):
            if r in tab:
                return '%s(%d,%s);' % (f, tab[r], v)
        raise Unsupported('register ' + r)

    # ---- x87, decoded from the opcode bytes
    def x87(s, i):
        b = i.bytes
        k = 0
        while not 0xd8 <= b[k] <= 0xdf:
            k += 1
        op, mrm = b[k], b[k+1]
        reg = (mrm >> 3) & 7
        st = mrm & 7
        ARITH = {0: 'ST({d})=PR(c,ST({d})+{v});', 1: 'ST({d})=PR(c,ST({d})*{v});',
                 4: 'ST({d})=PR(c,ST({d})-{v});', 5: 'ST({d})=PR(c,{v}-ST({d}));',
                 6: 'ST({d})=PR(c,ST({d})/{v});', 7: 'ST({d})=PR(c,{v}/ST({d}));'}
        if mrm < 0xc0:
            mem = [o for o in i.operands if o.type == x86.X86_OP_MEM][0]
            a = s.ea(i, mem)
            src = {0xd8: '(double)rdf32(%s)', 0xdc: 'rdf64(%s)',
                   0xda: '(double)(int32_t)rd32(%s)', 0xde: '(double)(int16_t)rd16(%s)'}
            if op in src:
                v = src[op] % a
                if reg in (2, 3):
                    return 'fcmp_sw(c,ST(0),%s);' % v + (' fpop(c);' if reg == 3 else '')
                return ARITH[reg].format(d=0, v=v)
            T = {(0xd9, 0): 'fpush(c,(double)rdf32(A));', (0xd9, 2): 'wrf32(A,(float)ST(0));',
                 (0xd9, 3): 'wrf32(A,(float)ST(0)); fpop(c);', (0xd9, 5): 'c->fcw=rd16(A);',
                 (0xd9, 7): 'wr16(A,c->fcw);', (0xdd, 0): 'fpush(c,rdf64(A));',
                 (0xdd, 1): 'wr64(A,fi64(trunc(ST(0)))); fpop(c);', (0xdd, 2): 'wrf64(A,ST(0));',
                 (0xdd, 3): 'wrf64(A,ST(0)); fpop(c);', (0xdd, 7): 'wr16(A,fstsw(c));',
                 (0xdb, 0): 'fpush(c,(double)(int32_t)rd32(A));',
                 (0xdb, 1): 'wr32(A,fi32(trunc(ST(0)))); fpop(c);',
                 (0xdb, 2): 'wr32(A,fi32(frnd(c,ST(0))));',
                 (0xdb, 3): 'wr32(A,fi32(frnd(c,ST(0)))); fpop(c);',
                 (0xdf, 0): 'fpush(c,(double)(int16_t)rd16(A));',
                 (0xdf, 1): 'wr16(A,fi16(trunc(ST(0)))); fpop(c);',
                 (0xdf, 2): 'wr16(A,fi16(frnd(c,ST(0))));',
                 (0xdf, 3): 'wr16(A,fi16(frnd(c,ST(0)))); fpop(c);',
                 (0xdf, 5): 'fpush(c,(double)(int64_t)rd64(A));',
                 (0xdf, 7): 'wr64(A,fi64(frnd(c,ST(0)))); fpop(c);'}
            T[(0xdb, 5)] = 'fpush(c,rdf80(A));'
            T[(0xdb, 7)] = 'wrf80(A,ST(0)); fpop(c);'
            if (op, reg) in T:
                return T[(op, reg)].replace('A', a)
            raise Unsupported('x87 mem %02x /%d' % (op, reg))
        if op == 0xd8:
            if reg in (2, 3):
                return 'fcmp_sw(c,ST(0),ST(%d));' % st + (' fpop(c);' if reg == 3 else '')
            return ARITH[reg].format(d=0, v='ST(%d)' % st)
        if op in (0xdc, 0xde):
            if op == 0xde and mrm == 0xd9:
                return 'fcmp_sw(c,ST(0),ST(1)); fpop(c); fpop(c);'
            r2 = {0: 0, 1: 1, 4: 5, 5: 4, 6: 7, 7: 6}.get(reg)
            if r2 is None:
                raise Unsupported('x87 %02x %02x' % (op, mrm))
            return ARITH[r2].format(d=st, v='ST(0)') + (' fpop(c);' if op == 0xde else '')
        if op == 0xd9:
            if reg == 0:
                return '{double t=ST(%d); fpush(c,t);}' % st
            if reg == 1:
                return '{double t=ST(0); ST(0)=ST(%d); ST(%d)=t;}' % (st, st)
            T = {0xd0: ';', 0xe0: 'ST(0)=-ST(0);', 0xe1: 'ST(0)=fabs(ST(0));',
                 0xe4: 'fcmp_sw(c,ST(0),0.0);', 0xe8: 'fpush(c,1.0);',
                 0xe9: 'fpush(c,3.321928094887362);', 0xea: 'fpush(c,1.4426950408889634);',
                 0xeb: 'fpush(c,3.141592653589793);', 0xec: 'fpush(c,0.3010299956639812);',
                 0xed: 'fpush(c,0.6931471805599453);', 0xee: 'fpush(c,0.0);',
                 0xf0: 'ST(0)=pow(2.0,ST(0))-1.0;', 0xf1: 'ST(1)=ST(1)*log2(ST(0)); fpop(c);',
                 0xf2: 'ST(0)=tan(ST(0)); fpush(c,1.0); c->fsw&=~0x400;',
                 0xe5: 'fxam_sw(c,ST(0));', 0xf5: 'ST(0)=remainder(ST(0),ST(1)); c->fsw&=~0x400;',
                 0xf3: 'ST(1)=atan2(ST(1),ST(0)); fpop(c);',
                 0xf8: 'ST(0)=fmod(ST(0),ST(1)); c->fsw&=~0x400;', 0xfa: 'ST(0)=PR(c,sqrt(ST(0)));',
                 0xfb: '{double t=ST(0); ST(0)=sin(t); fpush(c,cos(t)); c->fsw&=~0x400;}',
                 0xfc: 'ST(0)=frnd(c,ST(0));', 0xfd: 'ST(0)=ldexp(ST(0),(int)trunc(ST(1)));',
                 0xfe: 'ST(0)=sin(ST(0)); c->fsw&=~0x400;', 0xff: 'ST(0)=cos(ST(0)); c->fsw&=~0x400;'}
            if mrm in T:
                return T[mrm]
        if op == 0xdd:
            if reg == 0:
                return ';'
            if reg == 2:
                return 'ST(%d)=ST(0);' % st
            if reg == 3:
                return 'ST(%d)=ST(0); fpop(c);' % st
            if reg in (4, 5):
                return 'fcmp_sw(c,ST(0),ST(%d));' % st + (' fpop(c);' if reg == 5 else '')
        if op == 0xda and mrm == 0xe9:
            return 'fcmp_sw(c,ST(0),ST(1)); fpop(c); fpop(c);'
        if op in (0xda, 0xdb) and reg < 4:
            cond = ['cf', 'zf', '(cf||zf)', 'pf'][reg]
            if op == 0xdb:
                cond = '!' + cond
            return 'if(%s) ST(0)=ST(%d);' % (cond, st)
        if op == 0xdb and mrm == 0xe2:
            return ';'
        if op == 0xdb and mrm == 0xe3:
            return 'c->fcw=0x37f; c->fsw=0; c->top=0;'
        if op in (0xdb, 0xdf) and reg in (5, 6):
            q = ('{double a=ST(0),b=ST(%d); int u=isnan(a)||isnan(b); zf=u||a==b; pf=u; '
                 'cf=u||a<b; of=0; sf=0;}') % st
            return q + (' fpop(c);' if op == 0xdf else '')
        if op == 0xdf and mrm == 0xe0:
            return 'W16(0,fstsw(c));'
        raise Unsupported('x87 %02x %02x' % (op, mrm))

    # ---- one instruction
    def one(s, i, body):
        m = i.mnemonic
        o = i.operands
        nxt = i.address + i.size
        b0 = next(x for x in i.bytes if x not in (0x26, 0x2e, 0x36, 0x3e, 0x64, 0x65, 0x66, 0x67, 0xf0, 0xf2, 0xf3))
        if 0xd8 <= b0 <= 0xdf:
            return s.x87(i)
        if m in ('stmxcsr', 'ldmxcsr'):
            return 'wr32(%s,c->mxcsr);' % s.ea(i, o[0]) if m == 'stmxcsr' else 'c->mxcsr=rd32(%s);' % s.ea(i, o[0])
        if m == 'cpuid':   # a Pentium II without SSE, so the C runtime takes plain x86 paths
            return 'rc_cpuid(c);'
        SEG = {'cs': 0x23, 'ss': 0x2b, 'ds': 0x2b, 'es': 0x2b, 'fs': 0x53, 'gs': 0x2b}
        if m in ('mov', 'push') and o[-1].type == x86.X86_OP_REG and i.reg_name(o[-1].reg) in SEG:
            v = '0x%xu' % SEG[i.reg_name(o[-1].reg)]
            return '{push32(c,%s);}' % v if m == 'push' else s.wr(i, o[0], v)
        if 0x67 in i.prefix:
            raise Unsupported('16-bit addressing')
        if m.startswith('lock '):   # the recompiled code runs guest threads one at a time
            m = m[5:]
        n = o[0].size if o else 4
        if m in ('nop', 'wait', 'fwait'):
            return ';'
        if m == 'mov':
            return s.wr(i, o[0], s.rd(i, o[1], n))
        if m == 'movzx':
            return s.wr(i, o[0], s.rd(i, o[1]))
        if m == 'movsx':
            return s.wr(i, o[0], '(uint32_t)(int32_t)(int%d_t)%s' % (8*o[1].size, s.rd(i, o[1])))
        if m == 'lea':
            return s.wr(i, o[0], s.ea(i, o[1], seg=False))
        if m in ('add', 'adc', 'sub', 'sbb', 'cmp'):
            add = m in ('add', 'adc')
            x = '{uint32_t a=%s,b=%s; uint32_t ci=%s; uint64_t w=(uint64_t)a%sb%sci; uint32_t r=(uint32_t)w&%s; ' % (
                s.rd(i, o[0], n), s.rd(i, o[1], n), 'cf' if m in ('adc', 'sbb') else '0',
                '+' if add else '-', '+' if add else '-', M[n])
            if add:
                x += 'cf=(w>>%d)&1; of=((~(a^b)&(a^r))>>%d)&1; ' % (8*n, 8*n-1)
            else:
                x += 'cf=(uint64_t)a<(uint64_t)b+ci; of=(((a^b)&(a^r))>>%d)&1; ' % (8*n-1)
            return x + zsp(n) + (' ' + s.wr(i, o[0], 'r') if m != 'cmp' else '') + '}'
        if m in ('and', 'or', 'xor', 'test'):
            sym = {'and': '&', 'or': '|', 'xor': '^', 'test': '&'}[m]
            return '{uint32_t r=(%s%s%s)&%s; cf=0; of=0; %s %s}' % (
                s.rd(i, o[0], n), sym, s.rd(i, o[1], n), M[n], zsp(n),
                s.wr(i, o[0], 'r') if m != 'test' else '')
        if m in ('inc', 'dec'):
            return '{uint32_t r=(%s%s1)&%s; of=(r==0x%xu); %s %s}' % (
                s.rd(i, o[0]), '+' if m == 'inc' else '-', M[n],
                (1 << (8*n-1)) - (0 if m == 'inc' else 1), zsp(n), s.wr(i, o[0], 'r'))
        if m == 'neg':
            return '{uint32_t a=%s; uint32_t r=(0u-a)&%s; cf=a!=0; of=a==0x%xu; %s %s}' % (
                s.rd(i, o[0]), M[n], 1 << (8*n-1), zsp(n), s.wr(i, o[0], 'r'))
        if m == 'not':
            return s.wr(i, o[0], '~' + s.rd(i, o[0]))
        if m in ('shl', 'sal', 'shr', 'sar'):
            cnt = s.rd(i, o[1], 1) if len(o) > 1 else '1'
            bits = 8*n
            x = '{uint32_t a=%s; uint32_t k=(%s)&31; if(k){uint32_t r; ' % (s.rd(i, o[0]), cnt)
            if m in ('shl', 'sal'):
                x += 'r=(a<<k)&%s; cf=k<=%d?(a>>(%d-k))&1:0; of=((r>>%d)&1)^cf; ' % (M[n], bits, bits, bits-1)
            elif m == 'shr':
                x += 'r=a>>k; cf=(a>>(k-1))&1; of=(a>>%d)&1; ' % (bits-1)
            else:
                x += 'int32_t sa=(int%d_t)a; r=(uint32_t)(sa>>k)&%s; cf=(sa>>(k-1))&1; of=0; ' % (bits, M[n])
            return x + zsp(n) + ' ' + s.wr(i, o[0], 'r') + '}}'
        if m in ('rol', 'ror'):
            cnt = s.rd(i, o[1], 1) if len(o) > 1 else '1'
            bits = 8*n
            f = '((a<<k)|(a>>(%d-k)))' % bits if m == 'rol' else '((a>>k)|(a<<(%d-k)))' % bits
            cf = ('cf=r&1; of=((r>>%d)&1)^cf;' % (bits-1) if m == 'rol'
                  else 'cf=(r>>%d)&1; of=cf^((r>>%d)&1);' % (bits-1, bits-2))
            return '{uint32_t a=%s; uint32_t c5=(%s)&31; if(c5){uint32_t k=c5%%%d; uint32_t r=k?(%s&%s):a; %s %s}}' % (
                s.rd(i, o[0]), cnt, bits, f, M[n], cf, s.wr(i, o[0], 'r'))
        if m in ('rcl', 'rcr'):
            cnt = s.rd(i, o[1], 1) if len(o) > 1 else '1'
            bits = 8*n
            step = ('uint32_t o2=(a>>%d)&1; a=((a<<1)|cf)&%s; cf=o2;' % (bits-1, M[n]) if m == 'rcl'
                    else 'uint32_t o2=a&1; a=(a>>1)|((uint32_t)cf<<%d); cf=o2;' % (bits-1))
            of = 'of=((a>>%d)&1)^cf;' % (bits-1) if m == 'rcl' else 'of=((a>>%d)^(a>>%d))&1;' % (bits-1, bits-2)
            return '{uint32_t a=%s,k=((%s)&31)%%%d; if(k){while(k--){%s} %s %s}}' % (
                s.rd(i, o[0]), cnt, bits+1, step, of, s.wr(i, o[0], 'a'))
        if m in ('shld', 'shrd'):
            if n != 4:
                raise Unsupported('16-bit double shift')
            f = '(a<<k)|(b>>(32-k))' if m == 'shld' else '(a>>k)|(b<<(32-k))'
            cf = '(a>>(32-k))&1' if m == 'shld' else '(a>>(k-1))&1'
            return '{uint32_t a=%s,b=%s,k=(%s)&31; if(k){uint32_t r=%s; cf=%s; of=((r^a)>>31)&1; %s %s}}' % (
                s.rd(i, o[0]), s.rd(i, o[1]), s.rd(i, o[2], 1), f, cf, zsp(4), s.wr(i, o[0], 'r'))
        if m == 'imul' and len(o) >= 2:
            a, b = (o[0], o[1]) if len(o) == 2 else (o[1], o[2])
            t = 'int%d_t' % (8*n)
            return '{int64_t p=(int64_t)(%s)%s*(int64_t)(%s)%s; cf=of=p!=(int64_t)(%s)p; %s}' % (
                t, s.rd(i, a, n), t, s.rd(i, b, n), t, s.wr(i, o[0], '(uint32_t)p&' + M[n]))
        if m in ('mul', 'imul', 'div', 'idiv'):
            v = s.rd(i, o[0])
            if n != 4:
                bits = 8*n
                lo, hi = ('R8L(0)', 'R8H(0)') if n == 1 else ('R16(0)', 'R16(2)')
                sg = m in ('imul', 'idiv')
                t = 'int%d_t' % bits
                if m in ('mul', 'imul'):
                    cast = '(%s)' % t if sg else ''
                    store = 'W16(0,p);' if n == 1 else 'W16(0,p); W16(2,(uint32_t)p>>16);'
                    over = 'p!=(%s)p' % t if sg else '((uint32_t)p>>%d)!=0' % bits
                    return '{int32_t p=(int32_t)((uint32_t)(int32_t)%s%s*(uint32_t)(int32_t)%s%s); cf=of=%s; %s}' % (cast, lo, cast, v, over, store)
                num = 'R16(0)' if n == 1 else '(((uint32_t)R16(2)<<16)|R16(0))'
                wt = 'int32_t' if sg else 'uint32_t'
                xs = '(%s)(%s%s)' % (wt, '(int%d_t)' % (2*bits) if sg else '', num)
                ds = '(%s)%s%s' % (wt, '(%s)' % t if sg else '', v)
                put = 'W8L(0,q); W8H(0,r);' if n == 1 else 'W16(0,q); W16(2,r);'
                return '{%s x=%s,d=%s; if(!d) rc_trap(c,0x%x,"divide by zero"); else {%s q=x/d,r=x%%d; %s}}' % (wt, xs, ds, i.address, wt, put)
            if m == 'mul':
                return '{uint64_t p=(uint64_t)R32(0)*%s; R32(0)=(uint32_t)p; R32(2)=p>>32; cf=of=R32(2)!=0;}' % v
            if m == 'imul':
                return ('{int64_t p=(int64_t)(int32_t)R32(0)*(int32_t)%s; R32(0)=(uint32_t)p; '
                        'R32(2)=(uint64_t)p>>32; cf=of=p!=(int32_t)p;}') % v
            ty = 'uint64_t' if m == 'div' else 'int64_t'
            dv = v if m == 'div' else '(int32_t)' + v
            return ('{%s x=(%s)(((uint64_t)R32(2)<<32)|R32(0)); %s d=%s; if(!d) rc_trap(c,0x%x,"divide by zero"); '
                    'else {R32(0)=(uint32_t)(x/d); R32(2)=(uint32_t)(x%%d);}}') % (ty, ty, ty, dv, i.address)
        if m == 'cdq':
            return 'R32(2)=(uint32_t)((int32_t)R32(0)>>31);'
        if m == 'xlatb':
            return 'W8L(0,rd8(R32(3)+R8L(0)));'
        if m == 'cwde':
            return 'R32(0)=(uint32_t)(int32_t)(int16_t)R16(0);'
        if m == 'cbw':
            return 'W16(0,(int16_t)(int8_t)R8L(0));'
        if m == 'cwd':
            return 'W16(2,(int16_t)R16(0)>>15);'
        if m == 'push':
            if n == 2:
                raise Unsupported('16-bit push')
            return '{uint32_t v=%s; push32(c,v);}' % s.rd(i, o[0], 4)
        if m == 'pop':
            return '{uint32_t v=pop32(c); %s}' % s.wr(i, o[0], 'v')
        if m == 'pushal':
            return '{uint32_t sp=R32(4); for(int k=0;k<8;k++) push32(c,k==4?sp:R32(k));}'
        if m == 'popal':
            return 'for(int k=7;k>=0;k--){uint32_t v=pop32(c); if(k!=4) R32(k)=v;}'
        if m == 'pushfd':
            return 'push32(c,c->eflags|0x202u|cf|(pf<<2)|(zf<<6)|(sf<<7)|(c->df<<10)|(of<<11));'
        if m == 'popfd':
            return '{uint32_t v=pop32(c); cf=v&1; pf=(v>>2)&1; zf=(v>>6)&1; sf=(v>>7)&1; c->df=(v>>10)&1; of=(v>>11)&1; c->eflags=v&0x244000u;}'
        if m == 'xchg':
            return '{uint32_t a=%s,b=%s; %s %s}' % (s.rd(i, o[0]), s.rd(i, o[1]), s.wr(i, o[0], 'b'), s.wr(i, o[1], 'a'))
        if m == 'leave':
            return 'R32(4)=R32(5); R32(5)=pop32(c);'
        simple = {'cld': 'c->df=0;', 'std': 'c->df=1;', 'clc': 'cf=0;', 'stc': 'cf=1;', 'cmc': 'cf=!cf;'}
        if m in simple:
            return simple[m]
        if m == 'sahf':
            return '{uint8_t h=R8H(0); cf=h&1; pf=(h>>2)&1; zf=(h>>6)&1; sf=(h>>7)&1;}'
        if m in ('bt', 'bts', 'btr', 'btc'):
            if o[0].type == x86.X86_OP_MEM and o[1].type != x86.X86_OP_IMM:
                adr = '(%s+4*(uint32_t)((int32_t)%s>>5))' % (s.ea(i, o[0]), s.rd(i, o[1]))
                x = '{uint32_t at=%s,k=%s&31,a=rd32(at); cf=(a>>k)&1;' % (adr, s.rd(i, o[1]))
                if m != 'bt':
                    x += 'wr32(at,%s);' % {'bts': 'a|(1u<<k)', 'btr': 'a&~(1u<<k)', 'btc': 'a^(1u<<k)'}[m]
                return x + '}'
            x = '{uint32_t a=%s,k=(%s)&%d; cf=(a>>k)&1;' % (s.rd(i, o[0]), s.rd(i, o[1]), 8*n-1)
            if m != 'bt':
                x += s.wr(i, o[0], {'bts': 'a|(1u<<k)', 'btr': 'a&~(1u<<k)', 'btc': 'a^(1u<<k)'}[m])
            return x + '}'
        if m in ('bsf', 'bsr'):
            return '{uint32_t a=%s; zf=!a; if(a){%s}}' % (
                s.rd(i, o[1]), s.wr(i, o[0], '__builtin_ctz(a)' if m == 'bsf' else '31-__builtin_clz(a)'))
        if m == 'bswap':
            return s.wr(i, o[0], '__builtin_bswap32(%s)' % s.rd(i, o[0]))
        if m == 'xadd':
            return '{uint32_t a=%s,b=%s; uint32_t r=(a+b)&%s; cf=r<a; of=((~(a^b)&(a^r))>>%d)&1; %s %s %s}' % (
                s.rd(i, o[0]), s.rd(i, o[1]), M[n], 8*n-1, zsp(n), s.wr(i, o[1], 'a'), s.wr(i, o[0], 'r'))
        if m == 'cmpxchg' and n == 4:
            return ('{uint32_t a=R32(0),d=%s; uint32_t r=a-d; cf=a<d; of=(((a^d)&(a^r))>>31)&1; %s '
                    'if(zf){%s} else R32(0)=d;}') % (s.rd(i, o[0]), zsp(4), s.wr(i, o[0], s.rd(i, o[1])))
        if m.startswith('set') and m[3:] in CC:
            return s.wr(i, o[0], '(%s)?1:0' % CC[m[3:]])
        if m.startswith('cmov') and m[4:] in CC:
            return 'if(%s){%s}' % (CC[m[4:]], s.wr(i, o[0], s.rd(i, o[1])))
        if m == 'repz ret':
            return 'R32(4)+=4; FL_OUT; return;'
        words = m.split()
        base = words[-1]
        rep = words[0] if len(words) == 2 else None
        if base[:4] in ('movs', 'stos', 'lods', 'scas', 'cmps') and base[-1] in 'bwd' and (0xa4 <= b0 <= 0xaf):
            w = {'b': 1, 'w': 2, 'd': 4}[base[-1]]
            k = base[:4]
            step = '(c->df?-%d:%d)' % (w, w)
            acc = {1: 'R8L(0)', 2: 'R16(0)', 4: 'R32(0)'}[w]
            if k == 'movs':
                one = 'wr%d(R32(7),rd%d(R32(6))); R32(6)+=%s; R32(7)+=%s;' % (8*w, 8*w, step, step)
            elif k == 'stos':
                one = 'wr%d(R32(7),%s); R32(7)+=%s;' % (8*w, acc, step)
            elif k == 'lods':
                load = {1: 'W8L(0,rd8(R32(6)));', 2: 'W16(0,rd16(R32(6)));', 4: 'R32(0)=rd32(R32(6));'}[w]
                one = '%s R32(6)+=%s;' % (load, step)
            else:
                a = acc if k == 'scas' else 'rd%d(R32(6))' % (8*w)
                one = '{uint32_t a=%s,b=rd%d(R32(7)); uint32_t r=(a-b)&%s; cf=a<b; of=(((a^b)&(a^r))>>%d)&1; %s R32(7)+=%s;%s}' % (
                    a, 8*w, M[w], 8*w-1, zsp(w), step, ' R32(6)+=%s;' % step if k == 'cmps' else '')
            if not rep:
                return one
            stop = ''
            if k in ('scas', 'cmps'):
                stop = {'repe': ' if(!zf) break;', 'repne': ' if(zf) break;'}.get(rep, '')
            return 'while(R32(1)){%s R32(1)--;%s}' % (one, stop)

        def go(t):
            return 'goto L_%x;' % t if t in body else '{FL_OUT; f_%x(c); return;}' % t

        if m == 'ret':
            return 'R32(4)+=%d; FL_OUT; return;' % (4 + (o[0].imm if o else 0))
        if m == 'int3':
            return 'rc_trap(c,0x%x,"int3"); return;' % i.address
        if m == 'call':
            if o[0].type == x86.X86_OP_IMM:
                t = o[0].imm & 0xffffffff
                if t not in s.entries:
                    raise Unsupported('call to unknown target')
                return 'push32(c,0x%xu); FL_OUT; f_%x(c); FL_IN;' % (nxt, t)
            return '{uint32_t t=%s; push32(c,0x%xu); FL_OUT; rc_dispatch(c,t); FL_IN;}' % (s.rd(i, o[0], 4), nxt)
        if m == 'jmp':
            if o[0].type == x86.X86_OP_IMM:
                return go(o[0].imm & 0xffffffff)
            tab = s.jumptable(i)
            if tab:
                cases = ''.join('case 0x%xu: goto L_%x;' % (t, t) for t in sorted(set(tab)))
                return 'switch(%s){%sdefault: rc_trap(c,0x%x,"jump table"); return;}' % (
                    s.rd(i, o[0], 4), cases, i.address)
            return 'FL_OUT; rc_dispatch(c,%s); return;' % s.rd(i, o[0], 4)
        if m[0] == 'j' and m[1:] in CC:
            return 'if(%s) %s' % (CC[m[1:]], go(o[0].imm & 0xffffffff))
        if m == 'jecxz':
            return 'if(!R32(1)) %s' % go(o[0].imm & 0xffffffff)
        raise Unsupported(m)

    def function(s, entry):
        body, labels = s.walk(entry)
        addrs = sorted(body)
        code = {}
        calls = set()
        after = {}
        if addrs[0] != entry:
            labels.add(entry)
        for k, a in enumerate(addrs):
            i = body[a]
            try:
                code[a] = s.one(i, body)
            except Unsupported as x:
                s.gaps[str(x)] += 1
                code[a] = 'rc_trap(c,0x%x,"unsupported %s");' % (a, i.mnemonic)
            nxt = a + i.size
            if i.mnemonic not in ('ret', 'jmp', 'int3', 'repz ret') and (k+1 >= len(addrs) or addrs[k+1] != nxt):
                if nxt in body:
                    after[a] = 'goto L_%x;' % nxt
                    labels.add(nxt)
                else:
                    after[a] = 'rc_trap(c,0x%x,"fell through");' % a
            if i.mnemonic == 'call' or (i.mnemonic[0] == 'j' and i.operands[0].type == x86.X86_OP_IMM):
                if i.operands[0].type == x86.X86_OP_IMM:
                    t = i.operands[0].imm & 0xffffffff
                    if i.mnemonic == 'call' or t not in body:
                        calls.add(t)
        out = ['void f_%x(CPU *c){' % entry,
               ' int cf=c->cf,zf=c->zf,sf=c->sf,of=c->of,pf=c->pf; (void)cf;(void)zf;(void)sf;(void)of;(void)pf;']
        if addrs[0] != entry:
            out.append(' goto L_%x;' % entry)
        for a in addrs:
            out.append((' L_%x: ' % a if a in labels else ' ') + code[a])
            if a in after:
                out.append(' ' + after[a])
        out.append('}')
        return '\n'.join(out), calls, body

    def all(s):
        s.discover()
        ok, bad = {}, {}
        for e in sorted(s.entries):
            try:
                ok[e] = s.function(e)
            except Unsupported as x:
                bad[e] = str(x)
            except Exception as x:
                bad[e] = 'internal: %r' % x
        return ok, bad


HDR = '#include "runtime.h"\n'


def find_extra_entries(t):
    """Code pointers the first pass skipped: any held in data (the C runtime's math dispatch tables and the like),
    or loaded as a constant by code. Jump-table slots stay excluded: their targets are labels inside one function."""
    pe = t.pe
    t.discover()
    found = set(t.entries)
    more = set()
    for r in pe.relocs:
        v = pe.u32(r)
        if not v or not pe.intext(v) or v in found:
            continue
        if not pe.intext(r):
            more.add(v)
        else:
            b1 = pe.code[r-pe.t0-1]; b3 = pe.code[r-pe.t0-3]; b2 = pe.code[r-pe.t0-2]
            if b1 == 0x68 or 0xb8 <= b1 <= 0xbf or b2 == 0xc7 or b3 == 0xc7:
                more.add(v)
    return more


def emit(ok, funcs, outdir, shard=400):
    """C for funcs; anything referenced but missing becomes a trap stub. Returns file list."""
    funcs = sorted(funcs)
    decl = set(funcs)
    for e in funcs:
        decl |= ok[e][1]
    with open(outdir + '/funcs.h', 'w') as f:
        f.write(HDR)
        for e in sorted(decl):
            f.write('void f_%x(CPU *c);\n' % e)
    files = []
    for k in range(0, len(funcs), shard):
        name = '%s/part%03d.c' % (outdir, k // shard)
        files.append(name)
        with open(name, 'w') as f:
            f.write('#include "funcs.h"\n')
            for e in funcs[k:k+shard]:
                f.write(ok[e][0] + '\n')
    name = outdir + '/table.c'
    files.append(name)
    with open(name, 'w') as f:
        f.write('#include "funcs.h"\n')
        for e in sorted(decl - set(funcs)):
            f.write('void f_%x(CPU *c){rc_trap(c,0x%x,"untranslated");}\n' % (e, e))
        f.write('typedef void (*fn)(CPU*);\nconst struct {uint32_t a; fn f;} rc_table[]={%s};\n'
                % ','.join('{0x%x,f_%x}' % (e, e) for e in funcs))
        f.write('const int rc_count=%d;\n' % len(funcs))
        f.write('uint32_t rc_features=0x103fbfdu;   /* CPUID leaf 1 EDX: MMX and SSE off */\n')
    return files


if __name__ == '__main__':
    import sys
    t = Translator(PE(sys.argv[1]))
    ok, bad = t.all()
    print('functions found', len(t.entries), 'translated', len(ok), 'failed', len(bad))
    for k, v in collections.Counter(bad.values()).most_common(30):
        print(v, k)
    print('instructions left as traps', sum(t.gaps.values()), t.gaps.most_common(20))
