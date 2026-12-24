#!/usr/bin/env python3
import os, socket, subprocess, time, sys

KEYMAP = {"\n": "ret", " ": "spc", "\t": "tab", ".": "dot", ",": "comma", "-": "minus",
          "/": "slash", "=": "equal", ";": "semicolon", "'": "apostrophe", "\\": "backslash"}

class Q:
    def __init__(self, iso, disk, mem=256, extra=None, sock="/tmp/mon.sock"):
        self.sock_path = sock
        if os.path.exists(sock): os.unlink(sock)
        cmd = ["qemu-system-x86_64", "-cdrom", iso, "-drive", f"file={disk},format=raw,if=ide,index=0",
               "-no-reboot", "-no-shutdown", "-vga", "virtio", "-display", "none",
               "-monitor", f"unix:{sock},server,nowait", "-serial", "file:/tmp/serial.log", "-m", str(mem)]
        cmd += extra or []
        self.p = subprocess.Popen(cmd, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                                  stderr=subprocess.DEVNULL, start_new_session=True)
        for _ in range(100):
            if os.path.exists(sock): break
            time.sleep(0.1)
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(sock); self.s.settimeout(5)
        time.sleep(0.3); self._drain()

    def _drain(self):
        self.s.settimeout(0.08)
        try:
            while self.s.recv(65536): pass
        except Exception: pass

    def cmd(self, c):
        self.s.sendall((c + "\n").encode()); time.sleep(0.05); self._drain()

    def wait(self, sec): time.sleep(sec)

    def key(self, k, hold=0.0):
        self.cmd(f"sendkey {k}"); time.sleep(0.08 + hold)

    def type(self, text):
        for ch in text:
            if ch in KEYMAP: k = KEYMAP[ch]
            elif ch.isupper(): k = "shift-" + ch.lower()
            else: k = ch
            self.key(k)

    def mouse_move(self, dx, dy):
        self.cmd(f"mouse_move {dx} {dy}"); time.sleep(0.05)

    def mouse_button(self, state):
        self.cmd(f"mouse_button {state}"); time.sleep(0.08)

    def click(self, state=1):
        self.mouse_button(state); self.mouse_button(0)

    def shot(self, png):
        ppm = png.rsplit(".", 1)[0] + ".ppm"
        self.cmd(f"screendump {ppm}"); time.sleep(0.4)
        try:
            from PIL import Image
            Image.open(ppm).save(png); os.unlink(ppm)
        except Exception as e:
            print("png convert failed", e)

    def quit(self):
        try: self.cmd("quit")
        except Exception: pass
        try: self.p.terminate()
        except Exception: pass
