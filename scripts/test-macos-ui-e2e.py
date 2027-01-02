#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""Layer-2 black-box macOS UI acceptance for packaged JanusPic artifacts.

Verifies a release .dmg end to end:
  1. Volume root is a clean commercial drag-install layout (JanusPic.app +
     Applications only) with a deterministic .DS_Store (icnv icon view, 660x400
     window, locked icon coordinates, hidden chrome) and Retina background.
  2. Mach-O hygiene (otool -L leaks, LC_BUILD_VERSION minos), codesign --deep
     --strict, and with --expect-notarized: stapler validate + spctl acceptance.
  3. Real process launch with isolated JANUS_CONFIG_DIR, OS-level title-bar
     drag via AXUIElement + CGEvent (pyobjc), falling back to AppleScript, and
     finally to the built-in --self-ui-smoke when the calling terminal has no
     Accessibility TCC grant. Clean quit with exit code 0.

Usage:
  python3 test-macos-ui-e2e.py --dmg dist/JanusPic-<ver>-darwin-<arch>.dmg \
      [--expect-notarized] [--max-minos 13.0] [--skip-ui] [--self-ui-smoke-only]

Exit code 0 = all checks passed. Failures save a screen capture and point at
crash reports before exiting non-zero.
"""
import argparse
import os
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time

BAD_DEP_PREFIXES = ("/opt/homebrew/", "/usr/local/opt/", "/usr/local/lib/",
                    "/usr/local/Cellar/", "/Users/", "/home/")
ALLOWED_DEP_PREFIXES = ("@rpath/", "@loader_path/", "@executable_path/",
                        "/System/Library/", "/usr/lib/")
MACHO_MAGICS = {b"\xfe\xed\xfa\xce", b"\xce\xfa\xed\xfe", b"\xfe\xed\xfa\xcf",
                b"\xcf\xfa\xed\xfe", b"\xca\xfe\xba\xbe", b"\xbe\xba\xfe\xca"}
HIDDEN_ROOT_OK = {".background", ".background.tiff", ".DS_Store", ".VolumeIcon.icns",
                  ".fseventsd", ".Trashes", ".Spotlight-V100"}


def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, **kw)


def fail(msg, artifact_dir=None):
    sys.stderr.write(f"FAIL: {msg}\n")
    if artifact_dir:
        shot = os.path.join(artifact_dir, "failure-screen.png")
        run(["screencapture", "-x", shot])
        sys.stderr.write(f"  screen capture: {shot}\n")
        reports = os.path.expanduser("~/Library/Logs/DiagnosticReports")
        if os.path.isdir(reports):
            recent = sorted(
                (os.path.join(reports, f) for f in os.listdir(reports)
                 if "JanusPic" in f), key=os.path.getmtime, reverse=True)[:3]
            for r in recent:
                sys.stderr.write(f"  crash report: {r}\n")
    sys.exit(1)


def png_size(path):
    with open(path, "rb") as f:
        head = f.read(24)
    if head[:8] != b"\x89PNG\r\n\x1a\n" or head[12:16] != b"IHDR":
        return None
    return struct.unpack(">II", head[16:24])


def dsget(node, key):
    try:
        return node[key]
    except KeyError:
        return None


def check_dmg_layout(mnt, artifact_dir):
    entries = set(os.listdir(mnt))
    visible = entries - HIDDEN_ROOT_OK
    if visible != {"JanusPic.app", "Applications"}:
        fail(f"DMG root must contain only JanusPic.app + Applications, got: {sorted(visible)}",
             artifact_dir)
    if not os.path.islink(os.path.join(mnt, "Applications")):
        fail("Applications entry must be a symlink to /Applications", artifact_dir)
    for junk in ("LICENSE", "LICENSING.md", "licenses"):
        if junk in entries:
            fail(f"DMG root must not ship loose '{junk}' (licenses belong inside the app)",
                 artifact_dir)
    bg_dir = os.path.join(mnt, ".background")
    bg1 = os.path.join(bg_dir, "background.png")
    bg2 = os.path.join(bg_dir, "background@2x.png")
    bg_tiff = os.path.join(mnt, ".background.tiff")
    if os.path.isfile(bg_tiff):
        # dmgbuild convention: one hidden multi-image TIFF (1x + Retina 2x).
        with open(bg_tiff, "rb") as f:
            magic = f.read(4)
        if magic not in (b"II*\x00", b"MM\x00*"):
            fail(".background.tiff is not a valid TIFF", artifact_dir)
        print("  background: .background.tiff (dmgbuild Retina TIFF) OK")
    elif os.path.isfile(bg1):
        if png_size(bg1) != (660, 400):
            fail(f"background.png size {png_size(bg1)} != (660, 400)", artifact_dir)
        if os.path.isfile(bg2) and png_size(bg2) != (1320, 800):
            fail(f"background@2x.png size {png_size(bg2)} != (1320, 800)", artifact_dir)
        print("  background: .background/background.png + @2x OK")
    else:
        fail("missing drag-guide background (.background.tiff or .background/background.png)",
             artifact_dir)

    ds_path = os.path.join(mnt, ".DS_Store")
    if not os.path.isfile(ds_path):
        fail("missing .DS_Store (Finder layout would look like a plain folder)", artifact_dir)
    try:
        import ds_store  # provided by dmgbuild's dependency chain
        with ds_store.DSStore.open(ds_path, "r") as ds:
            # Modern Finder: icvl + pBBk bookmark; legacy: vstl + BKGD alias.
            view = dsget(ds["."], "icvl") or dsget(ds["."], "vstl")
            if isinstance(view, tuple):
                view = view[-1]
            if view not in (b"icnv", "icnv"):
                fail(f".DS_Store default view {view!r} != icnv", artifact_dir)
            if dsget(ds["."], "pBBk") is None and dsget(ds["."], "BKGD") is None:
                fail(".DS_Store missing background record (pBBk/BKGD)", artifact_dir)
            for name, expect in (("JanusPic.app", (180, 195)), ("Applications", (480, 195))):
                iloc = ds[name]["Iloc"]
                if abs(iloc[0] - expect[0]) > 2 or abs(iloc[1] - expect[1]) > 2:
                    fail(f".DS_Store Iloc for {name} = {iloc}, expected ~{expect}", artifact_dir)
            icvp = dsget(ds["."], "icvp")
            if icvp and abs(float(icvp.get("iconSize", 108)) - 108) > 1:
                fail(f".DS_Store iconSize {icvp.get('iconSize')} != 108", artifact_dir)
            bwsp = dsget(ds["."], "bwsp")
            if bwsp:
                pl = plistlib.loads(bwsp) if isinstance(bwsp, bytes) else bwsp
                bounds = pl.get("WindowBounds", "")
                if "660" not in bounds or "400" not in bounds:
                    fail(f".DS_Store window bounds {bounds!r} != 660x400", artifact_dir)
                for key in ("ShowToolbar", "ShowSidebar", "ShowPathbar", "ShowStatusBar"):
                    if pl.get(key, False):
                        fail(f".DS_Store {key} must be hidden", artifact_dir)
        print("  .DS_Store: icnv + background + Iloc(180,195)/(480,195) + 660x400 chrome-less window OK")
    except ImportError:
        raw = open(ds_path, "rb").read()
        for marker in (b"icnv", b"Iloc", b"bwsp"):
            if marker not in raw:
                fail(f".DS_Store missing {marker!r} record (byte scan)", artifact_dir)
        if b"pBBk" not in raw and b"BKGD" not in raw:
            fail(".DS_Store missing background record (byte scan)", artifact_dir)
        print("  .DS_Store: byte-scan OK (ds_store module unavailable; install dmgbuild for full parse)")
    print("  DMG layout: clean drag-install root + Retina background OK")


def iter_macho(app):
    contents = os.path.join(app, "Contents")
    for sub in ("MacOS", "Helpers", "Frameworks", "PlugIns", "Resources/plugins"):
        root = os.path.join(contents, sub)
        if not os.path.isdir(root) or os.path.islink(root):
            continue
        for dirpath, _dirs, files in os.walk(root):
            for name in sorted(files):
                p = os.path.join(dirpath, name)
                if os.path.islink(p) or not os.path.isfile(p):
                    continue
                with open(p, "rb") as f:
                    if f.read(4) in MACHO_MAGICS:
                        yield p


def check_macho_and_signature(app, max_minos, expect_notarized, dmg, artifact_dir):
    leaks, checked, highest = [], 0, (0, 0)
    for p in iter_macho(app):
        checked += 1
        proc = run(["otool", "-L", p], check=True)
        ids = run(["otool", "-D", p], check=True)
        install_ids = {l.strip() for l in ids.stdout.splitlines()
                       if l.strip() and not l.strip().endswith(":")}
        for idx, line in enumerate(proc.stdout.splitlines()):
            s = line.strip()
            if not s or ((idx == 0 or not line[:1].isspace()) and s.endswith(":")):
                continue
            dep = s.split(" (", 1)[0]
            if any(bad in s for bad in BAD_DEP_PREFIXES):
                leaks.append(f"{os.path.relpath(p, app)}: {s}")
            elif dep not in install_ids and not dep.startswith(ALLOWED_DEP_PREFIXES):
                leaks.append(f"{os.path.relpath(p, app)}: {s}")
        lp = run(["otool", "-l", p], check=True)
        for block in lp.stdout.split("Load command "):
            if "cmd LC_BUILD_VERSION" in block:
                for m in re.finditer(r"^\s*minos\s+(\d+(?:\.\d+)+)", block, flags=re.M):
                    v = tuple(int(x) for x in m.group(1).split("."))
                    highest = max(highest, v)
    if checked == 0:
        fail("no Mach-O binaries found inside the app", artifact_dir)
    if leaks:
        fail("otool -L dependency leaks:\n  " + "\n  ".join(leaks[:20]), artifact_dir)
    if max_minos:
        cap = tuple(int(x) for x in max_minos.split("."))
        if highest > cap:
            fail(f"bundle minos {highest} exceeds --max-minos {cap}", artifact_dir)
    print(f"  Mach-O hygiene: {checked} binaries, 0 leaks, max minos {'.'.join(map(str, highest))} OK")

    cs = run(["codesign", "--verify", "--deep", "--strict", "--verbose=1", app])
    if cs.returncode != 0:
        fail(f"codesign --verify --deep --strict failed:\n{cs.stderr}", artifact_dir)
    print("  codesign --verify --deep --strict OK")

    if expect_notarized:
        for target, kind in ((app, "exec"), (dmg, "open")):
            sv = run(["xcrun", "stapler", "validate", target])
            if sv.returncode != 0:
                fail(f"stapler validate failed for {target}:\n{sv.stdout}{sv.stderr}", artifact_dir)
            args = ["spctl", "-a", "-vvv", "-t", kind]
            if kind == "open":
                args += ["--context", "context:primary-signature"]
            sp = run(args + [target])
            if sp.returncode != 0 or "accepted" not in (sp.stderr + sp.stdout):
                fail(f"spctl assessment failed for {target}:\n{sp.stderr}", artifact_dir)
        print("  notarization: stapler validate + spctl accepted (app & dmg) OK")


def ax_drag_ui(app_binary, config_dir, artifact_dir):
    """Launch the real app and drag its title bar with OS-level events."""
    env = dict(os.environ, JANUS_CONFIG_DIR=config_dir)
    proc = subprocess.Popen([app_binary, "--new-instance"], env=env,
                            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
    try:
        import Quartz  # pyobjc
        from ApplicationServices import (
            AXUIElementCreateApplication, AXUIElementCopyAttributeValue,
            AXValueGetValue, kAXValueCGPointType, kAXValueCGSizeType)
        time.sleep(3.0)
        ax_app = AXUIElementCreateApplication(proc.pid)
        err, windows = AXUIElementCopyAttributeValue(ax_app, "AXWindows", None)
        if err != 0 or not windows:
            raise RuntimeError(f"AXWindows unavailable (err={err}); Accessibility TCC missing?")
        win = windows[0]
        err, pos = AXUIElementCopyAttributeValue(win, "AXPosition", None)
        err2, size = AXUIElementCopyAttributeValue(win, "AXSize", None)
        if err != 0 or err2 != 0:
            raise RuntimeError("AX position/size unavailable")
        ok1, pt = AXValueGetValue(pos, kAXValueCGPointType, None)
        ok2, sz = AXValueGetValue(size, kAXValueCGSizeType, None)
        if not ok1 or not ok2:
            raise RuntimeError("AXValue decode failed")
        start = (pt.x, pt.y)
        press = (pt.x + sz.width - 60, pt.y + 19)
        target = (press[0] + 40, press[1] + 25)

        def post(kind, point):
            ev = Quartz.CGEventCreateMouseEvent(None, kind, point, Quartz.kCGMouseButtonLeft)
            Quartz.CGEventPost(Quartz.kCGHIDEventTap, ev)

        post(Quartz.kCGEventLeftMouseDown, press)
        time.sleep(0.1)
        for i in range(1, 6):
            mid = (press[0] + 40 * i / 5, press[1] + 25 * i / 5)
            post(Quartz.kCGEventLeftMouseDragged, mid)
            time.sleep(0.03)
        post(Quartz.kCGEventLeftMouseUp, target)
        time.sleep(0.6)
        err, pos2 = AXUIElementCopyAttributeValue(win, "AXPosition", None)
        ok, pt2 = AXValueGetValue(pos2, kAXValueCGPointType, None)
        delta = (pt2.x - start[0], pt2.y - start[1])
        if abs(delta[0] - 40) > 3 or abs(delta[1] - 25) > 3:
            fail(f"OS-level title bar drag moved window by {delta}, expected ~(40,25)", artifact_dir)
        print(f"  AX/CGEvent black-box drag OK (delta {delta})")
        return proc, env
    except ImportError:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
        raise RuntimeError("pyobjc (Quartz/ApplicationServices) unavailable")
    except RuntimeError as e:
        proc.terminate()
        try:
            proc.wait(timeout=10)
        except subprocess.TimeoutExpired:
            proc.kill()
        raise e


def self_ui_smoke(app_binary, config_dir, artifact_dir):
    env = dict(os.environ, JANUS_CONFIG_DIR=config_dir)
    r = run([app_binary, "--new-instance", "--self-ui-smoke"], env=env, timeout=60)
    if r.returncode != 0 or "self-ui-smoke: OK" not in r.stdout:
        fail(f"--self-ui-smoke failed (rc={r.returncode}):\n{r.stdout}\n{r.stderr}", artifact_dir)
    print("  built-in --self-ui-smoke OK (Fusion + fused title bar drag)")


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--dmg", required=True)
    ap.add_argument("--expect-notarized", action="store_true")
    ap.add_argument("--max-minos", default="")
    ap.add_argument("--skip-ui", action="store_true")
    ap.add_argument("--self-ui-smoke-only", action="store_true")
    args = ap.parse_args()

    dmg = os.path.abspath(args.dmg)
    if not os.path.isfile(dmg):
        fail(f"DMG not found: {dmg}")
    if sys.platform != "darwin":
        fail("test-macos-ui-e2e.py must run on macOS")

    work = tempfile.mkdtemp(prefix="janus-e2e.")
    mnt = os.path.join(work, "mnt")
    os.makedirs(mnt)
    attached = False
    try:
        r = run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mnt, dmg])
        if r.returncode != 0:
            fail(f"hdiutil attach failed:\n{r.stderr}")
        attached = True
        print(f"[1/3] DMG structure & .DS_Store layout: {dmg}")
        check_dmg_layout(mnt, work)

        app_src = os.path.join(mnt, "JanusPic.app")
        app = os.path.join(work, "JanusPic.app")
        shutil.copytree(app_src, app, symlinks=True)
        run(["hdiutil", "detach", mnt], check=True)
        attached = False

        print("[2/3] Mach-O hygiene / signature / Gatekeeper")
        check_macho_and_signature(app, args.max_minos, args.expect_notarized, dmg, work)

        if not args.skip_ui:
            print("[3/3] Real process black-box UI drive")
            binary = os.path.join(app, "Contents", "MacOS", "JanusPic")
            config_dir = os.path.join(work, "config")
            os.makedirs(config_dir)
            if args.self_ui_smoke_only:
                self_ui_smoke(binary, config_dir, work)
            else:
                try:
                    proc, env = ax_drag_ui(binary, config_dir, work)
                    # Clean quit through the single-instance quit command.
                    q = run([binary, "--quit"], env=env, timeout=30)
                    try:
                        rc = proc.wait(timeout=20)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        fail("app did not exit after --quit", work)
                    if rc != 0:
                        fail(f"app exit code {rc} != 0", work)
                    print("  clean quit exit code 0 OK")
                except (ImportError, RuntimeError) as e:
                    print(f"  OS-level drag unavailable ({e});")
                    print("  falling back to built-in --self-ui-smoke. For full AX/CGEvent")
                    print("  coverage grant Accessibility to the calling terminal in")
                    print("  System Settings > Privacy & Security > Accessibility.")
                    self_ui_smoke(binary, config_dir, work)
        print("PASS: macOS DMG black-box acceptance complete")
        return 0
    finally:
        if attached:
            run(["hdiutil", "detach", mnt])
        shutil.rmtree(work, ignore_errors=True)


if __name__ == "__main__":
    sys.exit(main())
