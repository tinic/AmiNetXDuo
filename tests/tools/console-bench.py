#!/usr/bin/env python3
"""Time httpd's /console from the far end, without decoding a pixel.

    tests/tools/console-bench.py HOST PORT [--seconds N] [--warmup N]
                                 [--path /console]

console-probe.py decodes every frame in Python, and on a screen that changes
everywhere that decode is slower than the server: the probe's own socket
buffer fills and the number measured is the probe.  This one reads the
WebSocket framing and nothing more, so the server is the slowest thing on the
connection.

What it reports, key=value, over the window that starts --warmup seconds in
(the first frame of a session is a full screen and is not what is being
timed):

  msgs, msg_bytes, msgs_per_s, bytes_per_s   what crossed the wire
  screens, screens_per_s, bytes_per_screen   from the guest's own `fbstat`
                                             word (f= screens, b= bytes); a
                                             band is a message and not a
                                             screen, so these come from the
                                             guest and not from counting
  busy_pct                                   the guest's bt= busy ticks
                                             against the same window
  fbstat_words                               how many the window had; under
                                             two the guest columns are n/a

The guest sends `fbstat` every 32 messages, so a still screen, which sends
two messages a second, needs a long window to have two of them.

Exit code 0 when a session ran, 2 when nothing answered.

SPDX-License-Identifier: MIT
"""

import importlib.util
import os
import sys
import time

HERE = os.path.dirname(os.path.abspath(__file__))


def load_probe():
    spec = importlib.util.spec_from_file_location(
        "console_probe", os.path.join(HERE, "console-probe.py"))
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def say(k, v):
    print("%s=%s" % (k, v))
    sys.stdout.flush()


def main(argv):
    if len(argv) < 3:
        print(__doc__.strip(), file=sys.stderr)
        return 2
    host, port = argv[1], int(argv[2])
    seconds, warmup, path = 20.0, 3.0, "/console"
    i = 3
    while i < len(argv):
        if argv[i] == "--seconds":
            seconds = float(argv[i + 1]); i += 2
        elif argv[i] == "--warmup":
            warmup = float(argv[i + 1]); i += 2
        elif argv[i] == "--path":
            path = argv[i + 1]; i += 2
        else:
            print("unknown argument: %s" % argv[i], file=sys.stderr)
            return 2

    probe = load_probe()
    try:
        wire = probe.Wire(host, port, path)
    except probe.Fault as e:
        say("error", e)
        say("RESULT", "INFRA")
        return 2

    started = time.time()
    t0 = started + warmup
    end = t0 + seconds
    msgs = 0
    msg_bytes = 0
    stats = []          # (time, {tag: int}) for every fbstat in the window
    wire.sock.settimeout(1.0)

    while True:
        now = time.time()
        if now >= end:
            break
        try:
            op, body = wire.frame()
        except OSError:
            continue
        except probe.Fault as e:
            say("error", e)
            break
        now = time.time()
        if op == 0x8:
            say("server_close", body[2:].decode("iso-8859-1", "replace"))
            break
        if op == 0x1:
            text = body.decode("iso-8859-1", "replace")
            if text.startswith("fbstat") and now >= t0:
                _, nums = probe.fbstat_fields(text[6:])
                stats.append((now, nums))
            continue
        if op == 0x2 and now >= t0:
            msgs += 1
            msg_bytes += len(body)

    wire.close()
    window = max(time.time() - t0, 1e-6)
    say("window_s", "%.2f" % window)
    say("msgs", msgs)
    say("msg_bytes", msg_bytes)
    say("msgs_per_s", "%.2f" % (msgs / window))
    say("bytes_per_s", "%.0f" % (msg_bytes / window))
    say("fbstat_words", len(stats))
    if len(stats) >= 2:
        (ta, a), (tb, b) = stats[0], stats[-1]
        dt = tb - ta
        df = b.get("f", 0) - a.get("f", 0)
        db = b.get("b", 0) - a.get("b", 0)
        dbt = b.get("bt", 0) - a.get("bt", 0)
        say("screens", df)
        say("screens_per_s", "%.2f" % (df / dt) if dt > 0 else "n/a")
        say("bytes_per_screen", "%.0f" % (db / df) if df > 0 else "n/a")
        say("busy_pct", "%.1f" % (100.0 * dbt / 50.0 / dt) if dt > 0 else "n/a")
        # Every other counter the guest sent, as its change over the window:
        # a build with extra counters is read without this file changing.
        for tag in sorted(b):
            if tag not in ("f", "b", "bt") and tag in a:
                say("delta_" + tag, (b[tag] - a[tag]) & 0xFFFFFFFF)
    else:
        for k in ("screens", "screens_per_s", "bytes_per_screen", "busy_pct"):
            say(k, "n/a")
    say("RESULT", "PASS")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
