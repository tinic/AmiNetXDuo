#!/usr/bin/env python3
"""tools/amiga against a stub httpd: streaming, exit status, refusals.

The stub speaks the wire format httpd does for the parts the client reads:
/run?stream=1 as chunked output ending with an RS status line, the 503 and
404 answers, /api.json, /screen.png.  Output is key=value plus the exit code.

SPDX-License-Identifier: MIT
"""

import http.server
import importlib.machinery
import io
import json
import os
import socket
import socketserver
import sys
import threading
import time
import types
import urllib.parse

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
CLIENT = os.path.join(ROOT, "tools", "amiga")

API = {"server": "httpd", "endpoints": [
    {"method": "POST", "path": "/run", "enabled": "yes"},
    {"method": "GET", "path": "/tasks", "enabled": "no", "enable_with": "-T"},
]}


class Stub(http.server.BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, *a):
        pass

    def send(self, status, body, ctype="text/plain", extra=None):
        self.send_response(status)
        self.send_header("Content-Type", ctype)
        self.send_header("Content-Length", str(len(body)))
        for k, v in (extra or {}).items():
            self.send_header(k, v)
        self.end_headers()
        self.wfile.write(body)

    def chunks(self, parts, extra):
        self.send_response(200)
        self.send_header("Transfer-Encoding", "chunked")
        for k, v in extra.items():
            self.send_header(k, v)
        self.end_headers()
        for p in parts:
            self.wfile.write(b"%x\r\n%s\r\n" % (len(p), p))
            self.wfile.flush()
        self.wfile.write(b"0\r\n\r\n")

    def do_GET(self):
        path = self.path.split("?")[0]
        if path == "/api.json":
            self.send(200, json.dumps(API).encode(), "application/json")
        elif path == "/screen.png":
            self.send(200, b"\x89PNG fake", "image/png", {"X-Amiga-Screen": "640x256x2"})
        elif path == "/info":
            self.send(200, b"api=/api\ncpu=68060\n")
        else:
            self.send(404, b"<html>404</html>", "text/html")

    def do_POST(self):
        u = urllib.parse.urlparse(self.path)
        qs = urllib.parse.parse_qs(u.query)
        body = self.rfile.read(int(self.headers.get("Content-Length", 0)))
        line = qs["cmd"][0] if "cmd" in qs else body.decode()
        if u.path != "/run":
            return self.send(404, b"<html>404</html>", "text/html")
        if line == "busy":
            return self.send(503, b"error=4 commands are running already\n",
                             extra={"Retry-After": "2"})
        if "detach" in qs:
            return self.send(202, b"job=7\nstate=running\n")
        if line == "cat":                       # stdin comes back
            return self.chunks([body, b"\x1erc=0 state=done\n"], {"X-Amiga-Job": "3"})
        rc, state = {"ok": (0, "done"), "fail": (20, "failed"),
                     "slow": (0, "timeout"), "none": (-1, "failed")}[line]
        self.chunks([b"line one\n", b"line two", b"\n\x1erc=%d state=%s\n" % (rc, state.encode())],
                    {"X-Amiga-Job": "1"})


# The client, loaded once and called in this process: a Python start per
# case cost 36 s under the macOS sanitizer tier's load.
AMIGA = types.ModuleType("amiga")
importlib.machinery.SourceFileLoader("amiga", CLIENT).exec_module(AMIGA)


class QuickAmiga(AMIGA.Amiga):
    """The client with a 5 s socket timeout: a stub answers in milliseconds,
    and a case that waits is a failure to see, not 30 s to sit through."""

    def __init__(self, host, timeout):
        super().__init__(host, min(timeout, 5.0))


AMIGA.Amiga = QuickAmiga


class StubServer(http.server.ThreadingHTTPServer):
    """No socket.getfqdn() at bind: HTTPServer.server_bind() asks DNS for
    the host's own name, which took 5 s on a macOS runner and 40 s under its
    sanitizer tier's load."""

    def server_bind(self):
        socketserver.TCPServer.server_bind(self)
        self.server_name = "localhost"
        self.server_port = self.server_address[1]


def run(args, stdin=None):
    saved = sys.stdin, sys.stdout, sys.stderr
    out, err = io.BytesIO(), io.StringIO()
    sys.stdin = io.TextIOWrapper(io.BytesIO(stdin or b""))
    sys.stdout = io.TextIOWrapper(out, write_through=True)
    sys.stderr = err
    try:
        rc = AMIGA.main(args)
    except SystemExit as e:
        rc = e.code
    finally:
        sys.stdout.flush()
        data = out.getvalue()
        sys.stdin, sys.stdout, sys.stderr = saved
    return rc, data, err.getvalue()


def main():
    srv = StubServer(("127.0.0.1", 0), Stub)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    host = "127.0.0.1:%d" % srv.server_address[1]
    bad = 0

    t0 = [time.time()]

    def check(name, cond):
        nonlocal bad
        now = time.time()
        print("%s=%s ms=%d" % (name, "ok" if cond else "FAIL", (now - t0[0]) * 1000))
        t0[0] = now
        bad += 0 if cond else 1

    rc, out, err = run(["-H", host, "run", "--", "ok"])
    check("run_output", out == b"line one\nline two\n")
    check("run_rc", rc == 0 and "state=done" in err)
    rc, out, err = run(["-H", host, "run", "fail"])
    check("run_rc_20", rc == 20 and out.endswith(b"line two\n"))
    rc, _, _ = run(["-H", host, "run", "-t", "2", "--", "slow"])
    check("run_timeout", rc == 124)
    rc, _, _ = run(["-H", host, "run", "none"])
    check("run_nostart", rc == 127)
    rc, out, _ = run(["-H", host, "run", "-i", "-", "--", "cat"], stdin=b"in put\n")
    check("run_stdin", rc == 0 and out == b"in put\n")
    rc, out, _ = run(["-H", host, "run", "--detach", "--", "ok"])
    check("run_detach", rc == 0 and out.startswith(b"job=7"))
    rc, _, err = run(["-H", host, "run", "busy"])
    check("run_busy", rc == 4 and "4 commands are running" in err)
    rc, _, err = run(["-H", host, "tasks"])
    check("disabled_names_switch", rc == 4 and "-T" in err)
    rc, out, _ = run(["-H", host, "info"])
    check("info", rc == 0 and b"cpu=68060" in out)
    rc, out, err = run(["-H", host, "shot", "-o", "-"])
    check("shot", rc == 0 and out.startswith(b"\x89PNG") and "640x256x2" in err)

    # Bound and not listening for the whole check: a port closed again could
    # be taken by a parallel test that accepts and never answers, which is a
    # 30 s client timeout instead of a refusal.
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    dead = "127.0.0.1:%d" % s.getsockname()[1]
    rc, _, err = run(["-H", dead, "info"])
    s.close()
    check("down", rc == 3 and "amiga=down" in err)
    rc, _, _ = run(["run", "ok"])
    check("no_host", rc == 2)

    srv.shutdown()
    print("amiga_client=%s" % ("pass" if bad == 0 else "fail"))
    return 1 if bad else 0


if __name__ == "__main__":
    os.environ.pop("AMIGA_HOST", None)
    sys.exit(main())
