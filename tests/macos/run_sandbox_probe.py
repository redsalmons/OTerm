#!/usr/bin/env python3
"""Compare the actual PTY implementation with/without App Sandbox on this Mac."""
import argparse
import json
import pathlib
import platform
import plistlib
import socket
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--identity", required=True, help="Local code-signing identity")
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    output = root / "build_sandbox/probes"
    output.mkdir(parents=True, exist_ok=True)
    results = {}
    # A known file outside the sandbox, not private user data. No open-panel grant.
    with tempfile.TemporaryDirectory(prefix=".oceanterm-sandbox-probe-", dir=pathlib.Path.home()) as fixture_dir:
        fixture = pathlib.Path(fixture_dir) / "fixture.txt"
        fixture.write_text("OceanTerm sandbox access probe\n")
        with socket.socket() as server:
            server.bind(("127.0.0.1", 0))
            server.listen()
            for mode in ("control", "sandbox"):
                app = output / f"{mode}.app"
                binary = app / "Contents/MacOS/SandboxProbe"
                binary.parent.mkdir(parents=True, exist_ok=True)
                bundle_id = f"com.oceanterm.app.probe-{mode}"
                (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
                    "CFBundleIdentifier": bundle_id,
                    "CFBundleExecutable": "SandboxProbe",
                    "CFBundlePackageType": "APPL",
                    "CFBundleVersion": "1",
                    "LSMinimumSystemVersion": "11.0",
                }))
                subprocess.run([
                    "xcrun", "clang++", "-std=c++20", "-fobjc-arc", "-mmacosx-version-min=11.0",
                    "-I" + str(root / "src"),
                    "-I" + str(root / "vcpkg_installed" /
                               ("arm64-osx" if platform.machine() == "arm64" else "x64-osx") / "include"),
                    str(root / "tests/macos/SandboxProbe.mm"),
                    str(root / "src/LocalTerminalManager.cpp"),
                    str(root / "src/MacFolderAccess.mm"),
                    "-framework", "Cocoa", "-framework", "Security", "-lutil", "-o", str(binary),
                ], check=True)
                sign = ["codesign", "--force", "--sign", args.identity, "--options", "runtime", "--timestamp"]
                if mode == "sandbox":
                    sign += ["--entitlements", str(root / "cmake/OceanTerm.entitlements")]
                subprocess.run(sign + [str(app)], check=True)
                subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)], check=True)
                run = subprocess.run([str(binary), str(fixture), str(server.getsockname()[1])],
                                     capture_output=True, text=True, timeout=30)
                results[mode] = {"returncode": run.returncode, "stdout": run.stdout, "stderr": run.stderr}
                print(f"{mode} (exit {run.returncode}):\n{run.stdout}{run.stderr}", flush=True)
                if mode == "sandbox":
                    # Separate launches exercise persistent bookmark restoration.
                    # These use only container-owned fixtures; the actual external
                    # folder grant still requires an Open Panel selection.
                    for stage in ("seed", "restore"):
                        check = subprocess.run([str(binary), f"--bookmark-{stage}"],
                                               capture_output=True, text=True, timeout=30)
                        results[f"bookmarks_{stage}"] = {
                            "returncode": check.returncode, "stdout": check.stdout, "stderr": check.stderr}
                        print(f"bookmarks_{stage}:\n{check.stdout}{check.stderr}", flush=True)
    (output / "results.json").write_text(json.dumps(results, indent=2))
    if any(result["returncode"] for result in results.values()):
        raise SystemExit("Probe failed; inspect build_sandbox/probes/results.json")


if __name__ == "__main__":
    main()
