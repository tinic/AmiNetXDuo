# Host-side remote control for `httpd`

**Use only on an isolated, trusted network.** HTTP sends data in plain text.
Anyone who can reach the port can use the features you enable, including
running commands with `-T`. Restrict the share to an explicit drawer when
you only need to transfer files.

## Start here: `GET /api`

`curl http://<amiga>/api` lists every endpoint this `httpd` serves, one block
of `key=value` lines each: method, path, `enabled=yes|no` and the switch that
enables it, parameters, body, answer, headers, status codes and a `curl`
example. `GET /api.json` is the same list as JSON. Every answer from `httpd`
carries `Link: </api>; rel="service-desc"`, so a client that knows only the
address finds the list from any answer.

Use `tools/amiga` (Python 3, standard library only) on that network:

- `amiga run -- <command>` prints the output while the command runs and
  exits with the command's RC, as `ssh host cmd` does.
- Each command is its own process with `NIL:` input and a timeout. An
  interactive command cannot hold the next command or a session.
- Screenshots, keys, clicks, tasks, signals, files and a flushed reboot use
  the same tool.
- It is faster. `Version bsdsocket.library`, 20 times from a Linux host on
  the same LAN, median and worst in ms:

  | Method | A1200, PiStorm32 + Emu68 | A3000, 68060 + ZZ9000 |
  |---|---|---|
  | ssh (bebbosshd), `ssh host cmd` | 401 / 417 | no ssh server |
  | `/shell` through `tests/tools/hwshell.py` | not measured | 2076 / 2079 |
  | `tools/amiga run` | 57 / 63 | 97 / 107 |
  | `curl` to `POST /run` | 23 / 26 | 61 / 64 |

```sh
export AMIGA_HOST=192.168.1.219          # host[:port], default port 80
tools/amiga run -- Version bsdsocket.library
tools/amiga run -t 600 -- 'Copy DH0:big RAM:'
echo "y" | tools/amiga run -i - -- Ask "Continue?"
tools/amiga run --detach -- 'Wait 30'    # prints job=<id>
tools/amiga jobs 3                       # the job's output so far
tools/amiga kill 3                       # Ctrl-C to it
tools/amiga shot -o screen.png
tools/amiga input click 120 42
tools/amiga input key lamiga+m
tools/amiga input type 'hello world'
tools/amiga info
tools/amiga tasks
tools/amiga signal Wait c
tools/amiga put ./config.txt DH0:config.txt
tools/amiga get DH0:report.txt ./report.txt
tools/amiga reboot --wait
```

Exit status of `amiga run`: the command's RC (0 to 255), 124 when its timeout
ended it, 127 when it did not start, 3 when the machine did not answer, 4
when `httpd` refused the request (the reason is on stderr; a disabled
endpoint names its switch). The last line on stderr is `key=value`; stdout
has only the command's output.

### The endpoints

| Endpoint | Switch | What it does |
|---|---|---|
| `GET /api`, `GET /api.json` | always | The list of endpoints |
| `GET /info` | `-T` or `-C` | Versions, CPU, memory, uptime, interfaces, front screen |
| `GET /screen.png` | `-C` | The front screen as a PNG |
| `POST /input` | `-C` | `type=`, `key=`, `click=x,y`, `button=right` |
| `POST /run` | `-T` | Run one command line; output, `X-Amiga-RC`, `X-Amiga-State` |
| `GET /jobs`, `GET /jobs/<id>` | `-T` | Jobs; one job's output so far |
| `DELETE /jobs/<id>` | `-T` | Ctrl-C to a job, or forget a finished one |
| `GET /tasks` | `-T` | Every task and process, one line each |
| `POST /signal` | `-T` | `task=<name or CLI number>`, `sig=c\|d\|e\|f` |
| `POST /reboot` | `-T` | Flush every volume, answer 202, restart |

`POST /run` parameters: `timeout=<s>` (default 60, 0 to 3600, 0 for none),
`detach=1` (answer 202 with `job=<id>` at once), `stream=1` (send the output
as it is printed, then a last line that starts with byte 0x1E and holds
`rc=<n> state=<s>`), `dir=<path>` (the current directory), `cmd=<line>` (the
command line; the body is then the command's input). Without `cmd=` the
body is the command line and the input is `NIL:`. `X-Amiga-State` is
`running`, `done`, `timeout` or `failed`; `failed` is an RC of 10 or more, or
a command that did not start. Up to 4 commands run at once; a fifth gets 503
with `Retry-After`. The last 8 finished jobs are kept for 10 minutes.

Errors from these endpoints are `key=value` too: `error=<reason>`.

```sh
curl -s http://amiga/api
curl -s --data-binary 'Version' -D - http://amiga/run
curl -s -X POST 'http://amiga/run?stream=1&timeout=10' --data-binary 'Dir RAM:'
curl -s -o screen.png http://amiga/screen.png
curl -s -X POST 'http://amiga/input?click=100,50'
curl -s -X POST 'http://amiga/signal?task=Wait&sig=c'
curl -s -X POST http://amiga/reboot
```

## The Node.js adapter for `/shell` and `/console`

`tools/web/remote-control.mjs` wraps the existing `/shell`, WebDAV and
`/console` interfaces in one machine-readable command. It runs on the host;
there is no new Amiga-side command or server endpoint. Node.js 26 is tested. For
screenshots and graphical input, install the existing web-build dependencies
with `npm ci --prefix tools/web`; Shell and file transfers need only Node.js.
The root `GET /` page includes a short HTML comment advertising the endpoints
that were enabled when `httpd` started.

Set the address once, then call it from scripts or an AI tool runner:

```sh
export ANXD_URL=http://amiga.local:8080
node tools/web/remote-control.mjs run 'Version'
node tools/web/remote-control.mjs --session 0 run 'Version'
node tools/web/remote-control.mjs --timeout 60 run 'ShowNetStatus EVENTS'
node tools/web/remote-control.mjs get /DH0/report.txt ./report.txt
node tools/web/remote-control.mjs put ./config.txt /DH0/config.txt
node tools/web/remote-control.mjs screenshot ./workbench.png
node tools/web/remote-control.mjs click 120 42 ./after-click.png
node tools/web/remote-control.mjs key Enter ./after-enter.png
```

Successful calls write one JSON object to stdout and exit with status 0.
Adapter errors, including a failed HTTP request, write `{"error":"..."}` to
stderr and exit with status 2; stdout is empty. For example, a missing download
produces `{"error":"GET /DH0/report.txt: HTTP 404"}` on stderr. Automation
must capture the appropriate stream and check the process status before using
any existing local file. A failed HTTP GET leaves that file unchanged; a
transfer interrupted while writing it can leave a partial file.

`run` returns `exitCode`,
`output` and `durationMs`; its process exit status is 1 when the Amiga command
returned nonzero, 2 on a transport or adapter error. `output` is the Shell's
terminal stream, not separated stdout/stderr. The adapter removes ordinary
echoes of the command and its completion probe, but interactive programs and
control sequences can still appear. It uses a random completion marker and
captures `$RC` immediately after the command, with a configurable timeout and
1 MiB output limit (`--max-output BYTES`). A timeout interrupts and closes the
Shell session; it does not prove that a spawned background task stopped.

`/shell` is slot 0, and `/shell?session=1` is an independent Shell. The host
tool defaults to slot 1 so it does not collide with a browser on slot 0; use
`--session 0` to select the browser's slot. Each slot has one socket owner.
After a socket disconnects, a still-running Shell (including current directory
and Shell variables) remains available for reconnection for five minutes,
then expires.
It does not survive an `httpd` restart or machine reboot. Buffered output is
bounded and bytes already taken by a lost socket may not be replayed. `take=1`
can displace a live socket only in the selected slot; it does not grant access
control or create another slot.

`get` and `put` use HTTP paths such as `/DH0/file`, not AmigaDOS paths such as
`DH0:file`. `put` overwrites the remote file and `get` overwrites the local
file. Neither makes backups. `screenshot` saves a native-pixel PNG decoded by
the same tested code as the browser console. `click` and `key` act on that
console and save a PNG after the action. Click coordinates are native screen
pixels; `key` names a physical key in `src/tools/web/client/console/rawkey.ts`
(for example `Enter`, `F1`, `ArrowLeft`). The screenshot does not include the
hardware pointer sprite. A changed frontmost screen causes a new geometry
before capture.

Each Shell slot and the console have one owner. If a browser already holds the
selected slot or console, the adapter fails rather than taking it away. This tool does not add access
control: `httpd` remains wide open to anything that can reach its port.

Run the host-side protocol tests with:

```sh
node --test tools/web/remote-control.test.mjs
```
