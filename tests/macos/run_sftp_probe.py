#!/usr/bin/env python3
"""Requires paramiko in a test venv. Uses only ephemeral loopback credentials."""
import argparse
import os
import pathlib
import platform
import plistlib
import re
import secrets
import shlex
import socket
import subprocess
import tempfile
import threading

import paramiko


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--identity", required=True)
    args = parser.parse_args()
    root = pathlib.Path(__file__).resolve().parents[2]
    output = root / "build_sandbox/probes"
    app = output / "sftp.app"
    binary = app / "Contents/MacOS/SFTPProbe"
    binary.parent.mkdir(parents=True, exist_ok=True)
    (app / "Contents/Info.plist").write_bytes(plistlib.dumps({
        "CFBundleIdentifier": "com.oceanterm.app.probe-sftp",
        "CFBundleExecutable": "SFTPProbe", "CFBundlePackageType": "APPL", "CFBundleVersion": "1",
    }))
    prefix = root / "vcpkg_installed" / ("arm64-osx" if platform.machine() == "arm64" else "x64-osx")
    wxconfig = prefix / "tools/wxwidgets/wx-config"
    flags = shlex.split(subprocess.check_output([str(wxconfig), "--cxxflags"], text=True))
    libs = subprocess.check_output([str(wxconfig), "--libs", "core,base,net"], text=True)
    libs = shlex.split(re.sub(r"(/\S*)/([^/\s]+)\.framework", r"-framework \2", libs))
    subprocess.run([
        "xcrun", "clang++", "-std=c++20", "-mmacosx-version-min=11.0", *flags,
        "-I" + str(root / "src"), "-I" + str(prefix / "include"),
        str(root / "tests/macos/SFTPProbe.cpp"),
        *[str(root / "src" / name) for name in
          ("AsynchronousSFTPTask.cpp", "DeviceConfig.cpp", "GlobalConfig.cpp", "TerminalTheme.cpp")],
        str(prefix / "lib/libssh2.a"), str(prefix / "lib/libcrypto.a"),
        *libs, "-framework", "Security", "-o", str(binary),
    ], check=True)
    subprocess.run(["codesign", "--force", "--sign", args.identity, "--options", "runtime", "--timestamp",
                    "--entitlements", str(root / "cmake/OceanTerm.entitlements"), str(app)], check=True)
    subprocess.run(["codesign", "--verify", "--deep", "--strict", str(app)], check=True)

    password = secrets.token_urlsafe(24)
    key = paramiko.RSAKey.generate(2048)
    transports = []
    with tempfile.TemporaryDirectory(prefix="oterm-sftp-") as remote, socket.socket() as listener:
        class Authentication(paramiko.ServerInterface):
            def check_auth_password(self, username, supplied):
                return paramiko.AUTH_SUCCESSFUL if username == "test" and supplied == password else paramiko.AUTH_FAILED

            def get_allowed_auths(self, username):
                return "password"

            def check_channel_request(self, kind, channel_id):
                return paramiko.OPEN_SUCCEEDED if kind == "session" else paramiko.OPEN_FAILED_ADMINISTRATIVELY_PROHIBITED

        class Files(paramiko.SFTPServerInterface):
            def path(self, path):
                resolved = (pathlib.Path(remote) / path.lstrip("/")).resolve()
                if not resolved.is_relative_to(pathlib.Path(remote).resolve()):
                    raise PermissionError(13, "Outside test root")
                return resolved

            def open(self, path, flags, attr):
                try:
                    fd = os.open(self.path(path), flags, 0o600)
                    file = os.fdopen(fd, "r+b" if flags & os.O_RDWR else "wb" if flags & os.O_WRONLY else "rb")
                    handle = paramiko.SFTPHandle(flags)
                    if flags & (os.O_WRONLY | os.O_RDWR):
                        handle.writefile = file
                    if not flags & os.O_WRONLY:
                        handle.readfile = file
                    return handle
                except OSError as error:
                    return paramiko.SFTPServer.convert_errno(error.errno)

            def stat(self, path):
                try:
                    return paramiko.SFTPAttributes.from_stat(os.stat(self.path(path)))
                except OSError as error:
                    return paramiko.SFTPServer.convert_errno(error.errno)

        listener.bind(("127.0.0.1", 0))
        listener.listen()
        listener.settimeout(1)
        stop = threading.Event()

        def serve():
            while not stop.is_set():
                try:
                    connection, _ = listener.accept()
                except socket.timeout:
                    continue
                transport = paramiko.Transport(connection)
                transports.append(transport)
                transport.add_server_key(key)
                transport.set_subsystem_handler("sftp", paramiko.SFTPServer, Files)
                transport.start_server(server=Authentication())

        thread = threading.Thread(target=serve)
        thread.start()
        try:
            env = dict(os.environ, OTERM_TEST_PORT=str(listener.getsockname()[1]), OTERM_TEST_PASSWORD=password)
            result = subprocess.run([str(binary)], env=env, text=True, capture_output=True, timeout=60)
            (output / "sftp-result.log").write_text(result.stdout + result.stderr)
            print(result.stdout + result.stderr)
            if result.returncode:
                raise SystemExit(f"SFTP probe exited {result.returncode}")
        finally:
            stop.set()
            thread.join(timeout=5)
            for transport in transports:
                transport.close()


if __name__ == "__main__":
    main()
