#!/usr/bin/env python3
"""Inject small test .py files into FireLoom disk.img (exFAT) without root.
Compatible with FireLoom kernel driver (single name dentry, <=15 chars)
and Linux exfat (correct bitmap/FAT/checksum/hash).
Usage: python3 inject_exfat_tests.py [disk.img]
"""
import struct, sys, os, time

DISK = sys.argv[1] if len(sys.argv) > 1 else "disk.img"

def chksum16(data, skip23=False):
    c = 0
    for i, b in enumerate(data):
        if skip23 and i in (2, 3):
            continue
        c = (((c << 15) | (c >> 1)) + b) & 0xFFFF
    return c

def name_hash(s):
    up = s.upper().encode("utf-16-le")
    return chksum16(up)

def dos_date_time():
    # 2026-10-09 12:00:00 -> DOS date/time
    y, m, d = 2026, 10, 9
    hh, mm, ss = 12, 0, 0
    dos_date = ((y - 1980) << 9) | (m << 5) | d
    dos_time = (hh << 11) | (mm << 5) | (ss // 2)
    return dos_time, dos_date

FILES = {}

# 1) hello.py — smoke test piu' piccolo possibile
FILES["hello.py"] = b'''"""Hello FireLoom smoke test: python hello.py"""
print("Hello from FireLoom!")
print("2+3 =", 2 + 3)
'''

# 2) mouse.py — verifica che il mouse si aggiorni senza tastiera
FILES["mouse.py"] = b'''"""Mouse test: muovi il mouse senza premere tasti.
Il cursore deve muoversi fluido, il contatore sale a 30Hz."""
import tkloom as tk
import fireloom as disp

root = tk.Tk(width=640, height=400, title="Mouse test", bg="#151a28")
lbl = tk.Label(root, text="Muovi il mouse (senza tasti)!",
               fg="white", bg="#263550", width=400, height=30)
lbl.pack(pady=10)
cnt = tk.Label(root, text="frames: 0  mouse: -,-", fg="#9dd9ff")
cnt.pack(pady=6)

frames = [0]
last = [None]
def tick():
    frames[0] += 1
    m = disp.poll_mouse()
    if m:
        last[0] = m
    if last[0]:
        cnt.configure(text="frames: %d  mouse: %d,%d btn=%d" % (
            frames[0], last[0][0], last[0][1], last[0][2]))
    else:
        cnt.configure(text="frames: %d  mouse: -,- (muovi il mouse!)" % frames[0])
    root.after(33, tick)

tk.Button(root, text="Esci", command=root.quit,
          bg="#2463a5", fg="white").pack(pady=12)
root.after(33, tick)
root.mainloop()
print("mouse test chiuso, frames:", frames[0])
'''

# 3) gui_test.py — widgets base + tastiera non bloccante
FILES["gui_test.py"] = b'''"""GUI test: label, entry, button, lista. Tab+Invio per navigare."""
import tkloom as tk

root = tk.Tk(width=640, height=460, title="GUI test", bg="#151a28")
tk.Label(root, text="FireLoom GUI test", fg="white",
         bg="#263550", width=300, height=30).pack(pady=10)

e = tk.Entry(root, width=280, bg="#ffffffaa", fg="#111111")
e.pack(pady=6)
e.insert(0, "Traphael")

res = tk.Label(root, text="premi Saluta o Invio", fg="#9dd9ff")
res.pack(pady=4)

def greet():
    res.configure(text="Ciao, " + e.get() + "!")

tk.Button(root, text="Saluta", command=greet,
          bg="#2463a5", fg="white").pack(pady=8)

lb = tk.Listbox(root, width=280, height=90)
lb.pack(pady=6)
for i in range(5):
    lb.insert("end", "voce %d" % i)

tk.Button(root, text="Esci", command=root.quit,
          bg="#7a2e2e", fg="white").pack(pady=8)
root.mainloop()
print("gui test ok")
'''

# 4) tkex.py — copia corta di tkloom_example.py (nome <=15 char per il driver kernel)
with open("micropython/tkloom_example.py", "rb") as f:
    FILES["tkex.py"] = f.read()

# 5) doom1.wad — WAD shareware di DOOM (lo porta l'utente in doom/).
#    L'installer lo copia in program/doom/ sul disco installato.
if os.path.exists("doom/doom1.wad"):
    with open("doom/doom1.wad", "rb") as f:
        FILES["doom1.wad"] = f.read()
else:
    print("nota: doom/doom1.wad assente, salto (mettilo tu)")

# NOTA: installer.py NON va su disco: e' integrato nel kernel (frozen),
# si avvia solo col comando `install`. (Rimosso da qui apposta.)

for name in list(FILES):
    assert len(name) <= 15, f"nome troppo lungo per driver kernel: {name}"
    assert len(FILES[name]) > 0, f"file vuoto non supportato dal driver: {name}"

with open(DISK, "r+b") as f:
    lba0 = f.read(512)
    base = 0
    if lba0[3:11] == b"EXFAT   ":
        boot = lba0  # superfloppy (es. disk.img)
    else:
        # MBR con partizione exFAT (tipo 07), es. data.img a LBA 2048.
        assert lba0[510:512] == b"\x55\xAA", f"{DISK} non e' exFAT"
        for _i in range(4):
            _p = lba0[446 + _i * 16:446 + _i * 16 + 16]
            if _p[4] == 0x07:
                base = struct.unpack("<I", _p[8:12])[0]
                break
        assert base > 0, f"{DISK}: partizione exFAT non trovata"
        f.seek(base * 512)
        boot = f.read(512)
    assert boot[3:11] == b"EXFAT   ", f"{DISK} non e' exFAT"
    print(f"volume a LBA {base}")
    # Tutti gli offset nel boot (FAT, heap) sono relativi all'inizio volume:
    # somma la base per l'LBA assoluto su disco.
    def abs_seek(vol_sec):
        f.seek((base + vol_sec) * bps)
    fat_off = struct.unpack("<I", boot[0x50:0x54])[0]
    fat_len = struct.unpack("<I", boot[0x54:0x58])[0]
    heap_off = struct.unpack("<I", boot[0x58:0x5C])[0]
    cl_count = struct.unpack("<I", boot[0x5C:0x60])[0]
    root_cl = struct.unpack("<I", boot[0x60:0x64])[0]
    bps_shift = boot[0x6C]
    spc_shift = boot[0x6D]
    bps = 1 << bps_shift
    spc = 1 << spc_shift
    cl_size = bps * spc
    print(f"heap_off={heap_off} root_cl={root_cl} cl_size={cl_size} clusters={cl_count}")

    def cl_lba(cl):
        return heap_off + (cl - 2) * spc

    # --- FAT ---
    abs_seek(fat_off)
    fat_raw = bytearray(f.read(fat_len * bps))
    fat_n = len(fat_raw) // 4
    def fat_get(cl):
        return struct.unpack_from("<I", fat_raw, cl * 4)[0]
    def fat_set(cl, v):
        struct.pack_into("<I", fat_raw, cl * 4, v)

    # --- bitmap (cerca entry 0x81 nel root; i volumi formattati dal nostro
    # OS non ce l'hanno: in quel caso alloca solo via FAT, come il kernel) ---
    abs_seek(cl_lba(root_cl))
    root_raw = bytearray(f.read(cl_size))
    # trova bitmap: cerca entry 0x81 nel root
    bmp_cl, bmp_size = None, None
    for i in range(cl_size // 32):
        e = root_raw[i*32:(i+1)*32]
        if e[0] == 0x00:
            break
        if e[0] == 0x81:
            bmp_cl = struct.unpack_from("<I", e, 20)[0]
            bmp_size = struct.unpack_from("<Q", e, 24)[0]
    if bmp_cl:
        print(f"bitmap cluster={bmp_cl} size={bmp_size}")
        abs_seek(cl_lba(bmp_cl))
        bmp = bytearray(f.read((bmp_size + bps - 1) // bps * bps))
    else:
        print("nota: nessuna bitmap nel root (volume del nostro OS), uso solo FAT")
        bmp = None
    def bmp_used(cl):
        if bmp is None:
            return False
        bit = cl - 2
        return (bmp[bit // 8] >> (bit % 8)) & 1
    def bmp_set(cl):
        if bmp is None:
            return
        bit = cl - 2
        bmp[bit // 8] |= (1 << (bit % 8))

    # --- trova slot liberi nel root (cerca 0x00 END o entry cancellate 0x05/0x40/0x41) ---
    def find_free_slot(n):
        # ritorna indice dentry dove ci sono n slot consecutivi liberi/cancellati/END
        dents = cl_size // 32
        for i in range(dents - n + 1):
            ok = True
            for j in range(n):
                t = root_raw[(i+j)*32]
                if t in (0x00, 0x05, 0x40, 0x41):
                    continue
                ok = False
                break
            if ok:
                return i
        raise RuntimeError("root piena, servono %d slot" % n)

    next_free = [5]  # hint: dopo bitmap/upcase/root
    def alloc_clusters(nbytes):
        need = (nbytes + cl_size - 1) // cl_size
        found = []
        cl = next_free[0]
        while len(found) < need and cl < cl_count + 2:
            if not bmp_used(cl) and fat_get(cl) == 0:
                found.append(cl)
            cl += 1
        if len(found) < need:
            # ricomincia da capo
            found = []
            for cl in range(2, cl_count + 2):
                if not bmp_used(cl) and fat_get(cl) == 0:
                    found.append(cl)
                    if len(found) == need:
                        break
        assert len(found) == need, "spazio esaurito"
        for i, cl in enumerate(found):
            nxt = found[i+1] if i+1 < len(found) else 0xFFFFFFFF
            fat_set(cl, nxt)
            bmp_set(cl)
        next_free[0] = found[-1] + 1
        return found

    t_time, t_date = dos_date_time()
    def mk_entries(name, first_cl, size):
        nh = name_hash(name)
        # file entry (0x85): 32 byte
        fe = bytearray(32)
        fe[0] = 0x85
        fe[1] = 2  # num secondary
        # checksum bytes 2-3 calcolati dopo
        fe[4:6] = struct.pack("<H", 0x20)  # archive
        # timestamps: create/mod/access (time+date le16)
        struct.pack_into("<HHHHHH", fe, 8,
                         t_time, t_date, t_time, t_date, t_time, t_date)
        # stream entry (0xC0)
        se = bytearray(32)
        se[0] = 0xC0
        se[1] = 0x01  # FAT chain (come kernel FireLoom)
        se[3] = len(name)
        struct.pack_into("<H", se, 4, nh)
        struct.pack_into("<Q", se, 8, size)
        struct.pack_into("<I", se, 20, first_cl)
        struct.pack_into("<Q", se, 24, size)
        # name entry (0xC1)
        ne = bytearray(32)
        ne[0] = 0xC1
        ne[1] = 0x00
        utf = name.encode("utf-16-le")
        ne[2:2+len(utf)] = utf
        blob = bytes(fe) + bytes(se) + bytes(ne)
        cs = chksum16(blob[:32], skip23=False)  # placeholder, ricalcola corretto:
        # checksum esclude byte 2-3 della file entry
        full = bytearray(blob)
        cs = 0
        for i, b in enumerate(full):
            if i in (2, 3):
                continue
            cs = (((cs << 15) | (cs >> 1)) + b) & 0xFFFF
        full[2] = cs & 0xFF
        full[3] = (cs >> 8) & 0xFF
        return bytes(full[:32]), bytes(full[32:64]), bytes(full[64:96]), nh, cs

    for name, data in FILES.items():
        # evita duplicati: se esiste gia' con stesso nome, salta
        exists = False
        for i in range(cl_size // 32):
            e = root_raw[i*32:(i+1)*32]
            if e[0] == 0x00:
                break
            if e[0] == 0x85:
                se = root_raw[(i+1)*32:(i+2)*32]
                ne = root_raw[(i+2)*32:(i+3)*32]
                if se[0] == 0xC0 and ne[0] == 0xC1:
                    nl = se[3]
                    nm = ne[2:2+nl*2].decode("utf-16-le", errors="replace")
                    if nm == name:
                        exists = True
                        break
        if exists:
            print(f"- {name} gia' presente, salto")
            continue
        cls = alloc_clusters(len(data))
        # scrivi dati
        off = 0
        for cl in cls:
            chunk = data[off:off+cl_size]
            abs_seek(cl_lba(cl))
            buf = bytearray(cl_size)
            buf[:len(chunk)] = chunk
            f.write(buf)
            off += len(chunk)
        fe, se, ne, nh, cs = mk_entries(name, cls[0], len(data))
        slot = find_free_slot(3)
        root_raw[slot*32:(slot+1)*32] = fe
        root_raw[(slot+1)*32:(slot+2)*32] = se
        root_raw[(slot+2)*32:(slot+3)*32] = ne
        print(f"+ {name} ({len(data)} B) cluster={cls} slot={slot} hash={nh:#06x} csum={cs:#06x}")

    # scrivi root, FAT e (se c'e') bitmap
    abs_seek(cl_lba(root_cl))
    f.write(root_raw)
    abs_seek(fat_off)
    f.write(fat_raw)
    if bmp is not None:
        abs_seek(cl_lba(bmp_cl))
        # bitmap occupa bmp_size byte, ma il cluster e' cl_size: riscrivi tutto il cluster
        # rileggi cluster per preservare resto
        abs_seek(cl_lba(bmp_cl))
        cur = bytearray(f.read(cl_size))
        cur[:len(bmp)] = bmp
        abs_seek(cl_lba(bmp_cl))
        f.write(cur)
    f.flush()
    os.fsync(f.fileno())
print("OK — verifica con: /usr/sbin/fsck.exfat -v", DISK)
