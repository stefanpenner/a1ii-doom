#!/usr/bin/env python3
"""USB service-mode runner for the strictly READ-ONLY Sony A1 II 4.00 DOOM Recon Probe.

Integrates with the repository's existing CT6 USB transport (`a1m2_run.py`, `ct6_level1_run.py`,
`ct1_common.py`) including DeviceInfo.xml known-answer verification, SHA-256 pinning, strict
packet guard, immediate deletion of `/tmp/jiritsu/libJit.so`, and Unicorn-backed `--selftest`.

Usage:
  python doom_recon_run.py --selftest
  python doom_recon_run.py --dry-run
  python doom_recon_run.py --go --firmware-shown 4.00
"""

import argparse
import hashlib
import sys
from pathlib import Path

DOOM_ROOT = Path(__file__).resolve().parents[1]
REPO_ROOT = DOOM_ROOT.parent
CT6_DIR = REPO_ROOT / "windows" / "tools" / "camera_tests" / "CT6_memory_read_check"

sys.path.insert(0, str(CT6_DIR.parent / "CT1_usb_first_contact"))
sys.path.insert(0, str(CT6_DIR))
sys.path.insert(0, str(CT6_DIR / "helper"))
sys.path.insert(0, str(CT6_DIR / "helper_a1m2"))
sys.path.insert(0, str(DOOM_ROOT / "tests"))

import ct1_common as c  # noqa: E402
import ct6_level1_run as R  # noqa: E402
import a1m2_run as A1  # noqa: E402

RECON_SO = DOOM_ROOT / "build" / "libJit_a1m2_doom_recon.so"


def parse_recon_result(data: bytes) -> dict:
    text = data.decode("utf8", "replace")
    lines = text.splitlines()
    verdict = next((ln for ln in lines if ln.startswith("VERDICT ")), "NO VERDICT")
    osd = next((ln.strip() for ln in lines if "OSD_INFO " in ln), None)
    wads = [ln.strip() for ln in lines if "WAD_FOUND " in ln]
    problems = [ln for ln in lines if ln.startswith("!!")]
    euid_ln = next((ln for ln in lines if ln.startswith("euid ")), "euid ?")
    sections = [ln for ln in lines if ln.startswith("== ")]
    return {
        "bytes": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "header_ok": bool(lines and lines[0].startswith("doom_recon v1 ILCE-1M2 4.00")),
        "euid": euid_ln.split(" ", 1)[1] if " " in euid_ln else "?",
        "sections": sections,
        "complete": "== done" in lines[-3:],
        "verdict": verdict,
        "ready": verdict == "VERDICT DOOM_RECON_READY",
        "osd_info": osd,
        "wads_found": wads,
        "problems": len(problems),
        "problem_lines": problems,
    }


def run_helper_emu(data: bytes):
    import test_emu_recon
    emu, text = test_emu_recon.run_once(bytes(data))
    if emu.bad:
        raise AssertionError(f"emulated doom_recon stopped: {emu.bad}")
    return emu.writes.get(test_emu_recon.RESULT_PATH, b""), "emulated"


def configure_runner():
    if not RECON_SO.is_file():
        raise SystemExit(f"Missing {RECON_SO}; run doom_a1ii/probe/build_recon.sh first.")
    lib = RECON_SO.read_bytes()
    sha = hashlib.sha256(lib).hexdigest()
    R.LEVEL = 199
    R.DESIGN = "doom_recon_a1m2_v1"
    R.LIB = RECON_SO
    R.LIB_SHA256 = sha
    R.check_result = parse_recon_result
    R.known_answer = A1.known_answer
    R.run_helper = run_helper_emu
    R.make_sim = A1.make_sim
    c.EXPECTED_FIRMWARE = "4.00"
    return lib, sha


def run_selftest(lib: bytes):
    W, D = "SET_FILE2", "FILE_DELETE2"
    checks = []

    def chk(cond, msg):
        if not cond:
            raise AssertionError("selftest failed: " + msg)
        checks.append(msg)

    s, sim, stopped = R.simulate(lib, R.body_run)
    r = s.results.get("ct6", {}).get("result", {})
    chk(not stopped and not sim.unexpected, "normal recon session completes cleanly")
    chk(R.sent(s).count(W) == 1 and R.sent(s).count(D) == 1, "one SET_FILE2 upload, one FILE_DELETE2 cleanup")
    chk(R.LIB_PATH.decode() not in sim.fs and sim.loads == 1, "libJit.so loaded once and deleted immediately")
    chk(r.get("header_ok") and r.get("complete") and r.get("ready"), "emulated recon reports VERDICT DOOM_RECON_READY")
    chk(r.get("osd_info") and "640" in r["osd_info"], "emulated recon captured live OSD 640x480 info")
    chk("WAD_FOUND A:/DOOM/FREEDOOM1.WAD" in r.get("wads_found", []), "emulated recon found read-only WAD")

    # Safety refusal tests
    s2, _, st2 = R.simulate(lib, R.body_run, files={"/tmp_wbshd/readcheck_result.txt": b"old"})
    chk(bool(st2) and W not in R.sent(s2), "stops without writing if previous result exists")
    s3, _, st3 = R.simulate(lib, R.body_run, files={"/usr/share/pmbp/DeviceInfo.xml": b"<other/>"})
    chk(bool(st3) and len(R.sent(s3)) == 2, "stops after known-answer DeviceInfo.xml mismatch")
    chk(len(R.refusals(lib)) == 15, "CT6 packet guard refuses all 15 disallowed packet classes")
    return checks


def main():
    ap = argparse.ArgumentParser(description="Sony A1 II 4.00 read-only DOOM recon USB runner")
    ap.add_argument("--selftest", action="store_true", help="Run full simulated USB + Unicorn self-test")
    ap.add_argument("--dry-run", action="store_true", help="Verify library hash and print USB session plan")
    ap.add_argument("--go", action="store_true", help="Connect to physical A1 II over USB service mode (read-only)")
    ap.add_argument("--firmware-shown", default="", help="Confirm camera menu shows firmware 4.00")
    args = ap.parse_args()

    lib, sha = configure_runner()
    print(f"DOOM recon helper: {RECON_SO.name} ({len(lib)} bytes, sha256 {sha})")

    if args.selftest:
        passed = run_selftest(lib)
        for p in passed:
            print("  PASS ", p)
        print(f"All {len(passed)} USB + Unicorn recon self-tests passed.")
        return 0

    if args.dry_run or not args.go:
        print("DRY-RUN (no USB traffic sent):")
        print("  1. Verify DeviceInfo.xml matches ILCE-1M2 4.00 known-answer.")
        print("  2. Upload strictly read-only libJit_a1m2_doom_recon.so -> /tmp/jiritsu/libJit.so (single packet).")
        print("  3. Immediately delete /tmp/jiritsu/libJit.so via FILE_DELETE2.")
        print("  4. Read /tmp_wbshd/readcheck_result.txt and report live OSD format, /tmp_wbshd space, and SD WADs.")
        print("To run on a physical A1 II 4.00: pass --go --firmware-shown 4.00")
        return 0

    if args.firmware_shown != "4.00":
        raise SystemExit("Refusing --go without --firmware-shown 4.00.")

    # Always pass offline selftest before touching a real camera
    run_selftest(lib)

    import ct1_stage2_service as service  # noqa: E402
    with c.Session("doom_a1m2_recon", test="CT6") as session:
        inner = service.connect(session)
        R.service_session(session, inner, lambda cam: R.body_run(session, cam, lib), lib)
        res = session.results.get("ct6", {}).get("result", {})
        print("\n=== DOOM RECON SUMMARY ===")
        for k in ("verdict", "osd_info", "wads_found", "problems"):
            print(f"  {k}: {res.get(k)}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
