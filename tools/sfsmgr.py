#!/usr/bin/env python3
import argparse
import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import sfsput

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DEFAULT_IMAGE = os.path.join(ROOT, "build", "kairox-uefi.img")
BLOCK = sfsput.BLOCK_SIZE
SFS_PART_TYPE = 0xDA
MAX_NAME = sfsput.NAME_MAX - 1

class PartDisk:

    def __init__(self, path, start_sector, sectors, writable):
        self.f = open(path, "r+b" if writable else "rb")
        self.base = start_sector * BLOCK
        self.total_sectors = sectors

    def read(self, block):
        self.f.seek(self.base + block * BLOCK)
        data = self.f.read(BLOCK)
        return bytearray(data.ljust(BLOCK, b"\x00"))

    def write(self, block, data):
        if block >= self.total_sectors:
            raise SystemExit("sfsmgr: block %d is past the end of the filesystem" % block)
        assert len(data) == BLOCK
        self.f.seek(self.base + block * BLOCK)
        self.f.write(data)

    def close(self):
        self.f.flush()
        self.f.close()

def find_sfs(path):
    with open(path, "rb") as f:
        head = f.read(BLOCK)
        size_sectors = os.path.getsize(path) // BLOCK
    if len(head) == BLOCK and struct.unpack_from("<I", head, 0)[0] == sfsput.SFS_MAGIC:
        return 0, size_sectors
    if head[510:512] == b"\x55\xaa":
        for i in range(4):
            e = head[446 + 16 * i: 446 + 16 * (i + 1)]
            start, count = struct.unpack_from("<II", e, 8)
            if e[4] == SFS_PART_TYPE and count >= 16:
                return start, count
    raise SystemExit("sfsmgr: no SFS filesystem in %s (format a raw image with tools/sfsput.py first)" % path)

def open_fs(args, writable):
    if args.image.startswith("/dev/") and not args.device:
        raise SystemExit("sfsmgr: %s looks like a real disk; pass --device to really use it" % args.image)
    if not os.path.exists(args.image):
        raise SystemExit("sfsmgr: %s does not exist (build it with `python3 build.py uefi-image`)" % args.image)
    start, sectors = find_sfs(args.image)
    disk = PartDisk(args.image, start, sectors, writable)
    if struct.unpack_from("<I", disk.read(0), 0)[0] != sfsput.SFS_MAGIC:
        disk.close()
        raise SystemExit("sfsmgr: the SFS partition in %s is not formatted" % args.image)
    return sfsput.SFS(disk), disk

def check_name(name):
    if not name or len(name.encode()) > MAX_NAME or "/" in name or \
            any(ord(c) <= 32 or ord(c) > 126 for c in name):
        raise SystemExit("sfsmgr: bad name %r (1-%d printable characters, no spaces or '/')" % (name, MAX_NAME))

def read_file(fs, name):
    found = fs._find_dirent(name)
    if not found:
        raise SystemExit("sfsmgr: no file named %r" % name)
    _, _, start, size = found
    out = bytearray()
    blk = start
    while blk and len(out) < size:
        buf = fs.disk.read(blk)
        out += buf[:min(sfsput.PAYLOAD_PER_BLOCK, size - len(out))]
        blk = sfsput.block_next(buf)
    if len(out) != size:
        raise SystemExit("sfsmgr: %r is damaged (expected %d bytes, found %d)" % (name, size, len(out)))
    return bytes(out)

def cmd_ls(fs, args):
    fs.list()
    free = sum(1 for b in range(fs.total_blocks) if not fs._bitmap_test(b))
    print("  %d of %d blocks free (%d KB)" % (free, fs.total_blocks, free * BLOCK // 1024))

def cmd_info(fs, args):
    free = sum(1 for b in range(fs.total_blocks) if not fs._bitmap_test(b))
    print("SFS: %d blocks x %d bytes = %d MB, %d blocks free (%d KB)" %
          (fs.total_blocks, BLOCK, fs.total_blocks * BLOCK // (1024 * 1024), free, free * BLOCK // 1024))

def cmd_put(fs, args):
    for spec in args.files:
        if "=" in spec:
            name, src = spec.split("=", 1)
        else:
            src, name = spec, os.path.basename(spec)
        check_name(name)
        if not os.path.isfile(src):
            raise SystemExit("sfsmgr: no such file: %s" % src)
        with open(src, "rb") as fh:
            fs.put(name, fh.read())

def cmd_get(fs, args):
    check_name(args.name)
    data = read_file(fs, args.name)
    out = args.output or args.name
    with open(out, "wb") as fh:
        fh.write(data)
    print("sfsmgr: wrote %d bytes to %s" % (len(data), out))

def cmd_cat(fs, args):
    check_name(args.name)
    sys.stdout.buffer.write(read_file(fs, args.name))

def cmd_rm(fs, args):
    for name in args.names:
        check_name(name)
        found = fs._find_dirent(name)
        if not found:
            raise SystemExit("sfsmgr: no file named %r" % name)
        block, index, start, _ = found
        fs._free_chain(start)
        buf = fs.disk.read(block)
        buf[index * sfsput.DIRENT_SIZE] = sfsput.TYPE_FREE
        fs.disk.write(block, bytes(buf))
        print("sfsmgr: removed %s" % name)
    fs._flush_bitmap()

def main(argv):
    def common(p, top):
        p.add_argument("-i", "--image", default=DEFAULT_IMAGE if top else argparse.SUPPRESS,
                       help="image or disk to use (default: %s)" % DEFAULT_IMAGE)
        p.add_argument("--device", action="store_true", default=False if top else argparse.SUPPRESS,
                       help="allow writing to a real disk (/dev/...)")
        return p

    ap = common(argparse.ArgumentParser(description="Manage files on a Kairox SFS filesystem."), True)
    sub = ap.add_subparsers(dest="cmd", required=True)
    sub.add_parser("ls", help="list files")
    sub.add_parser("info", help="filesystem size and free space")
    p = sub.add_parser("put", help="add or replace files")
    p.add_argument("files", nargs="+", metavar="[NAME=]FILE")
    p = sub.add_parser("get", help="copy a file out")
    p.add_argument("name")
    p.add_argument("-o", "--output")
    p = sub.add_parser("cat", help="print a file")
    p.add_argument("name")
    p = sub.add_parser("rm", help="delete files")
    p.add_argument("names", nargs="+")
    for sp in sub.choices.values():
        common(sp, False)
    args = ap.parse_args(argv)

    writable = args.cmd in ("put", "rm")
    fs, disk = open_fs(args, writable)
    try:
        {"ls": cmd_ls, "info": cmd_info, "put": cmd_put, "get": cmd_get,
         "cat": cmd_cat, "rm": cmd_rm}[args.cmd](fs, args)
    finally:
        disk.close()

if __name__ == "__main__":
    main(sys.argv[1:])
