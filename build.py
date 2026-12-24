#!/usr/bin/env python3
import argparse
import os
import platform
import shutil
import subprocess
import sys

ROOT = os.path.dirname(os.path.abspath(__file__))

OS = os.environ.get("KAIROX_FAKE_OS") or platform.system()
ARCH = os.environ.get("KAIROX_FAKE_ARCH") or platform.machine().lower()
IS_MAC = OS == "Darwin"
IS_LINUX = OS == "Linux"
NATIVE_X86 = ARCH in ("x86_64", "amd64")

def which(*names):
    for n in names:
        p = shutil.which(n)
        if p:
            return p
    return None

def run_out(cmd):
    try:
        return subprocess.run(cmd, capture_output=True, text=True, timeout=20).stdout.strip()
    except Exception:
        return ""

def brew_prefix(formula=None):
    if not shutil.which("brew"):
        return None
    out = run_out(["brew", "--prefix"] + ([formula] if formula else []))
    return out if out and os.path.isdir(out) else None

def first_existing(paths):
    for p in paths:
        if p and os.path.exists(p):
            return p
    return None

class Toolchain:

    def __init__(self, args):
        self.vars = {}
        self.found = {}
        self.notes = []
        self.problems = []
        self.args = args
        self.detect()

    def pick(self, label, override, candidates, hint):
        path = override or which(*candidates)
        self.found[label] = path
        if not path:
            self.problems.append(f"{label} not found. {hint}")
        return path

    def detect(self):
        a = self.args
        if IS_MAC:
            self.detect_mac()
        elif IS_LINUX:
            self.detect_linux()
        else:
            self.problems.append(
                f"{OS} is not supported by this script (Linux and macOS only). "
                "On Windows, use WSL2 and run this script inside it.")
            return
        self.pick("nasm", None, ["nasm"],
                  "Install it: " + ("brew install nasm" if IS_MAC else "sudo apt install nasm"))
        self.pick("xorriso", None, ["xorriso"],
                  "grub-mkrescue needs it: " + ("brew install xorriso" if IS_MAC else "sudo apt install xorriso mtools"))
        self.pick("qemu", None, ["qemu-system-x86_64"],
                  "Only needed for run/run-uefi: " + ("brew install qemu" if IS_MAC else "sudo apt install qemu-system-x86"))
        self.pick("mtools (mformat)", None, ["mformat"],
                  "grub-mkrescue needs it for the UEFI boot image: " + ("brew install mtools" if IS_MAC else "sudo apt install mtools"))
        if not self.found["qemu"]:
            self.problems.pop()
            self.notes.append("qemu-system-x86_64 not found: `build` works, `run` will not. "
                              + ("brew install qemu" if IS_MAC else "sudo apt install qemu-system-x86"))
        if a.ovmf_code or a.ovmf_vars:
            pass
        self.detect_ovmf()
        hostcc = which("gcc", "cc", "clang")
        self.found["host cc (tests)"] = hostcc
        if hostcc:
            self.vars["HOSTCC"] = hostcc

    def detect_linux(self):
        a = self.args
        if NATIVE_X86:
            cc = a.cc or which("gcc")
            ld = a.ld or which("ld")
            self.found["cc"], self.found["ld"] = cc, ld
            if not cc: self.problems.append("gcc not found. sudo apt install build-essential")
            if not ld: self.problems.append("ld not found. sudo apt install binutils")
            if a.cc: self.vars["CC"] = a.cc
            if a.ld: self.vars["LD"] = a.ld
        else:
            cc = a.cc or which("x86_64-linux-gnu-gcc", "x86_64-elf-gcc")
            ld = a.ld or which("x86_64-linux-gnu-ld", "x86_64-elf-ld")
            self.found["cc"], self.found["ld"] = cc, ld
            if cc and ld:
                self.vars["CC"], self.vars["LD"] = cc, ld
                self.notes.append(f"{ARCH} Linux: using the cross toolchain {os.path.basename(cc)}.")
            else:
                self.problems.append(
                    f"This is {ARCH} Linux, so the system gcc builds for the wrong CPU. "
                    "Install a cross toolchain: sudo apt install gcc-x86-64-linux-gnu binutils-x86-64-linux-gnu")
        mk = a.grub_mkrescue or which("grub-mkrescue", "grub2-mkrescue")
        self.found["grub-mkrescue"] = mk
        if not mk:
            self.problems.append("grub-mkrescue not found. sudo apt install grub-pc-bin grub-efi-amd64-bin grub-common "
                                 "(Fedora: grub2-tools-extra)")
        elif os.path.basename(mk) != "grub-mkrescue":
            self.vars["GRUB_MKRESCUE"] = mk
        if a.grub_dir:
            self.vars["GRUB_DIR"] = a.grub_dir

    def detect_mac(self):
        a = self.args
        hint = "brew install x86_64-elf-gcc x86_64-elf-binutils"
        cc = self.pick("cc (x86_64-elf)", a.cc, ["x86_64-elf-gcc"], hint)
        ld = self.pick("ld (x86_64-elf)", a.ld, ["x86_64-elf-ld"], hint)
        if cc: self.vars["CC"] = cc
        if ld: self.vars["LD"] = ld

        mk = a.grub_mkrescue or which("x86_64-elf-grub-mkrescue", "i686-elf-grub-mkrescue", "grub-mkrescue")
        self.found["grub-mkrescue"] = mk
        if not mk:
            self.problems.append("grub-mkrescue not found. Install a cross GRUB: "
                                 "brew tap nativeos/i386-elf-toolchain && brew install x86_64-elf-grub "
                                 "(or i686-elf-grub); Homebrew's plain `grub` strips the tools.")
        else:
            self.vars["GRUB_MKRESCUE"] = mk

        grub_dir = a.grub_dir
        if not grub_dir:
            cands = []
            for formula in ("i686-elf-grub", "x86_64-elf-grub"):
                bp = brew_prefix(formula)
                if bp:
                    cands += [os.path.join(bp, "lib", t, "grub", "i386-pc") for t in ("i686-elf", "x86_64-elf")]
            if mk:
                real = os.path.realpath(mk)
                base = os.path.dirname(os.path.dirname(real))
                cands += [os.path.join(base, "lib", t, "grub", "i386-pc") for t in ("i686-elf", "x86_64-elf")]
            d = first_existing(cands)
            if d and os.path.exists(os.path.join(d, "boot_hybrid.img")):
                grub_dir = d
        if grub_dir:
            self.vars["GRUB_DIR"] = grub_dir
            self.found["grub i386-pc dir"] = grub_dir
            self.notes.append("macOS: GRUB_DIR (BIOS images) makes a BIOS-only ISO, so `run-uefi` builds a separate "
                              "ISO without it and switches automatically.")
        else:
            self.found["grub i386-pc dir"] = None
            self.notes.append("Could not find GRUB's i386-pc images. If `make run` says \"no bootable device\", "
                              "pass --grub-dir (see the comments in the Makefile).")

    def detect_ovmf(self):
        a = self.args
        code = a.ovmf_code
        vars_ = a.ovmf_vars
        if IS_MAC:
            bp = brew_prefix()
            qp = brew_prefix("qemu")
            roots = [os.path.join(p, "share", "qemu") for p in (qp, bp) if p]
            code = code or first_existing([os.path.join(r, "edk2-x86_64-code.fd") for r in roots])
            vars_ = vars_ or first_existing([os.path.join(r, "edk2-i386-vars.fd") for r in roots])
        else:
            code = code or first_existing(["/usr/share/OVMF/OVMF_CODE_4M.fd", "/usr/share/OVMF/OVMF_CODE.fd",
                                           "/usr/share/edk2/ovmf/OVMF_CODE.fd", "/usr/share/qemu/OVMF_CODE.fd"])
            vars_ = vars_ or first_existing(["/usr/share/OVMF/OVMF_VARS_4M.fd", "/usr/share/OVMF/OVMF_VARS.fd",
                                             "/usr/share/edk2/ovmf/OVMF_VARS.fd", "/usr/share/qemu/OVMF_VARS.fd"])
        self.found["OVMF code (UEFI)"] = code
        self.found["OVMF vars (UEFI)"] = vars_
        if code: self.vars["OVMF_CODE"] = code
        if vars_: self.vars["OVMF_VARS_SRC"] = vars_
        self.ovmf_ok = bool(code and vars_)

        efi_dirs = ["/usr/lib/grub/x86_64-efi", "/usr/lib64/grub/x86_64-efi", "/usr/share/grub/x86_64-efi"]
        if IS_MAC:
            for f in ("x86_64-elf-grub", "i686-elf-grub"):
                bp = brew_prefix(f)
                if bp:
                    efi_dirs += [os.path.join(bp, "lib", t, "grub", "x86_64-efi") for t in ("x86_64-elf", "i686-elf")]
        efi = first_existing(efi_dirs)
        self.found["GRUB EFI modules"] = efi
        mks = which("grub-mkstandalone", "x86_64-elf-grub-mkstandalone", "i686-elf-grub-mkstandalone",
                    "grub2-mkstandalone")
        self.found["grub-mkstandalone"] = mks
        if mks and os.path.basename(mks) != "grub-mkstandalone":
            self.vars["GRUB_MKSTANDALONE"] = mks
        if efi and IS_MAC:
            self.vars["GRUB_EFI_DIR"] = efi
        if not efi:
            self.notes.append("GRUB's x86_64-efi modules were not found, so the ISO will NOT boot under UEFI "
                              "(OVMF says \"failed to load Boot0001 ... Not Found\"). "
                              + ("Install the cross GRUB package that includes them." if IS_MAC
                                 else "sudo apt install grub-efi-amd64-bin mtools") + ", then rebuild.")

def doctor(tc):
    print(f"platform: {OS} / {ARCH}")
    width = max(len(k) for k in tc.found) + 2
    for label, path in tc.found.items():
        print(f"  {label:<{width}} {path if path else 'MISSING'}")
    if tc.vars:
        print("make variables that will be passed:")
        for k, v in tc.vars.items():
            print(f"  {k}={v}")
    for n in tc.notes:
        print("note:", n)
    for p in tc.problems:
        print("problem:", p)
    if not tc.problems:
        print("ready: python3 build.py")
    return 1 if tc.problems else 0

def main():
    if len(sys.argv) > 1 and sys.argv[1] == "sfs":
        sys.exit(subprocess.call([sys.executable, os.path.join(ROOT, "tools", "sfsmgr.py")] + sys.argv[2:]))
    ap = argparse.ArgumentParser(description="Build and run Kairox on Linux or macOS.",
                                 usage="build.py [options] [build|doctor|run|run-uefi|test|test-m4|test-m6|win-demo|m4-demo|uefi-image|clean] [-- make-args]")
    ap.add_argument("command", nargs="?", default="build",
                    choices=["build", "doctor", "run", "run-uefi", "test", "test-host", "test-m4", "test-m6", "win-demo", "m4-demo", "uefi-image", "clean"])
    ap.add_argument("-n", "--dry-run", action="store_true", help="print the make command, do not run it")
    ap.add_argument("--put", action="append", default=[], metavar="NAME=PATH",
                    help="uefi-image: add this file to the SFS partition (repeatable)")
    ap.add_argument("--no-demo", action="store_true", help="uefi-image: leave out the M4 demo files")
    for name in ("cc", "ld", "grub-mkrescue", "grub-dir", "ovmf-code", "ovmf-vars"):
        ap.add_argument("--" + name, default=os.environ.get(name.replace("-", "_").upper()))
    args, extra = ap.parse_known_args()
    if extra and extra[0] == "--":
        extra = extra[1:]

    tc = Toolchain(args)
    if args.command == "doctor":
        sys.exit(doctor(tc))

    target = {"build": "all", "run": "run", "run-uefi": "run-uefi", "test": "test-host", "test-host": "test-host",
              "test-m4": "test-m4", "test-m6": "test-m6", "win-demo": "win-demo", "m4-demo": "m4-demo", "uefi-image": "uefi-image",
              "clean": "clean"}[args.command]

    needs_cross = args.command in ("build", "run", "run-uefi", "win-demo", "uefi-image")
    blocking = list(tc.problems) if needs_cross else [p for p in tc.problems if "host" in p]
    if args.command in ("test", "test-host", "test-m4", "test-m6") and not tc.found.get("host cc (tests)"):
        blocking = ["no host C compiler found (gcc/clang)."]
    if args.command == "run-uefi" and not tc.ovmf_ok:
        blocking.append("OVMF firmware not found. " + ("brew install qemu (ships edk2 firmware)" if IS_MAC
                        else "sudo apt install ovmf") + ", or pass --ovmf-code and --ovmf-vars.")
    if args.command == "uefi-image":
        blocking = [p for p in blocking if not p.startswith(("grub-mkrescue", "xorriso"))]
        if not tc.found.get("grub-mkstandalone"):
            blocking.append("grub-mkstandalone not found. " + ("brew tap nativeos/i386-elf-toolchain && brew install x86_64-elf-grub"
                            if IS_MAC else "sudo apt install grub-common grub-efi-amd64-bin"))
        if not tc.found.get("GRUB EFI modules"):
            blocking.append("GRUB's x86_64-efi modules not found (needed to make BOOTX64.EFI). "
                            + ("Use a cross GRUB that includes them." if IS_MAC else "sudo apt install grub-efi-amd64-bin"))
    if args.command in ("run", "run-uefi") and not tc.found.get("qemu"):
        blocking.append("qemu-system-x86_64 not found.")
    if blocking:
        print(f"Cannot {args.command} on {OS}/{ARCH}:", file=sys.stderr)
        for p in blocking:
            print("  -", p, file=sys.stderr)
        print("Run `python3 build.py doctor` for the full picture.", file=sys.stderr)
        sys.exit(1)

    try:
        mk_text = open(os.path.join(ROOT, "Makefile"), encoding="utf-8", errors="replace").read()
        if not any(line.startswith(target + ":") for line in mk_text.splitlines()):
            print(f"Makefile has no `{target}` target: it is older than this build.py. "
                  "Use the Makefile from the same KairoxKernel-m4.zip.", file=sys.stderr)
            sys.exit(1)
    except OSError:
        pass

    make = which("gmake", "make") or "make"
    passed = tc.vars if needs_cross else ({"HOSTCC": tc.vars["HOSTCC"]} if "HOSTCC" in tc.vars else {})
    if needs_cross and "GRUB_DIR" in passed:
        passed = dict(passed)
        mode = "uefi" if args.command == "run-uefi" else "bios"
        if mode == "uefi":
            del passed["GRUB_DIR"]
        stamp = os.path.join(ROOT, "build", ".iso-mode")
        old = open(stamp).read().strip() if os.path.exists(stamp) else None
        iso = os.path.join(ROOT, "build", "os.iso")
        if old != mode and os.path.exists(iso) and not args.dry_run:
            print(f"note: ISO was built for {old or 'an unknown mode'}, rebuilding it for {mode}.")
            os.remove(iso)
        if not args.dry_run:
            os.makedirs(os.path.dirname(stamp), exist_ok=True)
            open(stamp, "w").write(mode)
    if args.command == "uefi-image":
        for spec in args.put:
            if "=" not in spec or not os.path.isfile(spec.split("=", 1)[1]):
                print("build.py: --put wants NAME=PATH with an existing file, got %r" % spec, file=sys.stderr)
                sys.exit(1)
        if args.put:
            extra.append("UEFI_EXTRA=" + " ".join(args.put))
        if args.no_demo:
            extra.append("UEFI_NO_DEMO=1")
        tc.notes.append("uefi-image: UEFI only, written to a WHOLE USB stick (Etcher, or dd to /dev/rdiskN / "
                        "/dev/sdX; that erases it). The kernel only reads the SFS partition from a USB drive.")
    cmd = [make, target] + [f"{k}={v}" for k, v in passed.items()] + extra
    for n in tc.notes if needs_cross else []:
        print("note:", n)
    print("+", " ".join(cmd))
    if args.dry_run:
        return
    sys.exit(subprocess.call(cmd, cwd=ROOT))

if __name__ == "__main__":
    main()
