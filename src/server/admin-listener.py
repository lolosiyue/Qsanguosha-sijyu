"""Private child of the dedicated server. Bootstrap arrives through its stdin pipe."""
import base64
import queue
import ctypes
import ctypes.util
import datetime
import ipaddress
import json
import math
import os
import re
import secrets
import socket
import sys
import threading
import time
import unicodedata
from http.server import BaseHTTPRequestHandler, HTTPServer
from urllib.parse import parse_qsl

DEFAULTS = dict(OperationNoLimit=False, RandomSeat=True, CountDownSeconds=3,
                OperationTimeout=15, NullificationCountDown=8)
LIMITS = dict(OperationTimeout=(5, 60), CountDownSeconds=(0, 10), NullificationCountDown=(5, 15))
ROUTES = {"/admin/ui": ("GET", "HEAD"), "/admin/session": ("GET", "HEAD", "POST", "DELETE"),
          "/admin/settings": ("GET", "HEAD", "PATCH")}


class Error(Exception):
    def __init__(self, status, code, **headers):
        self.status, self.code, self.headers = status, code, headers


def invalid(*unused):
    raise Error(400, "invalid_request")


def unique(pairs):
    obj = dict(pairs)
    if len(obj) != len(pairs):
        invalid()
    return obj


def read_json(body):
    try:
        obj = json.loads(body.decode("utf-8"), object_pairs_hook=unique, parse_constant=invalid)
    except (ValueError, RecursionError):
        invalid()
    if type(obj) is not dict:
        invalid()
    return obj


def credentials(config):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_.-]{0,63}", config["username"]):
        raise ValueError()
    phc = config["hash"].encode("ascii")
    match = re.fullmatch(rb"\$argon2id\$v=19\$m=65536,t=3,p=1\$([A-Za-z0-9+/]{22})\$([A-Za-z0-9+/]{43})", phc)
    if not match:
        raise ValueError()
    for field in match.groups():
        if base64.b64encode(base64.b64decode(field + b"==")).rstrip(b"=") != field:
            raise ValueError()
    verify = ctypes.CDLL(ctypes.util.find_library("argon2") or "libargon2.so.1").argon2id_verify
    verify.argtypes = [ctypes.c_char_p, ctypes.c_char_p, ctypes.c_size_t]

    def matches(username, password):
        try:
            raw = password.encode("utf-8")
        except UnicodeError:
            raw = b""
        return verify(phc, raw, len(raw)) == 0 and username == config["username"] and bool(raw)
    return matches


def validate(key, value):
    if key.startswith(("Admin", "Health")) or key.endswith("Port") or key in ("Address", "BindAddress"):
        raise Error(403, "forbidden_key")
    if key != "ServerName" and key not in DEFAULTS:
        raise Error(422, "unknown_key")
    expected = str if key == "ServerName" else type(DEFAULTS[key])
    if type(value) is not expected:
        raise Error(422, "invalid_type")
    if expected is str:
        zero_width = "\u200b\u200c\u200d\u2060\ufeff"
        valid = (1 <= len(value) <= 64
                 and any(not c.isspace() and c not in zero_width for c in value)
                 and all(unicodedata.category(c) not in ("Cc", "Cs") for c in value))
    elif expected is int:
        low, high = LIMITS[key]
        valid = low <= value <= high
    else:
        valid = True
    if not valid:
        raise Error(422, "invalid_value")


class Store:
    def __init__(self):
        self.replies = queue.Queue()

    def start(self):
        def read_parent():
            try:
                for line in sys.stdin.buffer:
                    self.replies.put(json.loads(line))
            finally:
                os._exit(0)

        threading.Thread(target=read_parent, daemon=True).start()

    def request(self, obj):
        print(json.dumps(obj, ensure_ascii=True), flush=True)
        response = self.replies.get()
        if "error" in response:
            code = response["error"]
            raise Error(503 if code == "persistence_unavailable" else 409, code)
        return response

    def snapshot(self):
        return self.request({})

    def patch(self, obj):
        return self.request(obj)


class Application:
    def __init__(self, config, store):
        self.config, self.store = config, store
        self.verify = credentials(config)
        self.sessions, self.failures = {}, {}

    def login(self, obj, peer, old, now):
        if set(obj) != {"username", "password"} or any(type(v) is not str for v in obj.values()):
            invalid()
        attempts, until = self.failures.get(peer, ([], 0))
        if until > now:
            raise Error(429, "login_rate_limited", **{"Retry-After": str(math.ceil(until - now))})
        if not self.verify(obj["username"], obj["password"]):
            now = time.monotonic()
            attempts = [t for t in attempts if t > now - 300] + [now]
            self.failures[peer] = attempts, now + 300 if len(attempts) >= 5 else 0
            raise Error(401, "invalid_credentials")
        self.sessions.pop(old, None)
        sid = secrets.token_urlsafe(32)
        expiry = datetime.datetime.now(datetime.timezone.utc) + datetime.timedelta(seconds=1800)
        session = dict(username=obj["username"], expiresAt=expiry.isoformat(), csrfToken=secrets.token_urlsafe(32))
        self.sessions[sid] = time.monotonic() + 1800, session
        return 201, session, {"Set-Cookie": cookie(sid, 1800)}

    def dispatch(self, method, target, headers, body_reader, peer):
        path, sep, query = target.partition("?")
        admin = path == "/admin" or path.startswith("/admin/")
        if admin and ("Authorization" in headers or "X-Health-Token" in headers
                      or any(k == "token" for k, _ in parse_qsl(query, keep_blank_values=True))):
            raise Error(401, "invalid_credentials")
        if any(len(headers.get_all(k)) != 1 for k in headers):
            invalid()
        if sep:
            raise Error(400, "unexpected_query")
        host = headers.get("Host", "")
        if host not in self.config["hosts"] or (method in ("POST", "DELETE", "PATCH")
                                                and headers.get("Origin") != "http://" + host):
            raise Error(403, "origin_denied")
        if path not in ROUTES:
            raise Error(404, "route_not_found")
        if method not in ROUTES[path]:
            raise Error(405, "method_not_allowed", Allow=", ".join(ROUTES[path]))
        now = time.monotonic()
        self.sessions = {k: v for k, v in self.sessions.items() if v[0] > now}
        self.failures = {k: v for k, v in self.failures.items() if v[1] > now or v[0][-1] > now - 300}
        ids = [v.strip() for part in headers.get("Cookie", "").split(";")
               for k, _, v in [part.partition("=")] if k.strip() == "qs_admin_session"]
        sid = ids[0] if len(ids) == 1 else ""
        session = self.sessions.get(sid)
        if path != "/admin/ui" and method != "POST":
            if session is None:
                raise Error(401, "session_required")
            if method in ("PATCH", "DELETE") and not secrets.compare_digest(
                    headers.get("X-CSRF-Token", "").encode("latin1"), session[1]["csrfToken"].encode()):
                raise Error(403, "csrf_failed")
        body = body_reader()
        # Reading a request body can outlast the session used for its headers.
        if session is not None and method != "POST" and path != "/admin/ui" and session[0] <= time.monotonic():
            raise Error(401, "session_required")
        if method in ("PATCH", "POST"):
            if not re.fullmatch(r'application/json(?:\s*;\s*charset\s*=\s*(?:utf-8|"utf-8"))?',
                                headers.get("Content-Type", ""), re.I):
                raise Error(415, "unsupported_media_type")
            obj = read_json(body)
        elif body:
            invalid()
        if path == "/admin/ui":
            return 200, self.config["html"].encode(), {}
        if method == "POST":
            return self.login(obj, peer, sid, time.monotonic())
        if method == "DELETE":
            del self.sessions[sid]
            return 204, None, {"Set-Cookie": cookie("", 0)}
        if path == "/admin/session":
            return 200, session[1], {}
        if method != "PATCH":
            return 200, self.store.snapshot(), {}
        if (set(obj) - {"revision", "key", "value", "confirm"} or "value" not in obj
                or type(obj.get("revision")) is not str or type(obj.get("key")) is not str):
            invalid()
        key, value, confirm = obj["key"], obj["value"], obj.get("confirm")
        validate(key, value)
        if isinstance(confirm, dict) and set(confirm) - {"key", "value", "requiresRestart"}:
            invalid()
        if (type(confirm) is not dict or confirm.get("key") != key or confirm.get("requiresRestart") is not True
                or type(confirm.get("value")) is not type(value) or confirm["value"] != value):
            raise Error(409, "confirmation_mismatch")
        return 200, self.store.patch(obj), {}


def cookie(sid, age):
    return f"qs_admin_session={sid}; Path=/admin; HttpOnly; SameSite=Strict; Max-Age={age}"


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def __getattr__(self, name):
        if name.startswith("do_"):
            return self.handle_route
        raise AttributeError(name)

    def body(self):
        length = self.headers.get("Content-Length", "0")
        if "Transfer-Encoding" in self.headers or not re.fullmatch("[0-9]+", length):
            invalid()
        if len(length.lstrip("0")) > 4 or int(length.lstrip("0") or "0") > 8192:
            raise Error(413, "body_too_large")
        count = int(length.lstrip("0") or "0")
        data = self.rfile.read(count)
        if len(data) != count:
            invalid()
        return data

    def handle_route(self):
        try:
            target = self.requestline.split()[1]
            status, obj, headers = self.server.app.dispatch(self.command, target, self.headers,
                                                            self.body, self.client_address[0])
        except Error as error:
            status, obj, headers = error.status, {"error": {"code": error.code}}, error.headers
        self.reply(status, obj, headers)

    def send_error(self, code, message=None, explain=None):
        self.reply(400, {"error": {"code": "invalid_request"}}, {})

    def reply(self, status, obj, headers):
        html = isinstance(obj, bytes)
        body = obj if html else b"" if obj is None else json.dumps(obj, allow_nan=False).encode()
        self.send_response_only(status)
        self.send_header("Connection", "close")
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        if status != 204:
            self.send_header("Content-Type", "text/html; charset=utf-8" if html else "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
        for k, v in headers.items():
            self.send_header(k, v)
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(body)
        self.close_connection = True


def main():
    config = json.loads(sys.stdin.buffer.readline())
    address = ipaddress.ip_address(config["address"])
    if not address.is_loopback:
        raise ValueError()
    host = f"[{address}]" if address.version == 6 else str(address)
    config["hosts"] = {f"{h}:{config['port']}" for h in (host, "localhost")}
    if config["port"] == 80:
        config["hosts"].update((host, "localhost"))
    app = Application(config, Store())

    class Listener(HTTPServer):
        address_family = socket.AF_INET6 if address.version == 6 else socket.AF_INET

        def get_request(self):
            conn, addr = super().get_request()
            conn.settimeout(3)
            return conn, addr

        def handle_error(self, request, client_address):
            pass

    with Listener((str(address), config["port"]), Handler) as listener:
        app.store.start()
        listener.app = app
        listener.serve_forever()


if __name__ == "__main__":
    main()
