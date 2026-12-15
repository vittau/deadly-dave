"""A small 8086 interpreter, enough to run UNPACKED_DAVE.EXE headless.

Instructions are decoded by capstone (pip install capstone) and cached by
CS:IP. DOS and the BIOS are simulated in Python (dos.py); hardware ports answer
just enough for the game's waits (0x3da's retrace bit toggles). The timer
interrupt is raised every timer_every instructions through the game's own
vector, since its sound routine waits on it; the keyboard's never is, so no
key is ever pressed.
"""
import os, struct, sys
from capstone import Cs, CS_ARCH_X86, CS_MODE_16
from capstone import x86_const as X

# The original game, gitignored, at the root of the repository.
ORIG_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'original')
EXE = os.path.join(ORIG_DIR, 'UNPACKED_DAVE.EXE')

# capstone register id -> (index into r, kind) ; kind: 'w' word, 'l' low byte, 'h' high byte, 's' segment
REG = {}
for i, n in enumerate(['AX', 'CX', 'DX', 'BX', 'SP', 'BP', 'SI', 'DI']):
    REG[getattr(X, 'X86_REG_' + n)] = (i, 'w')
for i, n in enumerate(['AL', 'CL', 'DL', 'BL']):
    REG[getattr(X, 'X86_REG_' + n)] = (i, 'l')
for i, n in enumerate(['AH', 'CH', 'DH', 'BH']):
    REG[getattr(X, 'X86_REG_' + n)] = (i, 'h')
SEGS = {X.X86_REG_ES: 'es', X.X86_REG_CS: 'cs', X.X86_REG_SS: 'ss', X.X86_REG_DS: 'ds'}
AX, CX, DX, BX, SP, BP, SI, DI = range(8)

PARITY = [bin(i).count('1') % 2 == 0 for i in range(256)]


class Halt(Exception):
    pass


class CPU:
    def __init__(self):
        self.mem = bytearray(0x110000)
        self.r = [0] * 8
        self.seg = {'es': 0, 'cs': 0, 'ss': 0, 'ds': 0}
        self.ip = 0
        self.cf = self.zf = self.sf = self.of = self.pf = self.af = 0
        self.df = 0
        self.ifl = 1
        self.md = Cs(CS_ARCH_X86, CS_MODE_16)
        self.md.detail = True
        self.cache = {}
        self.hooks = {}          # (cs, ip) -> fn(cpu)
        self.ports = {}
        self.retrace = 0
        self.steps = 0
        self.files = {}
        self.next_handle = 5
        self.heap_seg = 0
        self.timer_every = 2000
        self.next_timer = 2000

    # ---------------- memory
    def lin(self, seg, off):
        return ((seg << 4) + (off & 0xFFFF)) & 0xFFFFF

    def rb(self, seg, off):
        return self.mem[self.lin(seg, off)]

    def rw(self, seg, off):
        a = self.lin(seg, off)
        if (off & 0xFFFF) == 0xFFFF:
            return self.mem[a] | (self.mem[self.lin(seg, off + 1)] << 8)
        return self.mem[a] | (self.mem[a + 1] << 8)

    def wb(self, seg, off, v):
        self.mem[self.lin(seg, off)] = v & 0xFF

    def ww(self, seg, off, v):
        self.mem[self.lin(seg, off)] = v & 0xFF
        self.mem[self.lin(seg, off + 1)] = (v >> 8) & 0xFF

    # ---------------- registers
    def getreg(self, rid):
        if rid in REG:
            i, k = REG[rid]
            v = self.r[i]
            if k == 'w':
                return v
            if k == 'l':
                return v & 0xFF
            return v >> 8
        return self.seg[SEGS[rid]]

    def setreg(self, rid, v):
        if rid in REG:
            i, k = REG[rid]
            if k == 'w':
                self.r[i] = v & 0xFFFF
            elif k == 'l':
                self.r[i] = (self.r[i] & 0xFF00) | (v & 0xFF)
            else:
                self.r[i] = (self.r[i] & 0x00FF) | ((v & 0xFF) << 8)
        else:
            self.seg[SEGS[rid]] = v & 0xFFFF

    # ---------------- operands
    def ea(self, op):
        m = op.mem
        off = m.disp
        dseg = 'ds'
        if m.base != 0:
            off += self.getreg(m.base)
            if m.base in (X.X86_REG_BP, X.X86_REG_SP):
                dseg = 'ss'
        if m.index != 0:
            off += self.getreg(m.index)
        if m.segment != 0:
            dseg = SEGS[m.segment]
        return self.seg[dseg], off & 0xFFFF

    def get(self, op):
        t = op.type
        if t == X.X86_OP_REG:
            return self.getreg(op.reg)
        if t == X.X86_OP_IMM:
            return op.imm & (0xFF if op.size == 1 else 0xFFFF)
        s, o = self.ea(op)
        return self.rb(s, o) if op.size == 1 else self.rw(s, o)

    def put(self, op, v):
        t = op.type
        if t == X.X86_OP_REG:
            self.setreg(op.reg, v)
            return
        s, o = self.ea(op)
        if op.size == 1:
            self.wb(s, o, v)
        else:
            self.ww(s, o, v)

    # ---------------- stack
    def push(self, v):
        self.r[SP] = (self.r[SP] - 2) & 0xFFFF
        self.ww(self.seg['ss'], self.r[SP], v)

    def pop(self):
        v = self.rw(self.seg['ss'], self.r[SP])
        self.r[SP] = (self.r[SP] + 2) & 0xFFFF
        return v

    # ---------------- flags
    def flags(self):
        return (self.cf | 2 | (self.pf << 2) | (self.af << 4) | (self.zf << 6) | (self.sf << 7) |
                (self.ifl << 9) | (self.df << 10) | (self.of << 11))

    def setflags(self, f):
        self.cf = f & 1
        self.pf = (f >> 2) & 1
        self.af = (f >> 4) & 1
        self.zf = (f >> 6) & 1
        self.sf = (f >> 7) & 1
        self.ifl = (f >> 9) & 1
        self.df = (f >> 10) & 1
        self.of = (f >> 11) & 1

    def szp(self, v, bits):
        mask = (1 << bits) - 1
        v &= mask
        self.zf = int(v == 0)
        self.sf = (v >> (bits - 1)) & 1
        self.pf = int(PARITY[v & 0xFF])
        return v

    def add(self, a, b, c, bits):
        mask = (1 << bits) - 1
        res = a + b + c
        self.cf = int(res > mask)
        sb = 1 << (bits - 1)
        self.of = int(((a ^ res) & (b ^ res) & sb) != 0)
        self.af = int(((a ^ b ^ res) & 0x10) != 0)
        return self.szp(res, bits)

    def sub(self, a, b, c, bits):
        mask = (1 << bits) - 1
        res = a - b - c
        self.cf = int(res < 0)
        sb = 1 << (bits - 1)
        self.of = int(((a ^ b) & (a ^ res) & sb) != 0)
        self.af = int(((a ^ b ^ res) & 0x10) != 0)
        return self.szp(res & mask, bits)

    def logic(self, v, bits):
        self.cf = self.of = 0
        return self.szp(v, bits)

    # ---------------- decode
    def fetch(self):
        key = (self.seg['cs'], self.ip)
        ins = self.cache.get(key)
        if ins is None:
            a = self.lin(self.seg['cs'], self.ip)
            code = bytes(self.mem[a:a + 16])
            ins = next(self.md.disasm(code, self.ip, 1), None)
            if ins is None:
                raise Halt('cannot decode at %04x:%04x %s' % (key[0], key[1], code.hex()))
            ops = ins.operands
            self.cache[key] = ins = (ins.mnemonic, ops, ins.size, ins)
        return ins

    def cond(self, m):
        cf, zf, sf, of = self.cf, self.zf, self.sf, self.of
        return {
            'jo': of, 'jno': not of, 'jb': cf, 'jae': not cf, 'je': zf, 'jne': not zf,
            'jbe': cf or zf, 'ja': not (cf or zf), 'js': sf, 'jns': not sf,
            'jp': self.pf, 'jnp': not self.pf, 'jl': sf != of, 'jge': sf == of,
            'jle': zf or (sf != of), 'jg': (not zf) and (sf == of),
        }[m]

    def irq(self, n):
        """A hardware interrupt through the game's own vector, if it set one."""
        off, seg = self.rw(0, n * 4), self.rw(0, n * 4 + 2)
        self.push(self.flags())
        self.push(self.seg['cs'])
        self.push(self.ip)
        self.ifl = 0
        self.seg['cs'] = seg
        self.ip = off

    def step(self):
        if self.ifl and self.timer_every and self.steps >= self.next_timer and self.rw(0, 0x22) != 0xF000:
            self.next_timer = self.steps + self.timer_every
            self.irq(8)
        key = (self.seg['cs'], self.ip)
        h = self.hooks.get(key)
        if h is not None:
            if h(self) == 'skip':
                return
        m, ops, size, ins = self.fetch()
        nip = (self.ip + size) & 0xFFFF
        self.steps += 1
        rep = None
        if m.startswith('rep'):
            rep, m = m.split(' ', 1)
        fn = getattr(self, 'op_' + m, None)
        if fn is None:
            if m[0] == 'j' and m in ('jo', 'jno', 'jb', 'jae', 'je', 'jne', 'jbe', 'ja', 'js', 'jns',
                                     'jp', 'jnp', 'jl', 'jge', 'jle', 'jg'):
                self.ip = (ops[0].imm & 0xFFFF) if self.cond(m) else nip
                return
            raise Halt('unimplemented %s %s at %04x:%04x' % (m, ins.op_str, key[0], key[1]))
        self.ip = nip
        if rep:
            fn(ops, rep)
        else:
            fn(ops, ins)

    # ---------------- instructions
    def op_mov(self, o, i):
        self.put(o[0], self.get(o[1]))

    def _arith(self, o, kind):
        bits = o[0].size * 8
        a = self.get(o[0])
        b = self.get(o[1])
        if o[1].type == X.X86_OP_IMM and o[1].size != o[0].size:
            b &= (1 << bits) - 1
        if kind == 'add':
            v = self.add(a, b, 0, bits)
        elif kind == 'adc':
            v = self.add(a, b, self.cf, bits)
        elif kind == 'sub':
            v = self.sub(a, b, 0, bits)
        elif kind == 'sbb':
            v = self.sub(a, b, self.cf, bits)
        elif kind == 'cmp':
            self.sub(a, b, 0, bits)
            return
        elif kind == 'and':
            v = self.logic(a & b, bits)
        elif kind == 'or':
            v = self.logic(a | b, bits)
        elif kind == 'xor':
            v = self.logic(a ^ b, bits)
        elif kind == 'test':
            self.logic(a & b, bits)
            return
        self.put(o[0], v)

    def op_add(self, o, i): self._arith(o, 'add')
    def op_adc(self, o, i): self._arith(o, 'adc')
    def op_sub(self, o, i): self._arith(o, 'sub')
    def op_sbb(self, o, i): self._arith(o, 'sbb')
    def op_cmp(self, o, i): self._arith(o, 'cmp')
    def op_and(self, o, i): self._arith(o, 'and')
    def op_or(self, o, i): self._arith(o, 'or')
    def op_xor(self, o, i): self._arith(o, 'xor')
    def op_test(self, o, i): self._arith(o, 'test')

    def op_inc(self, o, i):
        cf = self.cf
        self.put(o[0], self.add(self.get(o[0]), 1, 0, o[0].size * 8))
        self.cf = cf

    def op_dec(self, o, i):
        cf = self.cf
        self.put(o[0], self.sub(self.get(o[0]), 1, 0, o[0].size * 8))
        self.cf = cf

    def op_neg(self, o, i):
        bits = o[0].size * 8
        a = self.get(o[0])
        self.put(o[0], self.sub(0, a, 0, bits))
        self.cf = int(a != 0)

    def op_not(self, o, i):
        bits = o[0].size * 8
        self.put(o[0], (~self.get(o[0])) & ((1 << bits) - 1))

    def _count(self, o):
        return (self.get(o[1]) if len(o) > 1 else 1) & 0x1F

    def op_shl(self, o, i):
        bits = o[0].size * 8
        n = self._count(o)
        if n == 0:
            return
        a = self.get(o[0])
        res = a << n
        self.cf = (res >> bits) & 1
        v = self.szp(res, bits)
        self.of = ((v >> (bits - 1)) & 1) ^ self.cf
        self.put(o[0], v)

    op_sal = op_shl

    def op_shr(self, o, i):
        bits = o[0].size * 8
        n = self._count(o)
        if n == 0:
            return
        a = self.get(o[0])
        self.cf = (a >> (n - 1)) & 1
        self.of = (a >> (bits - 1)) & 1
        self.put(o[0], self.szp(a >> n, bits))

    def op_sar(self, o, i):
        bits = o[0].size * 8
        n = self._count(o)
        if n == 0:
            return
        a = self.get(o[0])
        if a >> (bits - 1):
            a -= 1 << bits
        self.cf = (a >> (n - 1)) & 1
        self.of = 0
        self.put(o[0], self.szp(a >> n, bits))

    def _rot(self, o, kind):
        bits = o[0].size * 8
        n = self._count(o)
        if n == 0:
            return
        a = self.get(o[0])
        mask = (1 << bits) - 1
        for _ in range(n):
            if kind == 'rol':
                c = (a >> (bits - 1)) & 1
                a = ((a << 1) | c) & mask
                self.cf = c
            elif kind == 'ror':
                c = a & 1
                a = (a >> 1) | (c << (bits - 1))
                self.cf = c
            elif kind == 'rcl':
                c = (a >> (bits - 1)) & 1
                a = ((a << 1) | self.cf) & mask
                self.cf = c
            else:
                c = a & 1
                a = (a >> 1) | (self.cf << (bits - 1))
                self.cf = c
        self.put(o[0], a)

    def op_rol(self, o, i): self._rot(o, 'rol')
    def op_ror(self, o, i): self._rot(o, 'ror')
    def op_rcl(self, o, i): self._rot(o, 'rcl')
    def op_rcr(self, o, i): self._rot(o, 'rcr')

    @staticmethod
    def sx(v, bits):
        return v - (1 << bits) if v >> (bits - 1) else v

    def op_mul(self, o, i):
        if o[0].size == 1:
            res = (self.r[AX] & 0xFF) * self.get(o[0])
            self.r[AX] = res & 0xFFFF
            self.cf = self.of = int(res > 0xFF)
        else:
            res = self.r[AX] * self.get(o[0])
            self.r[AX] = res & 0xFFFF
            self.r[DX] = (res >> 16) & 0xFFFF
            self.cf = self.of = int(self.r[DX] != 0)

    def op_imul(self, o, i):
        if len(o) == 1:
            if o[0].size == 1:
                res = self.sx(self.r[AX] & 0xFF, 8) * self.sx(self.get(o[0]), 8)
                self.r[AX] = res & 0xFFFF
                self.cf = self.of = int(not (-128 <= res < 128))
            else:
                res = self.sx(self.r[AX], 16) * self.sx(self.get(o[0]), 16)
                self.r[AX] = res & 0xFFFF
                self.r[DX] = (res >> 16) & 0xFFFF
                self.cf = self.of = int(not (-32768 <= res < 32768))
        else:
            res = self.sx(self.get(o[-2]), 16) * self.sx(self.get(o[-1]) & 0xFFFF, 16)
            self.put(o[0], res & 0xFFFF)
            self.cf = self.of = int(not (-32768 <= res < 32768))

    def op_div(self, o, i):
        d = self.get(o[0])
        if d == 0:
            raise Halt('divide by zero')
        if o[0].size == 1:
            n = self.r[AX]
            q, rem = divmod(n, d)
            self.r[AX] = ((rem & 0xFF) << 8) | (q & 0xFF)
        else:
            n = (self.r[DX] << 16) | self.r[AX]
            q, rem = divmod(n, d)
            self.r[AX] = q & 0xFFFF
            self.r[DX] = rem & 0xFFFF

    def op_idiv(self, o, i):
        if o[0].size == 1:
            d = self.sx(self.get(o[0]), 8)
            n = self.sx(self.r[AX], 16)
        else:
            d = self.sx(self.get(o[0]), 16)
            n = self.sx((self.r[DX] << 16) | self.r[AX], 32)
        if d == 0:
            raise Halt('divide by zero')
        q = abs(n) // abs(d)
        if (n < 0) != (d < 0):
            q = -q
        rem = n - q * d
        if o[0].size == 1:
            self.r[AX] = ((rem & 0xFF) << 8) | (q & 0xFF)
        else:
            self.r[AX] = q & 0xFFFF
            self.r[DX] = rem & 0xFFFF

    # capstone names 0x98/0x99 cwde/cdq even in 16 bit mode: they are CBW/CWD here.
    def op_cwde(self, o, i):
        self.r[AX] = self.sx(self.r[AX] & 0xFF, 8) & 0xFFFF

    op_cbw = op_cwde

    def op_cdq(self, o, i):
        self.r[DX] = 0xFFFF if self.r[AX] & 0x8000 else 0

    op_cwd = op_cdq

    def op_push(self, o, i):
        if o[0].type == X.X86_OP_REG and o[0].reg == X.X86_REG_SP:
            self.push((self.r[SP] - 2) & 0xFFFF)
        else:
            self.push(self.get(o[0]))

    def op_pop(self, o, i):
        v = self.pop()
        self.put(o[0], v)

    def op_pushf(self, o, i): self.push(self.flags())
    def op_popf(self, o, i): self.setflags(self.pop())

    def op_xchg(self, o, i):
        a = self.get(o[0])
        b = self.get(o[1])
        self.put(o[0], b)
        self.put(o[1], a)

    def op_lea(self, o, i):
        self.put(o[0], self.ea(o[1])[1])

    def _lptr(self, o, segname):
        s, off = self.ea(o[1])
        self.put(o[0], self.rw(s, off))
        self.seg[segname] = self.rw(s, off + 2)

    def op_les(self, o, i): self._lptr(o, 'es')
    def op_lds(self, o, i): self._lptr(o, 'ds')

    def op_jmp(self, o, i):
        if o[0].type == X.X86_OP_IMM:
            self.ip = o[0].imm & 0xFFFF
        else:
            self.ip = self.get(o[0])

    def op_ljmp(self, o, i):
        if len(o) == 2:
            self.seg['cs'] = o[0].imm & 0xFFFF
            self.ip = o[1].imm & 0xFFFF
        else:
            s, off = self.ea(o[0])
            self.ip = self.rw(s, off)
            self.seg['cs'] = self.rw(s, off + 2)

    def op_call(self, o, i):
        target = (o[0].imm & 0xFFFF) if o[0].type == X.X86_OP_IMM else self.get(o[0])
        self.push(self.ip)
        self.ip = target

    def op_lcall(self, o, i):
        if len(o) == 2:
            cs, ip = o[0].imm & 0xFFFF, o[1].imm & 0xFFFF
        else:
            s, off = self.ea(o[0])
            ip, cs = self.rw(s, off), self.rw(s, off + 2)
        self.push(self.seg['cs'])
        self.push(self.ip)
        self.seg['cs'] = cs
        self.ip = ip

    def op_ret(self, o, i):
        self.ip = self.pop()
        if o:
            self.r[SP] = (self.r[SP] + o[0].imm) & 0xFFFF

    def op_retf(self, o, i):
        self.ip = self.pop()
        self.seg['cs'] = self.pop()
        if o:
            self.r[SP] = (self.r[SP] + o[0].imm) & 0xFFFF

    def op_iret(self, o, i):
        self.ip = self.pop()
        self.seg['cs'] = self.pop()
        self.setflags(self.pop())

    def op_loop(self, o, i):
        self.r[CX] = (self.r[CX] - 1) & 0xFFFF
        if self.r[CX]:
            self.ip = o[0].imm & 0xFFFF

    def op_loope(self, o, i):
        self.r[CX] = (self.r[CX] - 1) & 0xFFFF
        if self.r[CX] and self.zf:
            self.ip = o[0].imm & 0xFFFF

    def op_loopne(self, o, i):
        self.r[CX] = (self.r[CX] - 1) & 0xFFFF
        if self.r[CX] and not self.zf:
            self.ip = o[0].imm & 0xFFFF

    def op_jcxz(self, o, i):
        if self.r[CX] == 0:
            self.ip = o[0].imm & 0xFFFF

    def op_cld(self, o, i): self.df = 0
    def op_std(self, o, i): self.df = 1
    def op_cli(self, o, i): self.ifl = 0
    def op_sti(self, o, i): self.ifl = 1
    def op_clc(self, o, i): self.cf = 0
    def op_stc(self, o, i): self.cf = 1
    def op_cmc(self, o, i): self.cf ^= 1
    def op_nop(self, o, i): pass

    def op_lahf(self, o, i):
        self.r[AX] = (self.r[AX] & 0xFF) | ((self.flags() & 0xFF) << 8)

    def op_sahf(self, o, i):
        self.setflags((self.flags() & 0xFF00) | (self.r[AX] >> 8))

    def op_xlatb(self, o, i):
        v = self.rb(self.seg['ds'], (self.r[BX] + (self.r[AX] & 0xFF)) & 0xFFFF)
        self.r[AX] = (self.r[AX] & 0xFF00) | v

    # ---- string ops
    def _str(self, kind, size, rep):
        step = -size if self.df else size
        while True:
            if rep and self.r[CX] == 0:
                return
            if kind == 'movs':
                srcseg = self.seg['ds']
                v = self.rb(srcseg, self.r[SI]) if size == 1 else self.rw(srcseg, self.r[SI])
                (self.wb if size == 1 else self.ww)(self.seg['es'], self.r[DI], v)
                self.r[SI] = (self.r[SI] + step) & 0xFFFF
                self.r[DI] = (self.r[DI] + step) & 0xFFFF
            elif kind == 'stos':
                v = self.r[AX] & (0xFF if size == 1 else 0xFFFF)
                (self.wb if size == 1 else self.ww)(self.seg['es'], self.r[DI], v)
                self.r[DI] = (self.r[DI] + step) & 0xFFFF
            elif kind == 'lods':
                v = self.rb(self.seg['ds'], self.r[SI]) if size == 1 else self.rw(self.seg['ds'], self.r[SI])
                if size == 1:
                    self.r[AX] = (self.r[AX] & 0xFF00) | v
                else:
                    self.r[AX] = v
                self.r[SI] = (self.r[SI] + step) & 0xFFFF
            elif kind == 'scas':
                v = self.rb(self.seg['es'], self.r[DI]) if size == 1 else self.rw(self.seg['es'], self.r[DI])
                a = self.r[AX] & (0xFF if size == 1 else 0xFFFF)
                self.sub(a, v, 0, size * 8)
                self.r[DI] = (self.r[DI] + step) & 0xFFFF
            elif kind == 'cmps':
                a = self.rb(self.seg['ds'], self.r[SI]) if size == 1 else self.rw(self.seg['ds'], self.r[SI])
                b = self.rb(self.seg['es'], self.r[DI]) if size == 1 else self.rw(self.seg['es'], self.r[DI])
                self.sub(a, b, 0, size * 8)
                self.r[SI] = (self.r[SI] + step) & 0xFFFF
                self.r[DI] = (self.r[DI] + step) & 0xFFFF
            if not rep:
                return
            self.r[CX] = (self.r[CX] - 1) & 0xFFFF
            if kind in ('scas', 'cmps'):
                if rep in ('repe', 'repz') and not self.zf:
                    return
                if rep in ('repne', 'repnz') and self.zf:
                    return

    def _strop(kind, size):
        def f(self, o, rep):
            self._str(kind, size, rep if isinstance(rep, str) else None)
        return f

    op_movsb = _strop('movs', 1); op_movsw = _strop('movs', 2)
    op_stosb = _strop('stos', 1); op_stosw = _strop('stos', 2)
    op_lodsb = _strop('lods', 1); op_lodsw = _strop('lods', 2)
    op_scasb = _strop('scas', 1); op_scasw = _strop('scas', 2)
    op_cmpsb = _strop('cmps', 1); op_cmpsw = _strop('cmps', 2)

    # ---- I/O
    def op_in(self, o, i):
        port = self.get(o[1])
        if port == 0x3DA:
            self.retrace = (self.retrace + 1) % 4
            v = 8 if self.retrace >= 2 else 0
        else:
            v = self.ports.get(port, 0)
        self.put(o[0], v)

    def op_out(self, o, i):
        self.ports[self.get(o[0])] = self.get(o[1])

    def op_hlt(self, o, i):
        raise Halt('hlt')

    def op_int(self, o, i):
        n = o[0].imm & 0xFF
        if self.rw(0, n * 4 + 2) != 0xF000 and n not in (0x21, 0x10, 0x16, 0x1A, 0x33, 0x15, 0x11, 0x12):
            # the game's own handler
            off, seg = self.rw(0, n * 4), self.rw(0, n * 4 + 2)
            self.push(self.flags())
            self.push(self.seg['cs'])
            self.push(self.ip)
            self.seg['cs'] = seg
            self.ip = off
            return
        getattr(self, 'int_%02x' % n, self.int_unknown)(n)

    def int_unknown(self, n):
        raise Halt('int %02x ax=%04x' % (n, self.r[AX]))
