#!/usr/bin/env python3
"""The httpd half of the profile training: a fixed load, then Ctrl-C.

    tests/tools/pgo-httpd-load.py HOST PORT [--volume DH0] [--scale N]

tests/tools/run-pgo-train.sh -H runs this against an instrumented httpd
(AMINETXDUO_PGO=GENERATE) in Amiberry, through a SLIRP port forward.  The
guest runs `httpd -T -C -F` in the foreground; the last request here is
POST /signal?task=httpd, and httpd then writes its counts as it exits
(AMI_PGO_DUMP() at the end of main()).

FIXED WORK, NOT FIXED TIME, as in run-pgo-train.sh: every step is a count of
requests, bytes or WebSocket messages, so a slower or faster emulator gives
the same profile.  The mix is roughly the one agents use, in this order:

  discovery    /api, /api.json, /info, /tasks, /jobs, /, the three pages
  /run         Echo, a SYS: command with output, ?stream=1, ?detach=1 with
               /jobs/<id> and DELETE
  WebDAV       MKCOL; PUT and GET of large and of small files; PROPFIND at
               depth 0 and 1; COPY, MOVE, LOCK, UNLOCK, DELETE
  console      a scrolling Shell and full-screen changes (SYS:fbchurn), on
               a chipset screen and on a 32-bit graphics card screen, each
               a fixed number of /console messages with keystrokes into it;
               /input on each screen, /screen.png on the chipset one
  /shell       one session: commands typed, output read
  stop         POST /signal to httpd (Ctrl-C)

The card screen needs an RTG board in the guest with a mode of depth 24 or
32 (SYS:rtgmodes lists them).  Without one this exits 1: a profile without
the card path would not be the profile of the machines the fat flavour is
for.

Output: one key=value line per step and a last result= line.  Exit 0 when
every step got the answers it expects, 1 otherwise, 2 when httpd never
answered.

SPDX-License-Identifier: MIT
"""

import http.client
import importlib.util
import os
import re
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load_probe():
    spec = importlib.util.spec_from_file_location(
        "console_probe", os.path.join(HERE, "console-probe.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


probe = load_probe()

HOST = ""
PORT = 0
FAILS = []


def say(k, v):
    print("%s=%s" % (k, v))
    sys.stdout.flush()


def fail(step, why):
    FAILS.append(step)
    say("fail", "%s:%s" % (step, why))


def request(method, path, body=None, headers=None, timeout=120):
    """(status, headers dict, body bytes); status 0 when nothing answered."""
    c = http.client.HTTPConnection(HOST, PORT, timeout=timeout)
    try:
        c.request(method, path, body=body, headers=headers or {})
        r = c.getresponse()
        data = r.read()
        return r.status, {k.lower(): v for k, v in r.getheaders()}, data
    except (OSError, http.client.HTTPException) as e:
        return 0, {}, str(e).encode()
    finally:
        c.close()


def want(step, got, codes):
    if got[0] not in codes:
        fail(step, "status_%s" % got[0])
        return False
    return True


def run(cmd, query="", step="run"):
    """POST /run; returns (status, rc, output text)."""
    got = request("POST", "/run" + query, body=cmd.encode(),
                  headers={"Content-Type": "text/plain"})
    if not want(step, got, (200, 202)):
        return got[0], None, ""
    rc = got[1].get("x-amiga-rc")
    return got[0], rc, got[2].decode("utf-8", "replace")


# ------------------------------------------------------------- the steps --

def discovery():
    n = 0
    for path in ("/api", "/api.json", "/info", "/tasks", "/jobs", "/",
                 "/files", "/shell", "/console"):
        want("discovery", request("GET", path), (200,))
        n += 1
    say("discovery_requests", n)


def run_endpoint(scale):
    n = 0
    for i in range(10 * scale):
        st, rc, out = run("Echo pgo%d" % i, step="run_echo")
        n += 1
        if st == 200 and ("pgo%d" % i) not in out:
            fail("run_echo", "output")
    for _ in range(2 * scale):
        st, rc, out = run("SYS:netstat -s", step="run_netstat")
        n += 1
        if st == 200 and rc != "0":
            fail("run_netstat", "rc_%s" % rc)
    for _ in range(2 * scale):
        st, rc, out = run("SYS:netstat -s", "?stream=1", step="run_stream")
        n += 1
        if st == 200 and not out:
            fail("run_stream", "empty")
    for i in range(2 * scale):
        st, _, out = run("Echo detached%d" % i, "?detach=1", step="run_detach")
        n += 1
        m = re.search(r"job=(\d+)", out)
        if not m:
            fail("run_detach", "no_job")
            continue
        job = m.group(1)
        for _ in range(50):
            got = request("GET", "/jobs/" + job)
            n += 1
            if got[1].get("x-amiga-state") != "running":
                break
            time.sleep(0.1)
        want("run_detach", request("DELETE", "/jobs/" + job), (200,))
        n += 1
    say("run_requests", n)


def webdav(vol, scale):
    base = "/%s/pgohttpd" % vol
    big = [os.urandom(1024 * 1024) for _ in range(2)]
    small = [os.urandom(4096 + 37 * i) for i in range(12 * scale)]
    n = 0
    request("DELETE", base + "/")
    want("mkcol", request("MKCOL", base + "/"), (201,))
    n += 1
    for i, b in enumerate(big):
        want("put_big", request("PUT", "%s/big%d.bin" % (base, i), body=b),
             (200, 201, 204))
        n += 1
    for _ in range(2):
        for i, b in enumerate(big):
            got = request("GET", "%s/big%d.bin" % (base, i))
            n += 1
            if want("get_big", got, (200,)) and got[2] != b:
                fail("get_big", "bytes")
    for i, b in enumerate(small):
        want("put_small", request("PUT", "%s/s%02d.dat" % (base, i), body=b),
             (200, 201, 204))
        n += 1
    for i, b in enumerate(small):
        got = request("GET", "%s/s%02d.dat" % (base, i))
        n += 1
        if want("get_small", got, (200,)) and got[2] != b:
            fail("get_small", "bytes")
    pf = (b'<?xml version="1.0" encoding="utf-8"?>'
          b'<D:propfind xmlns:D="DAV:"><D:allprop/></D:propfind>')
    for _ in range(3 * scale):
        want("propfind", request("PROPFIND", base + "/", body=pf,
                                 headers={"Depth": "1",
                                          "Content-Type": "application/xml"}),
             (207,))
        want("propfind", request("PROPFIND", base + "/s00.dat",
                                 headers={"Depth": "0"}), (207,))
        want("propfind", request("PROPFIND", "/%s/" % vol,
                                 headers={"Depth": "1"}), (207,))
        want("head", request("HEAD", base + "/big0.bin"), (200,))
        n += 4
    dest = "http://%s:%d%s" % (HOST, PORT, base)
    want("copy", request("COPY", base + "/big0.bin",
                         headers={"Destination": dest + "/big2.bin"}),
         (201, 204))
    want("move", request("MOVE", base + "/big2.bin",
                         headers={"Destination": dest + "/big3.bin"}),
         (201, 204))
    lk = (b'<?xml version="1.0" encoding="utf-8"?>'
          b'<D:lockinfo xmlns:D="DAV:"><D:lockscope><D:exclusive/>'
          b'</D:lockscope><D:locktype><D:write/></D:locktype>'
          b'<D:owner>pgo</D:owner></D:lockinfo>')
    got = request("LOCK", base + "/s01.dat", body=lk,
                  headers={"Timeout": "Second-60",
                           "Content-Type": "application/xml"})
    n += 3
    if want("lock", got, (200,)):
        token = got[1].get("lock-token", "")
        want("unlock", request("UNLOCK", base + "/s01.dat",
                               headers={"Lock-Token": token}), (204,))
        n += 1
    for i in range(len(small)):
        request("DELETE", "%s/s%02d.dat" % (base, i))
        n += 1
    want("delete", request("DELETE", base + "/"), (204, 200))
    n += 1
    say("webdav_requests", n)
    say("webdav_bytes", 2 * sum(len(b) for b in big) + len(big[0])
        + 2 * sum(len(b) for b in small))


def rtg_mode():
    """(mode id, width, height, depth) of a 24- or 32-bit card mode."""
    st, rc, out = run("SYS:rtgmodes", step="rtgmodes")
    best = None
    for line in out.splitlines():
        m = re.match(r"rtgmode=([0-9a-fA-F]+) (\d+)x(\d+) depth=(\d+)", line)
        if not m:
            continue
        mid, w, h, d = m.group(1), int(m.group(2)), int(m.group(3)), int(m.group(4))
        if d < 24 or w > 800 or h > 600:
            continue
        key = (w * h, d)
        if best is None or key > best[0]:
            best = (key, (mid, w, h, d))
    return best[1] if best else None


def wait_job(job, steps=100):
    for _ in range(steps):
        got = request("GET", "/jobs/" + job)
        if got[1].get("x-amiga-state") not in ("running",):
            return got
        time.sleep(0.1)
    return None


def console_arm(name, churn, messages, keys):
    """fbchurn in the background, then `messages` binary /console messages
    with keystrokes into the screen every `keys` of them."""
    st, _, out = run(churn, "?detach=1&timeout=0", step="fbchurn_" + name)
    m = re.search(r"job=(\d+)", out)
    if not m:
        fail("fbchurn_" + name, "no_job")
        return
    job = m.group(1)
    time.sleep(2.0)
    got = 0
    try:
        wire = probe.Wire(HOST, PORT, "/console")
        wire.sock.settimeout(60)
        while got < messages:
            op, body = wire.frame()
            if op == 0x8:
                fail("console_" + name, "server_close")
                break
            if op == 0x2:
                got += 1
                if keys and got % keys == 0:
                    probe.type_text(wire, "echo x\n")
        wire.close()
    except (OSError, probe.Fault) as e:
        fail("console_" + name, "wire_%s" % type(e).__name__)
    # /screen.png refuses a private card screen, which fbchurn's is.
    for _ in range(2 if name.startswith("chip") else 0):
        g = request("GET", "/screen.png")
        if want("screen_png_" + name, g, (200,)) and g[2][:8] != b"\x89PNG\r\n\x1a\n":
            fail("screen_png_" + name, "not_png")
    want("input_" + name, request("POST", "/input?type=dir%20ram:"), (200,))
    want("input_" + name, request("POST", "/input?key=return"), (200,))
    want("input_" + name, request("POST", "/input?click=20,20"), (200,))
    want("fbchurn_" + name, request("DELETE", "/jobs/" + job), (200,))
    done = wait_job(job)
    if done is None:
        fail("fbchurn_" + name, "did_not_stop")
    elif "fbchurn_ticks=" not in done[2].decode("utf-8", "replace"):
        fail("fbchurn_" + name, "no_ticks")
    say("console_%s_messages" % name, got)


def console(scale):
    chip = "MODEID=29000 WIDTH=640 HEIGHT=256 DEPTH=4"
    mode = rtg_mode()
    if mode is None:
        fail("rtg", "no_24_or_32_bit_mode")
        return
    mid, w, h, d = mode
    say("rtg_mode", "%s %dx%dx%d" % (mid, w, h, d))
    card = "MODEID=%s WIDTH=%d HEIGHT=%d DEPTH=%d" % (mid, w, h, d)
    n = 120 * scale
    for name, screen in (("rtg", card), ("chip", chip)):
        console_arm(name + "_scroll",
                    "SYS:fbchurn MODE=scroll SECS=900 " + screen, n, 40)
        console_arm(name + "_full",
                    "SYS:fbchurn MODE=full SECS=900 " + screen, n, 40)
    console_arm("rtg_still", "SYS:fbchurn MODE=still SECS=900 " + card, 3, 0)


def shell(scale):
    try:
        wire = probe.Wire(HOST, PORT, "/shell")
    except probe.Fault as e:
        fail("shell", "connect_%s" % e)
        return
    wire.sock.settimeout(30)

    def read_until(token, limit=30.0):
        text = b""
        end = time.time() + limit
        while time.time() < end and token not in text:
            try:
                op, body = wire.frame()
            except OSError:
                break
            if op == 0x8:
                break
            if op in (0x1, 0x2):
                text += body
        return text

    if b">" not in read_until(b">"):
        fail("shell", "no_prompt")
        wire.close()
        return
    lines = 0
    cmds = ["Echo shell%d" % i for i in range(6 * scale)]
    cmds += ["SYS:netstat -s", "CD SYS:", "Echo shelldone"]
    for c in cmds:
        wire.send(0x2, (c + "\n").encode())
        tag = c.split()[-1] if c.startswith("Echo") else ">"
        if tag.encode() not in read_until(tag.encode()):
            fail("shell", "no_answer")
            break
        lines += 1
    wire.close()
    say("shell_commands", lines)


def stop_httpd():
    """Ctrl-C to httpd.  A /shell session leaves a terminal Shell whose
    command is httpd as well, so a 409 names two; the server is the match
    that is not the terminal."""
    got = request("POST", "/signal?task=httpd&sig=c")
    if got[0] == 409:
        cli = [m.group(1) for m in
               re.finditer(r"^match=(\d+) (.*)$", got[2].decode("utf-8", "replace"), re.M)
               if "terminal" not in m.group(2)]
        if len(cli) != 1:
            fail("stop", "matches_%d" % len(cli))
            return
        got = request("POST", "/signal?task=%s&sig=c" % cli[0])
    # httpd can close before its answer is out, so the proof is that it
    # stops answering.
    if got[0] not in (0, 200):
        fail("stop", "status_%s" % got[0])
        return
    for _ in range(60):
        if request("GET", "/api", timeout=3)[0] == 0:
            return
        time.sleep(1)
    fail("stop", "still_answering")


def main(argv):
    global HOST, PORT
    if len(argv) < 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    HOST, PORT = argv[1], int(argv[2])
    vol, scale = "DH0", 1
    i = 3
    while i < len(argv):
        if argv[i] == "--volume":
            vol = argv[i + 1]; i += 2
        elif argv[i] == "--scale":
            scale = int(argv[i + 1]); i += 2
        else:
            print("unknown argument: %s" % argv[i], file=sys.stderr)
            return 2

    if request("GET", "/api", timeout=10)[0] != 200:
        say("result", "INFRA")
        return 2
    t0 = time.time()
    discovery()
    run_endpoint(scale)
    webdav(vol, scale)
    console(scale)
    shell(scale)
    run_endpoint(scale)
    want("tasks", request("GET", "/tasks"), (200,))
    stop_httpd()
    say("load_s", "%.0f" % (time.time() - t0))
    say("failures", len(FAILS))
    say("result", "PASS" if not FAILS else "FAIL")
    return 0 if not FAILS else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
