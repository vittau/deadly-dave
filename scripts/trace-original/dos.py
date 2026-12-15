"""DOS and BIOS for emu.CPU, and the loader of UNPACKED_DAVE.EXE."""
import os, struct
from emu import CPU, Halt, AX, BX, CX, DX, SI, DI, SP, BP, EXE, ORIG_DIR

PSP_SEG = 0x0FF0
LOAD_SEG = 0x1000
MEM_TOP = 0xA000


class DOS(CPU):
    def load(self, path=EXE):
        d = open(path, 'rb').read()
        (sig, lastp, pages, nrel, hdrpar, minalloc, maxalloc, ss, sp, csum, ip, cs, relo, ovl) = \
            struct.unpack('<2sHHHHHHHHHHHHH', d[:28])
        size = pages * 512 - (512 - lastp if lastp else 0) - hdrpar * 16
        img = d[hdrpar * 16:hdrpar * 16 + size]
        base = LOAD_SEG * 16
        self.mem[base:base + len(img)] = img
        for k in range(nrel):
            off, seg = struct.unpack_from('<HH', d, relo + 4 * k)
            a = base + seg * 16 + off
            v = self.mem[a] | (self.mem[a + 1] << 8)
            v = (v + LOAD_SEG) & 0xFFFF
            self.mem[a] = v & 0xFF
            self.mem[a + 1] = v >> 8
        # PSP: memory top, an empty command tail, the environment
        p = PSP_SEG * 16
        self.mem[p:p + 2] = b'\xcd\x20'
        self.mem[p + 2:p + 4] = struct.pack('<H', MEM_TOP)
        env = 0x0F00
        e = env * 16
        envdata = b'PATH=C:\\\x00\x00\x01\x00C:\\DAVE.EXE\x00'
        self.mem[e:e + len(envdata)] = envdata
        self.mem[p + 0x2C:p + 0x2E] = struct.pack('<H', env)
        self.mem[p + 0x80] = 0
        self.mem[p + 0x81] = 0x0D
        # The BIOS handlers the game chains to: a bare IRET, which every
        # vector points to until the game sets its own.
        self.mem[0xFFF53] = 0xCF
        for n in range(256):
            self.ww(0, n * 4, 0xFF53)
            self.ww(0, n * 4 + 2, 0xF000)
        self.seg['cs'] = LOAD_SEG + cs
        self.ip = ip
        self.seg['ss'] = LOAD_SEG + ss
        self.r[SP] = sp
        self.seg['ds'] = self.seg['es'] = PSP_SEG
        self.heap_seg = LOAD_SEG + (len(img) + 15) // 16 + minalloc + 0x100
        self.image_end_seg = LOAD_SEG + (len(img) + 15) // 16

    # ------------------------------------------------------------- int 21h
    def ret_cf(self, ok, ax=None):
        if ax is not None:
            self.r[AX] = ax & 0xFFFF
        self.cf = 0 if ok else 1

    def int_21(self, n):
        ah = self.r[AX] >> 8
        al = self.r[AX] & 0xFF
        if ah == 0x30:
            self.r[AX] = 0x0005
            self.r[BX] = 0
            self.r[CX] = 0
        elif ah == 0x4A:      # resize: there is always room
            self.ret_cf(True)
        elif ah == 0x48:
            seg = self.heap_seg
            self.heap_seg += self.r[BX]
            if self.heap_seg > MEM_TOP:
                self.r[BX] = 0
                self.ret_cf(False, 8)
            else:
                self.ret_cf(True, seg)
        elif ah == 0x49:
            self.ret_cf(True)
        elif ah == 0x25:
            self.ww(0, al * 4, self.r[DX])
            self.ww(0, al * 4 + 2, self.seg['ds'])
            self.log('vector %02x -> %04x:%04x' % (al, self.seg['ds'], self.r[DX]))
        elif ah == 0x35:
            self.r[BX] = self.rw(0, al * 4)
            self.seg['es'] = self.rw(0, al * 4 + 2)
        elif ah == 0x44:
            if al == 0x00:
                self.r[DX] = 0x80D3 if self.r[BX] < 3 else 0x0002
                self.ret_cf(True)
            else:
                self.ret_cf(True, 0)
        elif ah == 0x3D or ah == 0x3C:
            name = self.cstr(self.seg['ds'], self.r[DX])
            path = os.path.join(ORIG_DIR, os.path.basename(name.replace('\\', '/')))
            if ah == 0x3D and not os.path.exists(path):
                self.log('open %s: missing' % name)
                self.ret_cf(False, 2)
                return
            data = bytearray(open(path, 'rb').read()) if ah == 0x3D else bytearray()
            h = self.next_handle
            self.next_handle += 1
            self.files[h] = [data, 0, name]
            self.log('open %s -> %d (%d bytes)' % (name, h, len(data)))
            self.ret_cf(True, h)
        elif ah == 0x3E:
            self.files.pop(self.r[BX], None)
            self.ret_cf(True)
        elif ah == 0x3F:
            h = self.r[BX]
            if h not in self.files:
                self.ret_cf(True, 0)
                return
            f = self.files[h]
            chunk = f[0][f[1]:f[1] + self.r[CX]]
            a = self.lin(self.seg['ds'], self.r[DX])
            self.mem[a:a + len(chunk)] = chunk
            f[1] += len(chunk)
            self.ret_cf(True, len(chunk))
        elif ah == 0x40:
            h = self.r[BX]
            a = self.lin(self.seg['ds'], self.r[DX])
            data = bytes(self.mem[a:a + self.r[CX]])
            if h in (1, 2):
                self.log('write: %r' % data)
            self.ret_cf(True, self.r[CX])
        elif ah == 0x42:
            h = self.r[BX]
            off = (self.r[CX] << 16) | self.r[DX]
            f = self.files.get(h)
            if f is None:
                self.ret_cf(True, 0)
                return
            if al == 0:
                f[1] = off
            elif al == 1:
                f[1] += off
            else:
                f[1] = len(f[0]) + (off - (1 << 32) if off & 0x80000000 else off)
            self.r[DX] = (f[1] >> 16) & 0xFFFF
            self.ret_cf(True, f[1] & 0xFFFF)
        elif ah == 0x2C:
            self.r[CX] = 0x0C00
            self.r[DX] = 0x0000
        elif ah == 0x2A:
            self.r[CX] = 1990
            self.r[DX] = 0x0101
        elif ah == 0x0B:
            self.r[AX] = self.r[AX] & 0xFF00
        elif ah == 0x4C:
            raise Halt('exit %d' % al)
        elif ah in (0x09, 0x02):
            self.log('dos print')
        else:
            raise Halt('int 21 ah=%02x' % ah)

    def cstr(self, seg, off):
        out = b''
        while True:
            c = self.rb(seg, off)
            if c == 0:
                return out.decode('latin1')
            out += bytes([c])
            off += 1

    # ------------------------------------------------------------- BIOS
    def int_10(self, n):
        ax = self.r[AX]
        if ax == 0x1A00:
            self.r[AX] = (ax & 0xFF00) | 0x1A
            self.r[BX] = 0x0008     # VGA with a colour display
        elif (ax >> 8) == 0x0F:
            self.r[AX] = 0x2813
            self.r[BX] &= 0x00FF
        elif (ax >> 8) == 0x12:
            self.r[BX] = 0x0003
            self.r[CX] = 0x0009
        # mode sets, palettes, cursor: nothing to do

    def int_16(self, n):
        ah = self.r[AX] >> 8
        if ah in (0x01, 0x11):
            self.zf = 1
            self.r[AX] = 0
        elif ah in (0x02, 0x12):
            self.r[AX] &= 0xFF00
        else:
            self.r[AX] = 0

    def int_1a(self, n):
        self.steps_ticks = getattr(self, 'steps_ticks', 0) + 1
        self.r[CX] = 0
        self.r[DX] = self.steps_ticks & 0xFFFF
        self.r[AX] &= 0xFF00

    def int_11(self, n):
        self.r[AX] = 0x0021

    def int_12(self, n):
        self.r[AX] = 640

    def int_15(self, n):
        self.cf = 1

    def int_33(self, n):
        self.r[AX] = 0

    def log(self, msg):
        if getattr(self, 'verbose', True):
            print('[dos] ' + msg)
