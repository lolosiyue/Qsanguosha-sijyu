#!/usr/bin/env python3

"""Verify authenticated health and status routes on an isolated dedicated server."""

import argparse
import base64
import http.client
import json
import os
from pathlib import Path
import secrets
import shutil
import socket
import subprocess
import sys
import tempfile
import time

HOST = "127.0.0.1"
REPOSITORY_ROOT = Path(__file__).resolve().parents[2]
UI_FILE = Path("src/server/health-ui/index.html")


def request(port, path, method="GET", headers=None):
    connection = http.client.HTTPConnection(HOST, port, timeout=1)
    try:
        connection.request(method, path, headers=headers or {})
        response = connection.getresponse()
        return response.status, response.read(), response.headers
    finally:
        connection.close()


def expect(port, path, expected, **options):
    actual = request(port, path, **options)[:2]
    if actual != expected:
        raise RuntimeError(f"{path}: expected {expected!r}, received {actual!r}")


def expect_health(port, path, status, ready, maintenance, headers):
    code, body, response_headers = request(port, path, headers=headers)
    parsed = json.loads(body)
    expected = {"live": True, "ready": ready, "maintenance": maintenance}
    if (code != status or response_headers.get_content_type() != "application/json"
            or parsed != expected
            or any(type(value) is not bool for value in parsed.values())):
        raise RuntimeError(f"{path}: expected HTTP {status} with {expected!r}, "
                           f"received HTTP {code} with {body!r}")
    head_code, head_body, head_headers = request(port, path, method="HEAD", headers=headers)
    if (head_code, head_body, head_headers.get("Content-Length"),
            head_headers.get_content_type()) != (status, b"", str(len(body)), "application/json"):
        raise RuntimeError(f"{path}: HEAD did not match GET metadata")


def expect_json_fields(path, value, fields):
    if (type(value) is not dict or value.keys() != fields.keys()
            or any(type(value[key]) not in allowed for key, allowed in fields.items())):
        raise RuntimeError(f"{path}: unexpected JSON fields or types in {value!r}")


def expect_status(port, path, maintenance, headers):
    for _ in range(3):
        code, body, response_headers = request(port, path, headers=headers)
        head_code, head_body, head_headers = request(port, path, method="HEAD", headers=headers)
        if (code != 200 or response_headers.get_content_type() != "application/json"
                or response_headers.get("Content-Length") != str(len(body))
                or (head_code, head_body, head_headers.get_content_type())
                != (200, b"", "application/json")):
            raise RuntimeError(f"{path}: unexpected GET or HEAD response")
        # A live uptime can gain a digit between the two requests.
        if head_headers.get("Content-Length") == str(len(body)):
            break
    else:
        raise RuntimeError(f"{path}: HEAD did not match GET Content-Length")

    parsed = json.loads(body)
    if path == "/status":
        expect_json_fields(path, parsed, {
            "uptime_ms": (int,), "game_mode": (str,), "rooms": (int,),
            "games_running": (int,), "players": (int,), "online": (int,),
            "robots": (int,), "maintenance": (bool,),
        })
        if parsed["maintenance"] != maintenance:
            raise RuntimeError(f"{path}: unexpected maintenance state in {parsed!r}")
        return

    expect_json_fields(path, parsed, {"rooms": (list,)})
    for room in parsed["rooms"]:
        expect_json_fields(path, room, {
            "id": (int,), "state": (str,), "game_mode": (str,), "players": (int,),
            "capacity": (int,), "uptime_ms": (int, type(None)),
        })
        if (room["state"] not in ("waiting", "playing", "disposing")
                or (room["uptime_ms"] is not None and room["uptime_ms"] < 0)):
            raise RuntimeError(f"{path}: unexpected state or uptime in {room!r}")


def wait_for_status(process, port, path, status, timeout, headers=None):
    deadline = time.monotonic() + timeout
    while process.poll() is None and time.monotonic() < deadline:
        try:
            if request(port, path, headers=headers)[0] == status:
                return
        except OSError:
            pass
        time.sleep(0.05)
    raise RuntimeError(f"{path} did not return HTTP {status} (exit={process.poll()})")


def console(process, command):
    process.stdin.write(command + "\n")
    process.stdin.flush()


def smoke(executable, assets, timeout):
    with tempfile.TemporaryDirectory(prefix="qsan-health-") as directory:
        root = Path(directory)
        for name in ("lua", "lang", "extensions"):
            shutil.copytree(assets / name, root / name)

        ui_file = next((base / UI_FILE for base in
                        (assets, REPOSITORY_ROOT, *executable.parents)
                        if (base / UI_FILE).is_file()), None)
        if ui_file is not None:
            ui_mount = root / UI_FILE.parent
            ui_mount.parent.mkdir(parents=True)
            ui_mount.symlink_to(ui_file.parent, target_is_directory=True)

        config = root / "server.ini"
        token = secrets.token_hex(24)
        with socket.socket() as reservation:
            reservation.bind((HOST, 0))
            port = reservation.getsockname()[1]
        config.write_text(
            "[General]\nGameMode=02p\nBindAddress=127.0.0.1\n"
            f"HealthPort={port}\nHealthToken={token}\n",
            encoding="utf-8",
        )
        environment = dict(os.environ, XDG_CONFIG_HOME=str(root), XDG_DATA_HOME=str(root))
        with (root / "server.log").open("w+b") as log:
            process = subprocess.Popen(
                [str(executable), "--config", str(config), "--asset-root", str(root),
                 "--port", "0", "--websocket-port", "0"],
                cwd=root, env=environment, stdin=subprocess.PIPE,
                stdout=log, stderr=subprocess.STDOUT, text=True,
            )
            try:
                live = "/health/live"
                ready = "/health/ready"
                bearer = {"Authorization": f"Bearer {token}"}
                header = {"X-Health-Token": token}
                basic = {"Authorization": "Basic " + base64.b64encode(
                    f"ignored:{token}".encode()).decode()}
                paths = (live, ready, "/health")
                ui_paths = ("/health/ui", "/health/ui/")
                status_paths = ("/status", "/status/rooms", "/status/rooms/")
                wait_for_status(process, port, live, 401, timeout)
                for path in (*paths, *ui_paths):
                    expect(port, path, (401, b""))
                    expect(port, path, (401, b""), headers={"X-Health-Token": "wrong"})
                    expect(port, path, (401, b""), headers={"Authorization": "Basic dXNlcjp3cm9uZw=="})
                    expect(port, path + f"?token={token}", (401, b""))
                for path, credentials in zip(paths, (bearer, header, basic)):
                    expect_health(port, path, 200, True, False, credentials)
                for path in status_paths:
                    expect(port, path, (401, b""), headers={"X-Health-Token": "wrong"})
                    for method in ("GET", "HEAD"):
                        for target in (path, path + f"?token={token}"):
                            code, body, response_headers = request(port, target, method=method)
                            if (code, body, response_headers.get("WWW-Authenticate")) != (
                                    401, b"", 'Basic realm="Qsanguosha health"'):
                                raise RuntimeError(f"{path}: unexpected {method} auth response")
                    for credentials in (bearer, header, basic):
                        expect_status(port, path, False, credentials)
                    expect(port, path, (405, b""), method="POST", headers=bearer)
                expect(port, ready, (405, b""), method="POST", headers=bearer)
                expect(port, "/health/unknown", (404, b""), headers=bearer)
                expect(port, "/health/ui/unknown", (404, b""), headers=bearer)
                expect(port, "/status/unknown", (404, b""), headers=bearer)

                html = ui_file.read_bytes() if ui_file is not None else None
                for ui in ui_paths:
                    expect(port, ui, (401, b""), method="HEAD")
                    if html is None:
                        for method in ("GET", "HEAD"):
                            expect(port, ui, (404, b""), method=method, headers=basic)
                        continue
                    for method, expected_body in (("GET", html), ("HEAD", b"")):
                        code, body, response_headers = request(port, ui, method=method, headers=basic)
                        if (code, body, response_headers.get_content_type(),
                                response_headers.get("Content-Length")) != (
                                    200, expected_body, "text/html", str(len(html))):
                            raise RuntimeError(f"{ui}: unexpected {method} response (HTTP {code})")

                console(process, "maintenance on")
                wait_for_status(process, port, ready, 503, timeout, header)
                for path in paths:
                    expect_health(port, path, 200 if path == live else 503, False, True, header)
                for path in status_paths:
                    expect_status(port, path, True, header)
                console(process, "maintenance off")
                wait_for_status(process, port, ready, 200, timeout, header)
                for path in paths:
                    expect_health(port, path, 200, True, False, header)

                console(process, "shutdown")
                if process.wait(timeout=timeout) != 0:
                    raise RuntimeError(f"server exited with status {process.returncode}")
                try:
                    with socket.create_connection((HOST, port), timeout=1):
                        raise RuntimeError("health port still accepts connections after shutdown")
                except ConnectionRefusedError:
                    pass
            except Exception:
                log.seek(0)
                sys.stderr.write(log.read().decode(errors="replace"))
                raise
            finally:
                if process.poll() is None:
                    process.kill()
                    process.wait()
                process.stdin.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("server", type=Path, help="path to qsanguosha_server")
    parser.add_argument("--asset-root", type=Path, default=REPOSITORY_ROOT)
    parser.add_argument("--timeout", type=float, default=30)
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    smoke(args.server.resolve(), args.asset_root.resolve(), args.timeout)
    print("Dedicated server health smoke passed")


if __name__ == "__main__":
    main()
