#!/usr/bin/env python3
"""Start the signed app from the actual release DMG with isolated settings."""

from pathlib import Path
import re
import subprocess
import sys
import tempfile


def check_app(app, version, arch, home):
    executable = app / "Contents/MacOS/Decodium4"
    subprocess.run(["lipo", executable, "-verify_arch", arch], check=True)
    subprocess.run(["codesign", "--verify", "--strict", app], check=True)

    settings = home / "settings"
    (settings / "Decodium").mkdir(parents=True)
    (settings / "Decodium/Decodium3.ini").write_text(
        "[Update]\nCheckOnStartup=false\n[LiveMapLayers]\nOffline=true\n"
    )
    # Keep developer Qt paths, Homebrew libraries and rig settings out of the test.
    env = {
        "PATH": "/usr/bin:/bin:/usr/sbin:/sbin",
        "HOME": str(home), "CFFIXED_USER_HOME": str(home), "TMPDIR": str(home) + "/",
        "DECODIUM_LAB_SETTINGS_DIR": str(settings),
        "DECODIUM_TEST_NO_INSTANCE_LOCK": "1",
    }
    command = [
        "/usr/bin/arch", "-" + arch, executable, "--test-mode",
        "--rig-name", "DmgSmoke", "--lab-no-cat", "--lab-no-monitor",
        "--lab-callsign", "N0CALL", "--lab-grid", "AA00", "--lab-quit-ms", "30000",
    ]
    result = subprocess.run(command, cwd=home, env=env, timeout=120, text=True,
                            errors="replace", stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if (result.returncode or f"Decodium version: {version}" not in result.stdout.splitlines()
            or "bridge notified ready" not in result.stdout or "[LAB] quit requested" not in result.stdout):
        print(result.stdout[-8000:], file=sys.stderr)
        raise SystemExit(f"Decodium {version} {arch} failed the DMG launch check")
    print(f"Decodium {version} {arch} started from the mounted DMG and exited cleanly")


def main(dmg):
    match = re.fullmatch(r"decodium4-ft2-(\d+\.\d+\.\d+)-macos-(arm64|x86_64)\.dmg", dmg.name)
    if not match:
        raise SystemExit(f"Unexpected macOS release filename: {dmg.name}")
    version, arch = match.groups()
    with tempfile.TemporaryDirectory(prefix="decodium-dmg-") as directory:
        home = Path(directory)
        mount = home / "volume"
        mount.mkdir()
        subprocess.run(["hdiutil", "attach", "-readonly", "-nobrowse", "-mountpoint", mount, dmg],
                       check=True)
        try:
            check_app(mount / "Decodium4.app", version, arch, home)
        finally:
            subprocess.run(["hdiutil", "detach", mount], check=True)


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve())
