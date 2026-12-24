#!/usr/bin/env python3
import argparse
import os
import shutil
import struct
import subprocess
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sfsput

SECTOR = 512
ALIGN = 2048
SFS_PART_TYPE = 0xDA
MAX_SFS_SECTORS = 65536
PT_OFFSET = 446

def entry(boot, ptype, start, count):
    return struct.pack("<B3BB3BII", 0x80 if boot else 0x00, 0xFE, 0xFF, 0xFF,
                       ptype, 0xFE, 0xFF, 0xFF, start, count)

def run(cmd):
    try:
        subprocess.run(cmd, check=True, capture_output=True)
    except FileNotFoundError:
        raise SystemExit("mkuefi: %s not found -- install mtools (brew install mtools)" % cmd[0])
    except subprocess.CalledProcessError as e:
        raise SystemExit("mkuefi: %s failed:\n%s" % (" ".join(cmd), e.stderr.decode(errors="replace")))

def build_esp(path, size_mb, efi, kernel, cfg):
    with open(path, "wb") as f:
        f.truncate(size_mb * 1024 * 1024)
    run(["mformat", "-i", path, "-v", "KAIROX", "::"])
    for d in ("::/EFI", "::/EFI/BOOT", "::/boot", "::/boot/grub"):
        run(["mmd", "-i", path, d])
    run(["mcopy", "-i", path, efi, "::/EFI/BOOT/BOOTX64.EFI"])
    run(["mcopy", "-i", path, kernel, "::/boot/kernel.elf"])
    run(["mcopy", "-i", path, cfg, "::/boot/grub/grub.cfg"])

def build_sfs(path, sectors, puts):
    with open(path, "wb") as f:
        f.truncate(sectors * SECTOR)
    disk = sfsput.Disk(path)
    fs = sfsput.SFS(disk)
    for spec in puts:
        if "=" not in spec:
            raise SystemExit("mkuefi: --put wants NAME=PATH, got %r" % spec)
        name, src = spec.split("=", 1)
        with open(src, "rb") as fh:
            fs.put(name, fh.read())
    disk.close()

def build(args):
    for p in (args.efi, args.kernel, args.cfg):
        if not os.path.isfile(p):
            raise SystemExit("mkuefi: missing %s" % p)

    esp_sectors = args.esp_mb * 1024 * 1024 // SECTOR
    sfs_sectors = min(args.sfs_mb * 1024 * 1024 // SECTOR, MAX_SFS_SECTORS)
    if sfs_sectors < 16:
        raise SystemExit("mkuefi: --sfs-mb too small")
    esp_start = ALIGN
    sfs_start = (esp_start + esp_sectors + ALIGN - 1) // ALIGN * ALIGN

    tmp = tempfile.mkdtemp()
    try:
        esp_path = os.path.join(tmp, "esp.img")
        sfs_path = os.path.join(tmp, "sfs.img")
        build_esp(esp_path, args.esp_mb, args.efi, args.kernel, args.cfg)
        build_sfs(sfs_path, sfs_sectors, args.put)

        mbr = bytearray(SECTOR)
        mbr[PT_OFFSET:PT_OFFSET + 16] = entry(True, args.esp_type, esp_start, esp_sectors)
        mbr[PT_OFFSET + 16:PT_OFFSET + 32] = entry(False, SFS_PART_TYPE, sfs_start, sfs_sectors)
        mbr[510:512] = b"\x55\xaa"

        os.makedirs(os.path.dirname(os.path.abspath(args.output)), exist_ok=True)
        with open(args.output, "wb") as out:
            out.write(mbr)
            out.write(b"\x00" * (esp_start * SECTOR - out.tell()))
            with open(esp_path, "rb") as f:
                shutil.copyfileobj(f, out)
            out.write(b"\x00" * (sfs_start * SECTOR - out.tell()))
            with open(sfs_path, "rb") as f:
                shutil.copyfileobj(f, out)
    finally:
        shutil.rmtree(tmp, ignore_errors=True)

    print("mkuefi: partition 1 = ESP (type 0x%02x) start %d, %d MiB" % (args.esp_type, esp_start, args.esp_mb))
    print("mkuefi: partition 2 = SFS (type 0xda) start %d, %d MiB" % (sfs_start, sfs_sectors * SECTOR // (1024 * 1024)))

def verify(path):
    size_sectors = os.path.getsize(path) // SECTOR
    with open(path, "rb") as f:
        mbr = f.read(SECTOR)
    if mbr[510:512] != b"\x55\xaa":
        print("FAIL: no MBR signature")
        return False
    parts = []
    for i in range(4):
        e = mbr[PT_OFFSET + 16 * i: PT_OFFSET + 16 * (i + 1)]
        parts.append((e[0], e[4], struct.unpack_from("<I", e, 8)[0], struct.unpack_from("<I", e, 12)[0]))
    print("MBR partitions:")
    for i, (boot, t, s, c) in enumerate(parts):
        if c:
            print("  %d: type 0x%02x  start %-8d sectors %-8d%s" % (i + 1, t, s, c, "  [boot]" if boot == 0x80 else ""))
    ok = True
    sfs = [p for p in parts if p[1] == SFS_PART_TYPE and p[3] >= 16]
    if not sfs:
        print("FAIL: no SFS (0xDA) partition")
        return False
    _, _, s, c = sfs[0]
    if s + c > size_sectors:
        print("FAIL: SFS partition runs past end of image")
        ok = False
    with open(path, "rb") as f:
        f.seek(s * SECTOR)
        sb = f.read(SECTOR)
    magic, total, _bs, bb, root = struct.unpack_from(sfsput.SB_FMT, sb, 0)
    if magic != sfsput.SFS_MAGIC or total > MAX_SFS_SECTORS or total > c:
        print("FAIL: bad SFS superblock (magic 0x%08x, total %d)" % (magic, total))
        ok = False
    esp = [p for p in parts if p[1] in (0xEF, 0x0B, 0x0C) and p[3]]
    if not esp:
        print("FAIL: no EFI/FAT boot partition")
        ok = False
    elif shutil.which("mdir"):
        off = esp[0][2] * SECTOR
        r = subprocess.run(["mdir", "-i", "%s@@%d" % (path, off), "-/", "::"], capture_output=True)
        out = r.stdout.decode(errors="replace").lower()
        for need in ("bootx64", "kernel"):
            if need not in out:
                print("FAIL: boot partition is missing %s" % need)
                ok = False
    if ok:
        print("OK: SFS superblock valid (%d blocks), boot partition present" % total)
    return ok

def main():
    ap = argparse.ArgumentParser(description="Build one UEFI USB image: boot partition + SFS partition.")
    ap.add_argument("--efi", default="build/BOOTX64.EFI")
    ap.add_argument("--kernel", default="build/kernel.elf")
    ap.add_argument("--cfg", default="build/grub-uefi.cfg")
    ap.add_argument("-o", "--output", default="build/kairox-uefi.img")
    ap.add_argument("--esp-mb", type=int, default=64, help="boot partition size in MiB")
    ap.add_argument("--sfs-mb", type=int, default=32, help="SFS partition size in MiB (max 32)")
    ap.add_argument("--esp-type", type=lambda x: int(x, 0), default=0xEF,
                    help="MBR type of the boot partition (default 0xEF; try 0x0c if your firmware ignores it)")
    ap.add_argument("--put", action="append", default=[], metavar="NAME=PATH")
    ap.add_argument("--verify", metavar="IMG")
    args = ap.parse_args()

    if args.verify:
        sys.exit(0 if verify(args.verify) else 1)
    build(args)
    print()
    if not verify(args.output):
        raise SystemExit(1)
    print("\nImage ready: %s" % args.output)

if __name__ == "__main__":
    main()
