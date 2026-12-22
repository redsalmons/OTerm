"""Reject macOS App Store error 91109 before handing a build to Transporter."""

from pathlib import Path
import subprocess
import sys
import tempfile


ATTRIBUTE = "com.apple.quarantine"


def check_tree(path):
    attrs = subprocess.check_output(["/usr/bin/xattr", "-rs", path], text=True)
    for line in attrs.splitlines():
        if line.rsplit(": ", 1)[-1] == ATTRIBUTE:
            raise SystemExit(f"ERROR 91109: {path}: {line}")


def check_package(package, work):
    expanded = work / "expanded"
    subprocess.run(["/usr/sbin/pkgutil", "--expand", package, expanded], check=True)
    payloads = list(expanded.rglob("Payload"))
    if not payloads:
        raise SystemExit(f"ERROR: No Payload found in {package}")
    for index, payload in enumerate(payloads):
        # Extract only AppleDouble files so tar can't merge them into their owners.
        names = subprocess.check_output(["/usr/bin/tar", "-tf", payload], text=True)
        if not any(Path(name).name.startswith("._") for name in names.splitlines()):
            continue
        dest = work / str(index)
        dest.mkdir()
        subprocess.run(["/usr/bin/tar", "--no-mac-metadata", "-xf", payload,
                        "-C", dest, "*/._*"], check=True)
        for sidecar in dest.rglob("._*"):
            if sidecar.is_file() and ATTRIBUTE.encode() + b"\0" in sidecar.read_bytes():
                target = sidecar.with_name(sidecar.name[2:]).relative_to(dest)
                raise SystemExit(f"ERROR 91109: {payload.relative_to(expanded)}/{target}: {ATTRIBUTE}")
    unpacked = work / "unpacked"
    subprocess.run(["/usr/sbin/pkgutil", "--expand-full", package, unpacked], check=True)
    check_tree(unpacked)


if __name__ == "__main__":
    artifact = Path(sys.argv[1]).resolve(strict=True)
    check_tree(artifact)
    if artifact.suffix == ".pkg":
        with tempfile.TemporaryDirectory() as tmp:
            check_package(artifact, Path(tmp))
    print(f"Quarantine check passed: {artifact.name}")
