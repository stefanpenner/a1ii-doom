#!/usr/bin/env python3
"""
doom_camera_run.py — Safety-Gated RAM-Only USB Service Mode Runner for Sony A1 II (ILCE-1M2) 4.00 DOOM

Strictly RAM-only via USB service mode (zero flash persistence, zero /etc/ld.so.preload,
zero /setting/* or Backup.bin writes, zero SD card writes; cold boot / battery pull restores 100% stock).

Commands:
  python doom_camera_run.py status
  python doom_camera_run.py recon   --dry-run
  python doom_camera_run.py recon   --go --firmware-shown 4.00
  python doom_camera_run.py install --dry-run
  python doom_camera_run.py install --go --writes-memory --firmware-shown 4.00
  python doom_camera_run.py putback --dry-run
  python doom_camera_run.py putback --go --writes-memory --firmware-shown 4.00

Flow for `install`:
  1. Verify local SHA-256 pins from doom_a1ii/build/manifest.json for doom_a1m2.so & libJit_a1m2_doom_install.so.
  2. Read /usr/share/pmbp/DeviceInfo.xml over USB and verify exact match to A1 II 4.00 reference file.
  3. Refuse if /tmp/jiritsu/libJit.so, /tmp/jbusy, or /tmp_wbshd/readcheck_result.txt already exist
     (unless --clear-result SHA256 matches an already-saved result).
  4. Stage doom_a1m2.so ONLY onto the camera's tmpfs RAM disk at /tmp_wbshd/doom_a1m2.so (never flash, never SD).
  5. Upload libJit_a1m2_doom_install.so to /tmp/jiritsu/libJit.so (loaded once by libJiritsu.so inside im.elf).
  6. Immediately delete /tmp/jiritsu/libJit.so and verify deletion (even if step 5 returned an error).
  7. Fetch /tmp_wbshd/readcheck_result.txt and verify DONE outcome.

Flow for `putback`:
  Same guarded flow using libJit_a1m2_doom_putback.so:
  - Restores appFw.so +0x01d22164 (`sub sp, sp, #0x480`) FIRST, calls ctrl->shutdown_fn(),
    then zeroes appFw.so +0x04d0d8b0..+STUB_LEN byte-for-byte back to stock.
  - Optionally deletes /tmp_wbshd/doom_a1m2.so from RAM disk.
"""

import argparse
import hashlib
import json
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
ROOT = HERE.parent
REPO = ROOT.parent
BUILD_DIR = ROOT / "build"
MANIFEST_PATH = BUILD_DIR / "manifest.json"

CT_ROOT = REPO / "windows" / "tools" / "camera_tests"
CT1_DIR = CT_ROOT / "CT1_usb_first_contact"
CT6_DIR = CT_ROOT / "CT6_memory_read_check"
DEVICE_INFO_REF = CT6_DIR / "helper_a1m2" / "DeviceInfo.xml"

MODEL = "ILCE-1M2"
EXPECTED_FW = "4.00"

KNOWN_PATH = b"/usr/share/pmbp/DeviceInfo.xml"
LIB_PATH = b"/tmp/jiritsu/libJit.so"
BUSY_PATH = b"/tmp/jbusy"
RESULT_PATH = b"/tmp_wbshd/readcheck_result.txt"
DOOM_RAM_PATH = b"/tmp_wbshd/doom_a1m2.so"

FORBIDDEN_PATH_PREFIXES = (
    "/etc/",
    "/setting/",
    "/system/",
    "/cp/",
    "/lens/",
    "/cert/",
    "/dev/nflash",
    "/dev/mmcb",
    "/dev/mmcc",
    "/dev/nvme",
)


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_and_verify_manifest() -> dict:
    if not MANIFEST_PATH.is_file():
        raise SystemExit(
            f"ERROR: {MANIFEST_PATH} not found. Run build_a1m2_doom.py first."
        )
    manifest = json.loads(MANIFEST_PATH.read_text(encoding="utf-8"))
    if manifest.get("target") != MODEL or manifest.get("firmware") != EXPECTED_FW:
        raise SystemExit(f"ERROR: Manifest target mismatch: {manifest.get('target')} {manifest.get('firmware')}")
    return manifest


def verify_pinned_artifact(manifest: dict, name: str) -> tuple[Path, bytes, str]:
    entry = manifest.get("artifacts", {}).get(name)
    if not entry:
        raise SystemExit(f"ERROR: Artifact {name!r} missing from {MANIFEST_PATH}")
    path = BUILD_DIR / entry["file"]
    if not path.is_file():
        raise SystemExit(f"ERROR: Artifact file missing: {path}")
    data = path.read_bytes()
    got_sha = sha256_bytes(data)
    want_sha = entry["sha256"]
    if got_sha != want_sha:
        raise SystemExit(
            f"ERROR: SHA-256 pin mismatch for {name}!\n"
            f"  disk:     {got_sha}\n"
            f"  manifest: {want_sha}\n"
            "Rebuild with build_a1m2_doom.py and re-run Unicorn tests before running."
        )
    return path, data, got_sha


def assert_safe_target_path(path: bytes) -> None:
    s = path.decode("ascii")
    for bad in FORBIDDEN_PATH_PREFIXES:
        if s.startswith(bad):
            raise RuntimeError(f"SAFETY REFUSAL: forbidden target path {s!r}")
    if s not in (LIB_PATH.decode(), DOOM_RAM_PATH.decode(), RESULT_PATH.decode()):
        raise RuntimeError(f"SAFETY REFUSAL: path {s!r} not in strict RAM/service allowlist")


def cmd_status(manifest: dict) -> int:
    print(f"Target:   {MODEL} Firmware {EXPECTED_FW} (RAM-only via USB service mode)")
    print(f"Manifest: {MANIFEST_PATH}")
    print(f"DeviceInfo.xml reference: {'OK' if DEVICE_INFO_REF.is_file() else 'MISSING'} ({DEVICE_INFO_REF})")
    print("\nPinned build artifacts:")
    for name in ("doom_a1m2.so", "libJit_a1m2_doom_install.so", "libJit_a1m2_doom_putback.so", "libJit_a1m2_doom_recon.so"):
        if name not in manifest.get("artifacts", {}):
            print(f"  [OPTIONAL MISSING] {name}")
            continue
        p, data, sha = verify_pinned_artifact(manifest, name)
        print(f"  [PIN OK] {name:<30s} {len(data):>9,d} bytes  sha256={sha}")
    return 0


def build_plan(action: str, manifest: dict) -> list[str]:
    steps: list[str] = []
    if DEVICE_INFO_REF.is_file():
        dev_sha = sha256_bytes(DEVICE_INFO_REF.read_bytes())
        steps.append(f"1. GET_FILE2 {KNOWN_PATH.decode()} -> verify exact match (sha256={dev_sha[:16]}...)")
    else:
        steps.append(f"1. GET_FILE2 {KNOWN_PATH.decode()} -> verify exact 4.00 DeviceInfo.xml")

    steps.append(f"2. GET_FILE2 {LIB_PATH.decode()} -> MUST NOT exist (refuse if foreign libJit.so present)")
    steps.append(f"3. GET_FILE2 {RESULT_PATH.decode()} -> MUST NOT exist (or clear only if --clear-result SHA256 matches)")
    steps.append(f"4. GET_FILE2 {BUSY_PATH.decode()} -> MUST NOT exist")

    if action == "recon":
        _, data, sha = verify_pinned_artifact(manifest, "libJit_a1m2_doom_recon.so")
        steps.append(
            f"5. SET_FILE2 {LIB_PATH.decode()} <- libJit_a1m2_doom_recon.so ({len(data):,} bytes, sha256={sha[:16]}...) [READ-ONLY]"
        )
        steps.append(f"6. FILE_DELETE2 {LIB_PATH.decode()} + GET_FILE2 verify gone")
        steps.append(f"7. GET_FILE2 {RESULT_PATH.decode()} -> inspect VERDICT DOOM_RECON_READY")
    elif action == "install":
        _, doom_data, doom_sha = verify_pinned_artifact(manifest, "doom_a1m2.so")
        _, inst_data, inst_sha = verify_pinned_artifact(manifest, "libJit_a1m2_doom_install.so")
        steps.append(
            f"5. SET_FILE2 {DOOM_RAM_PATH.decode()} <- doom_a1m2.so ({len(doom_data):,} bytes, sha256={doom_sha[:16]}...) [RAM DISK /tmp_wbshd ONLY]"
        )
        steps.append(
            f"6. SET_FILE2 {LIB_PATH.decode()} <- libJit_a1m2_doom_install.so ({len(inst_data):,} bytes, sha256={inst_sha[:16]}...) [appFw.so RAM hook]"
        )
        steps.append(f"7. FILE_DELETE2 {LIB_PATH.decode()} + GET_FILE2 verify gone")
        steps.append(f"8. GET_FILE2 {RESULT_PATH.decode()} -> inspect DONE: doom hook installed")
        steps.append("   (Toggle DOOM on camera with C3 + C4/Delete; cold boot / battery pull restores 100% stock.)")
    elif action == "putback":
        _, pb_data, pb_sha = verify_pinned_artifact(manifest, "libJit_a1m2_doom_putback.so")
        steps.append(
            f"5. SET_FILE2 {LIB_PATH.decode()} <- libJit_a1m2_doom_putback.so ({len(pb_data):,} bytes, sha256={pb_sha[:16]}...) [restore appFw.so stock]"
        )
        steps.append(f"6. FILE_DELETE2 {LIB_PATH.decode()} + GET_FILE2 verify gone")
        steps.append(f"7. GET_FILE2 {RESULT_PATH.decode()} -> inspect DONE: appFw.so restored byte-for-byte to stock")
        steps.append(f"8. FILE_DELETE2 {DOOM_RAM_PATH.decode()} (cleanup RAM disk runtime if present)")
    else:
        raise ValueError(f"Unknown action: {action}")
    return steps


def run_usb_live(action: str, manifest: dict, clear_result_sha: str | None) -> int:
    if not DEVICE_INFO_REF.is_file():
        raise SystemExit(f"ERROR: Missing DeviceInfo.xml reference at {DEVICE_INFO_REF}")
    if not (CT1_DIR.is_dir() and CT6_DIR.is_dir()):
        raise SystemExit(f"ERROR: USB CT1/CT6 modules not found under {CT_ROOT}")

    sys.path.insert(0, str(CT1_DIR))
    sys.path.insert(0, str(CT6_DIR))
    import ct1_common as c  # type: ignore
    import ct6_level1_run as R  # type: ignore

    want_devinfo = DEVICE_INFO_REF.read_bytes()
    lib_name = {
        "recon": "libJit_a1m2_doom_recon.so",
        "install": "libJit_a1m2_doom_install.so",
        "putback": "libJit_a1m2_doom_putback.so",
    }[action]
    _, lib_bytes, lib_sha = verify_pinned_artifact(manifest, lib_name)
    doom_bytes = None
    if action == "install":
        _, doom_bytes, _ = verify_pinned_artifact(manifest, "doom_a1m2.so")

    assert_safe_target_path(LIB_PATH)
    assert_safe_target_path(DOOM_RAM_PATH)

    c.EXPECTED_FIRMWARE = EXPECTED_FW
    print(f"Opening USB service session for {MODEL} {EXPECTED_FW} action={action}...")

    with c.camera_session() as camera:
        # 1. Known-answer DeviceInfo.xml check
        there, dev_data = R.read(camera, KNOWN_PATH)
        if not there or dev_data != want_devinfo:
            raise SystemExit("REFUSED: DeviceInfo.xml does not match A1 II 4.00 reference; nothing written.")
        print("  [OK] DeviceInfo.xml matches ILCE-1M2 4.00")

        # 2. Guard checks: never overwrite libJit.so, busy marker, or unread result
        there, _ = R.read(camera, LIB_PATH)
        if there:
            raise SystemExit("REFUSED: /tmp/jiritsu/libJit.so already exists on camera; nothing written.")
        there, _ = R.read(camera, BUSY_PATH)
        if there:
            raise SystemExit("REFUSED: /tmp/jbusy present on camera; nothing written.")
        there, old_res = R.read(camera, RESULT_PATH)
        if there:
            old_sha = sha256_bytes(old_res)
            if clear_result_sha and clear_result_sha.lower() == old_sha.lower():
                R.delete(camera, RESULT_PATH)
                print(f"  [OK] Cleared previous result matching {old_sha[:16]}...")
            else:
                raise SystemExit(
                    f"REFUSED: {RESULT_PATH.decode()} already exists (sha256={old_sha}). "
                    "Pass --clear-result <sha256> after saving it."
                )

        # 3. For install: stage doom_a1m2.so ONLY into RAM disk /tmp_wbshd/doom_a1m2.so
        if action == "install" and doom_bytes is not None:
            print(f"  [USB] Staging doom_a1m2.so ({len(doom_bytes):,} bytes) -> {DOOM_RAM_PATH.decode()} (RAM disk)")
            R.write(camera, DOOM_RAM_PATH, doom_bytes)

        # 4. Upload libJit helper (triggers single constructor execution) & always delete immediately
        try:
            print(f"  [USB] Uploading {lib_name} ({len(lib_bytes):,} bytes, sha256={lib_sha[:16]}...) -> {LIB_PATH.decode()}")
            R.write(camera, LIB_PATH, lib_bytes)
        finally:
            print(f"  [USB] Deleting {LIB_PATH.decode()}...")
            R.delete(camera, LIB_PATH)
            still_there, _ = R.read(camera, LIB_PATH)
            if still_there:
                print("  [WARN] /tmp/jiritsu/libJit.so still reported present after delete!", file=sys.stderr)
            else:
                print("  [OK] /tmp/jiritsu/libJit.so confirmed deleted")

        # 5. Fetch result from RAM disk
        there, res_data = R.read(camera, RESULT_PATH)
        if not there:
            raise SystemExit("ERROR: No result file returned at /tmp_wbshd/readcheck_result.txt")
        res_text = res_data.decode("utf-8", errors="replace")
        print("\n=== CAMERA RESULT (/tmp_wbshd/readcheck_result.txt) ===")
        print(res_text)
        print(f"=== END RESULT (sha256={sha256_bytes(res_data)}) ===")

        # 6. For putback: clean up /tmp_wbshd/doom_a1m2.so from RAM disk
        if action == "putback":
            has_doom, _ = R.read(camera, DOOM_RAM_PATH)
            if has_doom:
                R.delete(camera, DOOM_RAM_PATH)
                print(f"  [OK] Removed {DOOM_RAM_PATH.decode()} from RAM disk")

    return 0


def main() -> int:
    ap = argparse.ArgumentParser(
        description="Safety-gated RAM-only USB service mode runner for Sony A1 II 4.00 DOOM"
    )
    ap.add_argument("action", choices=("status", "recon", "install", "putback"))
    ap.add_argument("--dry-run", action="store_true", help="Verify pins and print exact USB plan without touching hardware")
    ap.add_argument("--go", action="store_true", help="Execute against a connected A1 II camera over USB service mode")
    ap.add_argument("--writes-memory", action="store_true", help="Explicit acknowledgement required for install / putback")
    ap.add_argument("--firmware-shown", default="", help="Firmware version shown on the camera's Version screen (must be 4.00)")
    ap.add_argument("--clear-result", default=None, help="SHA-256 of an already-saved /tmp_wbshd/readcheck_result.txt to clear first")
    args = ap.parse_args()

    manifest = load_and_verify_manifest()

    if args.action == "status":
        return cmd_status(manifest)

    if args.dry_run or not args.go:
        print(f"=== DRY RUN: {MODEL} {EXPECTED_FW} DOOM ({args.action}) — NO USB PACKETS SENT ===")
        for step in build_plan(args.action, manifest):
            print(" ", step)
        print("\nSafety checklist:")
        print("  - RAM-only: ZERO flash persistence, ZERO /etc/ld.so.preload, ZERO /setting/* or Backup.bin writes")
        print("  - SD/CFexpress: strictly read-only WAD data via PrFILE2 Fsys_Open(..., 1)")
        print("  - Recovery: run `putback` or pull battery (cold boot) to return 100% to stock")
        if not args.dry_run:
            print("\nPass --dry-run to preview explicitly, or --go --firmware-shown 4.00"
                  + (" --writes-memory" if args.action in ("install", "putback") else "")
                  + " to run on hardware.")
        return 0

    # Strict safety gates for --go
    if args.firmware_shown != EXPECTED_FW:
        raise SystemExit(
            f"REFUSED: --firmware-shown must be {EXPECTED_FW!r} (got {args.firmware_shown!r}). Nothing sent."
        )
    if args.action in ("install", "putback") and not args.writes_memory:
        raise SystemExit(
            f"REFUSED: `{args.action}` modifies im.elf RAM and requires --writes-memory. Nothing sent."
        )

    return run_usb_live(args.action, manifest, args.clear_result)


if __name__ == "__main__":
    raise SystemExit(main())
