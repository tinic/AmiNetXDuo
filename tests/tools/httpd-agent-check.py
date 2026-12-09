#!/usr/bin/env python3
"""Check httpd's endpoints on a live guest, from nothing but its address.

    tests/tools/httpd-agent-check.py ADDRESS PORT OUTDIR [--reboot] [--cmd DIR]

Starts at GET /, follows the Link header to /api, and calls every enabled
endpoint there once with its own example, then the cases that matter: a
command that fails, one that outlives its timeout, runs in parallel up to the
cap and the one past it, an interactive command, a client that goes away,
a run beside an open /shell, input into a requester, /screen.png decoded and
compared with /info, and with --reboot one real reboot with a file written
just before it.  `--cmd DIR` is where Version, Wait and RequestChoice are
(default DH0:).

Output is key=value, one check a line.  Exit status 0 when every check
passed, 1 when one did not, 3 when the guest never answered.

SPDX-License-Identifier: MIT
"""

import base64
import http.client
import json
import os
import re
import socket
import struct
import sys
import threading
import time
import urllib.parse
import zlib

HERE = os.path.dirname(os.path.abspath(__file__))
CLIENT = os.path.join(os.path.dirname(os.path.dirname(HERE)), "tools", "amiga")

ADDR, PORT, OUT = sys.argv[1], int(sys.argv[2]), sys.argv[3]
REBOOT = "--reboot" in sys.argv
CMD = sys.argv[sys.argv.index("--cmd") + 1] if "--cmd" in sys.argv else "DH0:"
VERSION = CMD + "Version bsdsocket.library"
FAILED = 0


def kv(key, value):
    print("%s=%s" % (key, value), flush=True)


def check(key, ok, detail=""):
    global FAILED
    kv(key, "ok" if ok else "FAIL" + ((" " + str(detail)) if detail else ""))
    if not ok:
        FAILED += 1
    return ok


def req(method, path, body=None, headers=None, timeout=60):
    c = http.client.HTTPConnection(ADDR, PORT, timeout=timeout)
    c.request(method, path, body=body, headers=headers or {})
    r = c.getresponse()
    data = r.read()
    c.close()
    return r, data


def lines(data):
    d = {}
    for ln in data.decode("utf-8", "replace").splitlines():
        k, sep, v = ln.partition("=")
        if sep:
            d[k] = v
    return d


def run(line, **q):
    path = "/run?" + urllib.parse.urlencode(q) if q else "/run"
    t0 = time.time()
    r, data = req("POST", path, body=line.encode(), timeout=120)
    return r, data, time.time() - t0


def job(jid):
    r, data = req("GET", "/jobs/%s" % jid)
    return r.getheader("X-Amiga-State"), r.getheader("X-Amiga-RC"), data


def wait_job(jid, secs):
    end = time.time() + secs
    while time.time() < end:
        st, rc, data = job(jid)
        if st != "running":
            return st, rc, data
        time.sleep(0.3)
    return "running", None, b""


# ------------------------------------------------------------------ PNG --

def png_decode(data):
    """(width, height, rows of RGB tuples) for the two shapes httpd writes."""
    assert data[:8] == b"\x89PNG\r\n\x1a\n"
    at, idat, pal = 8, b"", None
    while at < len(data):
        n = struct.unpack(">I", data[at:at + 4])[0]
        t = data[at + 4:at + 8]
        body = data[at + 8:at + 8 + n]
        if zlib.crc32(t + body) != struct.unpack(">I", data[at + 8 + n:at + 12 + n])[0]:
            raise ValueError("bad CRC in " + t.decode())
        if t == b"IHDR":
            w, h, bits, ctype = struct.unpack(">IIBB", body[:10])
        elif t == b"PLTE":
            pal = [tuple(body[i:i + 3]) for i in range(0, n, 3)]
        elif t == b"IDAT":
            idat += body
        at += 12 + n
    raw = zlib.decompress(idat)
    rb = w * 3 if ctype == 2 else (w * bits + 7) // 8
    rows = []
    for y in range(h):
        line = raw[y * (rb + 1) + 1:(y + 1) * (rb + 1)]
        if ctype == 2:
            rows.append([tuple(line[x * 3:x * 3 + 3]) for x in range(w)])
        else:
            px = []
            for x in range(w):
                bit = x * bits
                v = (line[bit // 8] >> (8 - bits - bit % 8)) & ((1 << bits) - 1)
                px.append(pal[v])
            rows.append(px)
    return w, h, rows


def shot(name):
    r, data = req("GET", "/screen.png")
    if r.status != 200:
        return None, r.status, data
    with open(os.path.join(OUT, name), "wb") as f:
        f.write(data)
    return png_decode(data), r.status, data


# ----------------------------------------------------------------- checks --

def discovery():
    for _ in range(60):
        try:
            r, _ = req("GET", "/", timeout=5)
            break
        except OSError:
            time.sleep(2)
    else:
        kv("agent_check", "no_answer")
        sys.exit(3)
    link = r.getheader("Link") or ""
    check("link_header", "</api>" in link and "service-desc" in link, link)
    m = re.search(r"<([^>]+)>", link)
    r, data = req("GET", m.group(1) if m else "/api")
    text = data.decode()
    check("api_text", r.status == 200 and text.startswith("server=httpd\n"))
    r, data = req("GET", "/api.json")
    api = json.loads(data)
    check("api_json", r.status == 200 and len(api["endpoints"]) > 10)
    r, _ = req("OPTIONS", "/api")
    check("options_api", r.status == 200 and "GET" in (r.getheader("Allow") or ""))
    r, data = req("GET", "/DH0/no-such-file-here")
    check("404_names_api", r.status == 404 and b"/api" in data)
    return api


def examples(api):
    """Every enabled endpoint once, with the example /api gives for it."""
    for e in api["endpoints"]:
        ex = e.get("example", "")
        # Not /reboot (its own test) and not /iperf, which waits for a peer.
        if (e.get("enabled") != "yes" or not ex or "/reboot" in e["path"] or
                e["path"].startswith("/iperf")):
            continue
        method = "GET"
        m = re.search(r"-X (\w+)", ex)
        if m:
            method = m.group(1)
        body = None
        m = re.search(r"--data-binary '([^']*)'", ex)
        if m:
            method, body = "POST", m.group(1).encode()
        url = re.search(r"'?(http://[^ ']+)'?\s*$", ex).group(1)
        path = urllib.parse.urlsplit(url)
        path = path.path + ("?" + path.query if path.query else "")
        try:
            r, _ = req(method, path, body=body, timeout=30)
        except OSError as err:
            check("example_%s_%s" % (method, e["path"]), False, err)
            continue
        check("example_%s_%s" % (method, e["path"].strip("/").replace("/", "_")
                                 .replace("<", "").replace(">", "") or "root"),
              r.status < 500 or e["path"] == "/screen.png", r.status)


def runs():
    r, data, t = run(VERSION)
    check("run_version", r.status == 200 and r.getheader("X-Amiga-State") == "done"
          and r.getheader("X-Amiga-RC") == "0" and b"bsdsocket" in data, data[:80])
    kv("run_version_s", "%.2f" % t)

    r, data, _ = run("NoSuchCommandHere")
    check("run_fail", r.getheader("X-Amiga-State") == "failed" and
          int(r.getheader("X-Amiga-RC") or 0) >= 10, r.getheader("X-Amiga-RC"))

    r, data, t = run(CMD + "Wait 30", timeout=2)
    check("run_timeout", r.getheader("X-Amiga-State") == "timeout" and t < 10,
          "%.1fs" % t)

    # Two at once, each three seconds: both done in well under six.
    res = []
    th = [threading.Thread(target=lambda: res.append(run(CMD + "Wait 3"))) for _ in range(2)]
    t0 = time.time()
    [x.start() for x in th]
    [x.join() for x in th]
    check("run_parallel", len(res) == 2 and all(r.getheader("X-Amiga-State") == "done"
                                                 for r, _, _ in res)
          and time.time() - t0 < 5.5, "%.1fs" % (time.time() - t0))

    # The cap: four detached, the fifth refused with Retry-After.
    ids = []
    for _ in range(4):
        r, data, _ = run(CMD + "Wait 4", detach=1)
        ids.append(lines(data).get("job"))
    r, data, _ = run(CMD + "Wait 4", detach=1)
    check("run_cap_503", r.status == 503 and r.getheader("Retry-After") is not None,
          r.status)
    r, data = req("GET", "/jobs")
    check("jobs_list", all(("job.%s.state" % i) in lines(data) for i in ids))
    for i in ids:
        wait_job(i, 15)

    # Ctrl-C through DELETE, and through /signal by command name.
    r, data, _ = run(CMD + "Wait 30", detach=1)
    jid = lines(data)["job"]
    time.sleep(1)
    r, data = req("DELETE", "/jobs/%s" % jid)
    st, rc, _ = wait_job(jid, 5)
    check("job_delete_breaks", r.status == 200 and st != "running", st)
    r, data, _ = run(CMD + "Wait 30", detach=1)
    jid = lines(data)["job"]
    r2, data2, _ = run(CMD + "Wait 30", detach=1)
    jid2 = lines(data2)["job"]
    time.sleep(1)
    r, data = req("POST", "/signal?task=Wait")
    check("signal_ambiguous_409", r.status == 409 and data.count(b"match=") >= 2, r.status)
    req("DELETE", "/jobs/%s" % jid2)
    wait_job(jid2, 5)
    r, data = req("POST", "/signal?task=Wait&sig=c")
    st, _, _ = wait_job(jid, 5)
    check("signal_by_name", r.status == 200 and st != "running", r.status)

    r, data = req("GET", "/tasks")
    check("tasks", r.status == 200 and b"name=" in data and b"\tstate=" in data)

    # stdin from the body; and none at all, which must not wait.
    r, data = req("POST", "/run?" + urllib.parse.urlencode({"cmd": "Ask q"}), body=b"y\n")
    check("run_stdin", r.getheader("X-Amiga-RC") == "5", r.getheader("X-Amiga-RC"))
    r, data, t = run("Ask q")
    check("run_nil_input", r.getheader("X-Amiga-State") == "done" and t < 5, "%.1fs" % t)

    # A client that goes away mid-run: the next run is not held up by it.
    s = socket.create_connection((ADDR, PORT))
    line = (CMD + "Wait 3").encode()
    s.sendall(b"POST /run HTTP/1.1\r\nHost: x\r\nContent-Length: %d\r\n\r\n%s" % (len(line), line))
    time.sleep(1)
    s.close()
    r, data, t = run(VERSION)
    check("run_after_drop", r.getheader("X-Amiga-State") == "done" and t < 5, "%.1fs" % t)

    # A run beside an open /shell session.
    s = socket.create_connection((ADDR, PORT))
    key = base64.b64encode(os.urandom(16))
    s.sendall(b"GET /shell HTTP/1.1\r\nHost: x\r\nUpgrade: websocket\r\n"
              b"Connection: Upgrade\r\nSec-WebSocket-Key: " + key +
              b"\r\nSec-WebSocket-Version: 13\r\n\r\n")
    head = s.recv(1024)
    r, data, t = run(VERSION)
    check("run_beside_shell", head.startswith(b"HTTP/1.1 101") and
          r.getheader("X-Amiga-State") == "done", head[:20])
    s.close()

    # tools/amiga: streamed output, RC as the exit status.
    import subprocess
    p = subprocess.run([sys.executable, CLIENT, "-H", "%s:%d" % (ADDR, PORT), "run",
                        "--", VERSION], capture_output=True, timeout=60)
    check("client_run", p.returncode == 0 and b"bsdsocket" in p.stdout and
          b"\x1e" not in p.stdout, p.returncode)
    p = subprocess.run([sys.executable, CLIENT, "-H", "%s:%d" % (ADDR, PORT), "run",
                        "NoSuchCommandHere"], capture_output=True, timeout=60)
    check("client_run_rc", p.returncode >= 10, p.returncode)


def screen_and_input():
    """A requester: its picture, a click on its left button, the RC it gives."""
    # A first requester, answered from the keyboard: it opens the Workbench
    # screen on a drive that has no Workbench, and proves the key path.
    r, data, _ = run(CMD + 'RequestChoice TITLE "agent" BODY "First" GADGETS "OK" "Cancel"',
                     detach=1, timeout=60)
    jid = lines(data)["job"]
    time.sleep(3)
    req("POST", "/input?key=" + urllib.parse.quote("lamiga+v"))
    # RequestChoice prints the number of the gadget: 1 for the leftmost.
    st, rc, out = wait_job(jid, 5)
    check("input_key_answers_requester", st == "done" and out.strip() == b"1",
          "%s %r" % (st, out))
    time.sleep(1)
    before = shot("before.png")[0]
    r, data, _ = run(CMD + 'RequestChoice TITLE "agent" BODY "Click OK" GADGETS "OK" "Cancel"',
                     detach=1, timeout=60)
    jid = lines(data)["job"]
    time.sleep(3)
    got, status, raw = shot("requester.png")
    r, info = req("GET", "/info")
    info = lines(info)
    if not check("screen_png", got is not None, status):
        return
    w, h, rows = got
    check("screen_matches_info", str(w) == info.get("screen.width") and
          str(h) == info.get("screen.height"), "%dx%d %s" % (w, h, info.get("screen.width")))
    check("screen_not_flat", len({p for row in rows[::4] for p in row[::4]}) > 1)

    # The requester is what changed: its box, and the left button near its
    # bottom-left corner.
    box = None
    if before is not None and before[0] == w and before[1] == h:
        diff = [(x, y) for y in range(0, h, 2) for x in range(0, w, 2)
                if rows[y][x] != before[2][y][x]]
        if diff:
            xs, ys = [p[0] for p in diff], [p[1] for p in diff]
            box = (min(xs), min(ys), max(xs), max(ys))
    kv("requester_box", box)
    if box:
        x, y = box[0] + 24, box[3] - 8
        r, data = req("POST", "/input?click=%d,%d" % (x, y))
        check("input_click", r.status == 200, r.status)
        st, rc, out = wait_job(jid, 5)
    else:
        st = "running"
    if st == "running":
        kv("input_click_fallback", "lamiga+v")
        req("POST", "/input?key=lamiga%2Bv")
        st, rc, _ = wait_job(jid, 5)
        check("input_click_answered", False, "the click missed; the key answered it" if st != "running" else "")
    else:
        check("input_click_answers_requester", out.strip() == b"1", repr(out))

    r, data = req("POST", "/input?type=" + urllib.parse.quote("ab"))
    check("input_type", r.status == 200 and b"events=2" in data, data)
    r, data = req("POST", "/input?key=nosuchkey")
    check("input_bad_key_400", r.status == 400)

    # An interactive command left waiting: it ends at its timeout and the
    # next run is answered at once.
    r, data, t = run(CMD + 'RequestChoice TITLE "x" BODY "wait" GADGETS "OK"', timeout=2)
    check("interactive_times_out", r.getheader("X-Amiga-State") == "timeout" and t < 10,
          "%.1fs" % t)
    r, data, t = run(VERSION)
    check("run_after_interactive", r.getheader("X-Amiga-State") == "done" and t < 5,
          "%.1fs" % t)
    # It ignored Ctrl-C and still holds a job slot: answer it.
    time.sleep(1)
    req("POST", "/input?key=" + urllib.parse.quote("lamiga+v"))
    time.sleep(2)


def reboot():
    stamp = ("written %f before the reboot\n" % time.time()).encode()
    r, _ = req("PUT", "/DH0/rebootprobe.txt", body=stamp)
    check("reboot_put", r.status in (201, 204), r.status)
    t0 = time.time()
    r, data = req("POST", "/reboot")
    check("reboot_202", r.status == 202 and b"reboot=flushing" in data, r.status)
    time.sleep(5)
    back = False
    while time.time() - t0 < 240:
        try:
            r, _ = req("GET", "/api", timeout=5)
            if r.status == 200:
                back = True
                break
        except OSError:
            pass
        time.sleep(2)
    kv("reboot_downtime_s", "%.0f" % (time.time() - t0))
    check("reboot_back", back)
    if back:
        r, data = req("GET", "/DH0/rebootprobe.txt")
        check("reboot_file_intact", r.status == 200 and data == stamp)


def main():
    os.makedirs(OUT, exist_ok=True)
    api = discovery()
    r, data = req("GET", "/info")
    info = lines(data)
    check("info", r.status == 200 and info.get("api") == "/api" and "cpu" in info)
    for k in ("version", "bsdsocket", "kickstart", "cpu", "chip_free", "uptime_s", "interfaces"):
        kv("info_" + k, info.get(k))
    screen_and_input()
    runs()
    examples(api)
    if REBOOT:
        reboot()
    kv("agent_check", "pass" if FAILED == 0 else "fail")
    kv("agent_check_failed", FAILED)
    return 1 if FAILED else 0


if __name__ == "__main__":
    sys.exit(main())
