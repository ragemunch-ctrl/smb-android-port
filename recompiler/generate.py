#!/usr/bin/env python3
"""Turns the user's own SuperMeatBoy.exe into the C sources the Android app is built from.
Nothing from the game is stored in this repository: everything written here comes from the file you point it at."""
import hashlib, os, shutil, struct, sys, time
sys.dont_write_bytecode = True
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from recomp import PE, Translator, emit, find_extra_entries

KNOWN_SHA256 = 'a559c65cef15fb29d93504823c8c1cdbf16afa5f7daecd3643e104beb5c55bca'   # Steam release of SuperMeatBoy.exe (x86)


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as f:
        for b in iter(lambda: f.read(1 << 20), b''):
            h.update(b)
    return h.hexdigest()


def image_and_imports(pe):
    d = pe.d
    hi = max(va + max(vs, len(x)) for va, vs, x in pe.sec.values())
    img = bytearray(hi - pe.base)
    for va, vs, x in pe.sec.values():
        img[va - pe.base:va - pe.base + len(x)] = x
    p = struct.unpack_from('<I', d, 0x3c)[0]
    h = struct.unpack_from('<I', d, p + 84)[0]
    img[:h] = d[:h]                      # keep the PE headers: the C runtime reads them

    def off(rva):
        n = struct.unpack_from('<H', d, p + 6)[0]; o = struct.unpack_from('<H', d, p + 20)[0]
        for i in range(n):
            vs, va, rs, ro = struct.unpack_from('<IIII', d, p + 24 + o + 40 * i + 8)
            if va <= rva < va + max(vs, rs):
                return ro + rva - va
    o = off(struct.unpack_from('<I', d, p + 24 + 96 + 8)[0]); out = []
    while True:
        oft, _, _, name, ft = struct.unpack_from('<IIIII', d, o)
        if not name:
            break
        dll = d[off(name):].split(b'\0')[0].decode().split('.')[0]; k = 0
        while True:
            t = struct.unpack_from('<I', d, off(oft or ft) + 4 * k)[0]
            if not t:
                break
            nm = dll + '_ord%d' % (t & 0xffff) if t >> 31 else d[off(t) + 2:].split(b'\0')[0].decode()
            out.append('%x %s' % (pe.base + ft + 4 * k, nm)); k += 1
        o += 20
    return bytes(img), '\n'.join(out)


def main(exe, outdir, force=False, runtime_h=None, say=print):
    got = sha256(exe)
    if got != KNOWN_SHA256:
        say('This SuperMeatBoy.exe is not the version this tool was written for.')
        say('  expected sha256 ' + KNOWN_SHA256); say('  found    sha256 ' + got)
        if not force:
            say('Stopping. (Use --force to try anyway; it will most likely not work.)')
            return 2
    pe = PE(exe); t = Translator(pe)
    t0 = time.time()
    t.extra_seeds = find_extra_entries(t)
    say('translating the game code (about 20 seconds) ...')
    ok, bad = t.all()
    os.makedirs(outdir, exist_ok=True)
    for f in os.listdir(outdir):
        if f.endswith(('.c', '.h', '.bin', '.txt')):
            os.remove(os.path.join(outdir, f))
    emit(ok, ok.keys(), outdir)
    img, imp = image_and_imports(pe)
    open(os.path.join(outdir, 'image.bin'), 'wb').write(img)
    open(os.path.join(outdir, 'imports.txt'), 'w').write(imp)
    shutil.copy(runtime_h or os.path.join(os.path.dirname(os.path.abspath(__file__)), 'runtime.h'), outdir)
    say('functions translated %d, failed %d (%.0fs)' % (len(ok), len(bad), time.time() - t0))
    return 0


if __name__ == '__main__':
    a = [x for x in sys.argv[1:] if not x.startswith('--')]
    sys.exit(main(a[0], a[1], '--force' in sys.argv))
