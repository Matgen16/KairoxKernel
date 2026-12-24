#!/usr/bin/env python3
"""
sfsput.py - inject a local file into a kairox SFS disk image.

The kernel's disk image (build/disk.img) starts life as 16MB of zero
bytes -- there's no way to get a file onto it except by booting the OS
and typing it in character by character through the `write` shell
command, which is fine for text files but useless for a binary
program. This tool speaks the exact on-disk format kernel/sfs.c reads
and writes (superblock, free-space bitmap, block-chained root
directory, block-chained file data) directly against the image file on
the host, so you can drop a binary onto the "disk" without ever
booting the kernel.

If the image has no valid SFS superblock yet (a fresh, all-zero image),
this formats it first, using the exact same total_blocks = image_size
/ 512 the kernel computes from the ATA IDENTIFY data at boot -- so a
disk formatted by this tool looks identical to one the kernel would
have formatted itself on first boot.

If a file with the given name already exists, its old contents are
freed and replaced (matching sfs_write's whole-file-replace semantics)
-- so re-running this after editing your program's source just works.

Usage:
    python3 tools/sfsput.py build/disk.img hello hello.bin
    python3 tools/sfsput.py build/disk.img --list build/disk.img
"""
import struct
import sys
import os

BLOCK_SIZE = 512
SFS_MAGIC = 0x31534653
NAME_MAX = 27
TYPE_FREE = 0
TYPE_FILE = 1

SB_FMT = "<5I"
SB_SIZE = struct.calcsize(SB_FMT)
DIRENT_FMT = "<B%dsII" % NAME_MAX
DIRENT_SIZE = struct.calcsize(DIRENT_FMT)
ENTRIES_PER_BLOCK = (BLOCK_SIZE - 4) // DIRENT_SIZE
PAYLOAD_PER_BLOCK = BLOCK_SIZE - 4

class Disk:

    def __init__(self, path):
        self.f = open(path, "r+b")
        self.f.seek(0, os.SEEK_END)
        self.total_sectors = self.f.tell() // BLOCK_SIZE

    def read(self, block):
        self.f.seek(block * BLOCK_SIZE)
        data = self.f.read(BLOCK_SIZE)
        if len(data) < BLOCK_SIZE:
            data += b"\x00" * (BLOCK_SIZE - len(data))
        return bytearray(data)

    def write(self, block, data):
        assert len(data) == BLOCK_SIZE
        self.f.seek(block * BLOCK_SIZE)
        self.f.write(data)

    def close(self):
        self.f.flush()
        self.f.close()

def block_next(buf):
    return struct.unpack_from("<I", buf, BLOCK_SIZE - 4)[0]

def block_set_next(buf, nxt):
    struct.pack_into("<I", buf, BLOCK_SIZE - 4, nxt)

class SFS:
    def __init__(self, disk):
        self.disk = disk
        buf = disk.read(0)
        magic, total_blocks, bitmap_start, bitmap_blocks, root_dir = struct.unpack_from(SB_FMT, buf, 0)
        if magic == SFS_MAGIC:
            self.total_blocks = total_blocks
            self.bitmap_start_block = bitmap_start
            self.bitmap_blocks = bitmap_blocks
            self.root_dir_block = root_dir
            self._load_bitmap()
        else:
            self._format()

    def _format(self):
        total_blocks = self.disk.total_sectors
        if total_blocks < 16:
            raise SystemExit("sfsput: image too small to format")

        bitmap_bytes = (total_blocks + 7) // 8
        bitmap_blocks = (bitmap_bytes + BLOCK_SIZE - 1) // BLOCK_SIZE

        self.total_blocks = total_blocks
        self.bitmap_start_block = 1
        self.bitmap_blocks = bitmap_blocks
        self.root_dir_block = 1 + bitmap_blocks

        self.bitmap = bytearray(bitmap_blocks * BLOCK_SIZE)

        reserved = self.root_dir_block + 1
        for b in range(min(reserved, total_blocks)):
            self._bitmap_set(b)
        self._flush_bitmap()

        root_buf = bytearray(BLOCK_SIZE)
        block_set_next(root_buf, 0)
        self.disk.write(self.root_dir_block, bytes(root_buf))

        self._write_superblock()
        print("sfsput: formatted %d-block (%d MB) image" % (total_blocks, total_blocks * BLOCK_SIZE // (1024 * 1024)))

    def _write_superblock(self):
        buf = bytearray(BLOCK_SIZE)
        struct.pack_into(SB_FMT, buf, 0, SFS_MAGIC, self.total_blocks,
                          self.bitmap_start_block, self.bitmap_blocks, self.root_dir_block)
        self.disk.write(0, bytes(buf))

    def _load_bitmap(self):
        self.bitmap = bytearray(self.bitmap_blocks * BLOCK_SIZE)
        for i in range(self.bitmap_blocks):
            self.bitmap[i * BLOCK_SIZE:(i + 1) * BLOCK_SIZE] = self.disk.read(self.bitmap_start_block + i)

    def _flush_bitmap(self):
        for i in range(self.bitmap_blocks):
            self.disk.write(self.bitmap_start_block + i, bytes(self.bitmap[i * BLOCK_SIZE:(i + 1) * BLOCK_SIZE]))

    def _bitmap_test(self, block):
        return (self.bitmap[block // 8] >> (block % 8)) & 1

    def _bitmap_set(self, block):
        self.bitmap[block // 8] |= (1 << (block % 8))

    def _bitmap_clear(self, block):
        self.bitmap[block // 8] &= ~(1 << (block % 8)) & 0xFF

    def _alloc_block(self):
        for b in range(self.root_dir_block + 1, self.total_blocks):
            if not self._bitmap_test(b):
                self._bitmap_set(b)
                return b
        raise SystemExit("sfsput: disk full")

    def _free_chain(self, start):
        cur = start
        while cur != 0:
            buf = self.disk.read(cur)
            nxt = block_next(buf)
            self._bitmap_clear(cur)
            cur = nxt

    def _iter_dir_blocks(self):
        block = self.root_dir_block
        while block != 0:
            buf = self.disk.read(block)
            yield block, buf
            block = block_next(buf)

    def _find_dirent(self, name):
        for block, buf in self._iter_dir_blocks():
            for i in range(ENTRIES_PER_BLOCK):
                off = i * DIRENT_SIZE
                typ, raw_name, start_block, size = struct.unpack_from(DIRENT_FMT, buf, off)
                if typ == TYPE_FILE and raw_name.split(b"\x00", 1)[0].decode() == name:
                    return block, i, start_block, size
        return None

    def _find_free_slot(self):
        prev_block = 0
        for block, buf in self._iter_dir_blocks():
            for i in range(ENTRIES_PER_BLOCK):
                off = i * DIRENT_SIZE
                typ = buf[off]
                if typ == TYPE_FREE:
                    return block, i
            prev_block = block

        new_block = self._alloc_block()
        new_buf = bytearray(BLOCK_SIZE)
        block_set_next(new_buf, 0)
        self.disk.write(new_block, bytes(new_buf))

        prev_buf = self.disk.read(prev_block)
        block_set_next(prev_buf, new_block)
        self.disk.write(prev_block, bytes(prev_buf))
        return new_block, 0

    def _write_dirent(self, block, index, typ, name, start_block, size):
        buf = self.disk.read(block)
        off = index * DIRENT_SIZE
        name_bytes = name.encode()[:NAME_MAX - 1]
        struct.pack_into(DIRENT_FMT, buf, off, typ, name_bytes, start_block, size)
        self.disk.write(block, bytes(buf))

    def put(self, name, data):
        if len(name.encode()) > NAME_MAX - 1:
            raise SystemExit("sfsput: name too long (max %d chars)" % (NAME_MAX - 1))

        existing = self._find_dirent(name)
        if existing:
            block, index, old_start, _old_size = existing
            if old_start != 0:
                self._free_chain(old_start)
        else:
            block, index = self._find_free_slot()

        first_block = 0
        prev_block = 0
        remaining = len(data)
        pos = 0
        while remaining > 0:
            b = self._alloc_block()
            if first_block == 0:
                first_block = b
            chunk = data[pos:pos + PAYLOAD_PER_BLOCK]
            blockbuf = bytearray(BLOCK_SIZE)
            blockbuf[:len(chunk)] = chunk
            block_set_next(blockbuf, 0)
            self.disk.write(b, bytes(blockbuf))

            if prev_block != 0:
                prevbuf = self.disk.read(prev_block)
                block_set_next(prevbuf, b)
                self.disk.write(prev_block, bytes(prevbuf))

            prev_block = b
            pos += len(chunk)
            remaining -= len(chunk)

        if len(data) == 0:
            first_block = 0

        self._write_dirent(block, index, TYPE_FILE, name, first_block, len(data))
        self._flush_bitmap()
        print("sfsput: wrote %d bytes as \"%s\" (%d blocks starting at %d)" %
              (len(data), name, (len(data) + PAYLOAD_PER_BLOCK - 1) // PAYLOAD_PER_BLOCK if data else 0, first_block))

    def list(self):
        count = 0
        for block, buf in self._iter_dir_blocks():
            for i in range(ENTRIES_PER_BLOCK):
                off = i * DIRENT_SIZE
                typ, raw_name, start_block, size = struct.unpack_from(DIRENT_FMT, buf, off)
                if typ == TYPE_FILE:
                    name = raw_name.split(b"\x00", 1)[0].decode()
                    print("  %-26s %d bytes (start block %d)" % (name, size, start_block))
                    count += 1
        if count == 0:
            print("  (empty)")

def main(argv):
    if len(argv) == 3 and argv[1] == "--list":
        image_path = argv[2]
        disk = Disk(image_path)
        SFS(disk).list()
        disk.close()
        return

    if len(argv) != 4:
        print(__doc__)
        raise SystemExit(1)

    _, image_path, name, src_path = argv
    if not os.path.exists(image_path):
        raise SystemExit("sfsput: %s doesn't exist -- run `make build/disk.img` first" % image_path)

    with open(src_path, "rb") as fh:
        data = fh.read()

    disk = Disk(image_path)
    sfs = SFS(disk)
    sfs.put(name, data)
    disk.close()

if __name__ == "__main__":
    main(sys.argv)
