# Changelog

User-visible changes, newest first. Record features, fixes and compatibility
changes here; work items, test results and implementation details belong in
issues and the git log. Add entries under `Unreleased`; published sections
are history.

## Unreleased

- A locked update settings file no longer stops installation. The installer
  warns if it cannot save the choice and preserves other settings. NetPrefs
  lets Check Now run without writing unchanged preferences (#537).

## 1.0.0

- The Full, Minimal and Micro socket libraries take less space on disk with
  AmigaPorts 16.2-rc28. The SSH and SCP clients keep their Amiga pipe handling
  with the new runtime. The Fat build uses a new profile for this compiler.

- The CPU profiler is now Geiger, the same profiler in its own repository
  (https://github.com/tinic/geiger). The archive has `Developer/Geiger/`
  in place of `Developer/Profile/`: `Profile` is now `Geiger`, and
  `profspin` is now `geigerspin`. The new `geigerchain` self-test checks
  call stacks. The drawer includes the manual and license. Geiger can record call
  stacks (`CALLS=`, `CALLSCAN=`), attach to a running program (`ATTACH=`)
  or sample the whole machine (`SYSTEM`, `SECONDS=`). Its profile file has
  a new version: read it with Geiger's `geiger-report`. The old
  `profreport.py` is no longer in the archive.

- The nightly pre-release now updates as soon as CI passes on `main`. The daily timer stays as a fallback; GitHub started it 10 to 13 hours late.

- httpd in the fat flavour is now built with profile-guided optimisation,
  as bsdsocket.library already is. On an A1200 with a PiStorm32 (Emu68) and
  an 800x600 truecolour Workbench, the console sends 23.0 full-screen
  changes a second instead of 21.6, and each one takes 28.8 ms of CPU
  instead of 31.6 ms. A keystroke comes back in 21.2 ms instead of 22.2 ms.
  WebDAV and `/run` are the same as before. The other flavours do not
  change.

- httpd -C: the console is about four times faster when the screen changes.
  On an A1200 with a PiStorm32 (Emu68) and an 800x600 truecolour Workbench,
  a full-screen change goes from 4.3 to 20 frames a second, and a scrolling
  Shell from 4.3 to 18. The server now does the next band of a frame at once,
  without a 20 ms wait between bands. The console still takes at most 75% of
  the machine. The wire format does not change.
- httpd -C: the console can no longer stop all windows on a graphics-card
  screen. When the console could not read the screen after it locked it, it
  did not release the layer lock.

- httpd lists its addresses for scripts at `/api` and `/api.json`. Every
  answer names it in a `Link` header.
- httpd -T: `POST /run` runs one command line and answers with its output,
  its RC and its state. `?stream=1` sends the output as it is printed.
  `?detach=1`, `/jobs` and `DELETE /jobs/<id>` run it in the background. The
  command gets `NIL:` for input and a timeout, 60 s by default.
- httpd -T: `/tasks` lists every task, `/signal` sends Ctrl-C to one, and
  `/reboot` writes every volume out and restarts.
- httpd -C: `/screen.png` is the front screen as a PNG. `/input` types text,
  presses keys and clicks the mouse.
- httpd -T or -C: `/info` gives versions, CPU, memory, uptime, interfaces and
  the screen size.
- `tools/amiga` in the source tree uses these from a host shell.

- iperf no longer reports a short transfer as about 100 minutes at a few
  Kbit/s. This occurred on an A3000 with a 68060 at 100 MHz. timer.device
  can give an E-Clock value that is a little smaller than the value before
  it, and the stack counted this as one full turn of the clock. The stack
  clock, the network timers, TLS timeouts and traceroute now ignore such a
  step.

- The fat stack is built with profile-guided optimisation. The profile is
  trained in an emulator. A1200 with PiStorm32 and Emu68, before and after:

  | | before | after |
  |---|---|---|
  | HTTPS download, 64 MB | 29.48 s | 27.22 s |
  | UDP send | 518.6 Mbit/s | 687 Mbit/s |
  | 8 uploads in 1 KB writes | 65.0 Mbit/s | 81.6 Mbit/s |
  | Loopback | 533.5 Mbit/s | 563.1 Mbit/s |
  | Download | 919.8 Mbit/s | 925.2 Mbit/s |
  | CPU per MB downloaded | 7.51 ms | 6.87 ms |
  | Upload | 899.4 Mbit/s | 899.6 Mbit/s |

- The fat files are larger: bsdsocket.library 481,448 -> 589,708 bytes,
  tls.library 228,360 -> 262,688, anxnet.device 67,816 -> 69,256,
  anxgenet.device 37,852 -> 52,124. The full, minimal and micro stacks do
  not change.

- The web console shows full-screen games and 3D programs on a graphics
  card, for example Unreal with ogles2.library on a PiStorm.

- The update check tells the mirror the installed version and the kind of
  stack, so the mirror can count which versions are in use. fetch sends
  its version instead of 1.0.

## 1.0.0-rc7

- NetPrefs Check now shows the update it found instead of saying that
  UpdateAmiNetXDuo could not be run. Starting and stopping an interface from
  NetPrefs no longer leaves files open.

## 1.0.0-rc6

- The Installer no longer computes checksums on the Amiga. On a 68000 an
  installation takes about as long as with rc4 again.

## 1.0.0-rc5

- AmiNetXDuo updates itself. Once a day at boot, UpdateAmiNetXDuo looks for
  a newer version and offers it with Install, Skip this version and Later.
  It installs the same kind of stack to the same places, and replaces only
  the files the Installer put there that nobody changed since.
- Every update is signed and every file is checked before anything changes.
  A power cut during an update is safe, and an update after which the
  network does not come up is taken back on the third boot.
- The Installer asks whether to check for updates at boot, and the new
  NetPrefs Updates page switches the check and chooses releases or
  pre-releases. A machine installed before this version needs the Installer
  run once before it can update.
- SyncReboot writes every volume's buffers to disk before it restarts the
  machine, so it is safe to use right after files are written.

## 1.0.0-rc4

- A PPP or SLIP interface without GATEWAY gets its default route through the
  other end, and a PPP interface without ADDRESS takes over the default route
  once the link agrees an address, as Roadshow's ppp_dialer does.
- A new address agreed while a PPP link stays online is picked up.
- AddNetInterface waits for a PPP link's address within TIMEOUT on every path
  and returns 5 if none arrives; CheckNetConfig no longer warns about a PPP
  or PLIP file without ADDRESS.
- ppp.device works: a numeric IPTYPE sets the packet type IPv4 travels as
  (ppp.device needs IPTYPE=33), and a point-to-point interface without
  ADDRESS takes the address the link agrees once it is up.
- The AmiTCP keyword INTERFACE in an interface file is accepted without a
  warning, and CheckNetConfig accepts a /32 SLIP file whose GATEWAY is the
  other end.
- CreateAmiNetXDuoStatusReport also lists the running tasks and the open
  connections, so one report shows what a stalled program waits on.
- CreateAmiNetXDuoStatusReport shows, for each waiting program, the calls it
  is waiting in, the programs using the network, and who holds the stack.
- Programs no longer hang opening bsdsocket.library when TCP: cannot be
  published.
- NetEnv also publishes each interface's hardware address, SANA-II driver,
  unit and driver version.
- A PCMCIA card's reset wait no longer ends early when the claim is
  interrupted while the delay clock is measured.
- A SLIP or PPP interface whose file names the other end as GATEWAY, with no
  DESTINATION, gets its default route through it, as AmiTCP and Roadshow files
  expect.
- AddNetInterface no longer races WirelessManager for the card when both
  start at boot, so the Wi-Fi network comes up every time.
- Offline takes a prism2.device card offline and stops its
  interrupts, as programs started by WHDLoad need.
- Offline also takes the card offline when its interface is set DOWN,
  so the card stops interrupting.
- Programs at normal priority, such as audio players, keep running
  without dropouts during a sustained download.
- AddNetInterface waits for a Wi-Fi card such as prism2.device to join
  its network before it attaches the interface, so the network starts at
  boot without WaitForLink; the wait shares the command's TIMEOUT.
- An interface whose card answers "out of service" when it is first
  opened comes back by itself once the card goes online, instead of
  staying down until the next boot.
- sntp takes the time zone from ENV:TZONE when it is set, including
  daylight saving, so the clock is no longer an hour out in summer;
  without it, Locale is used as before.
- WaitSelect() no longer reports a TCP socket readable while only data that
  arrived out of order is queued, so a blocking recv() after it no longer
  waits forever when the sender is gone.
- NetPrefs edits point-to-point interfaces: a Point-to-point checkbox and
  Peer fields for DESTINATION and DESTINATION6.
- AddNetRoute DESTINATION=<prefix> GATEWAY=<peer> routes an IPv6 prefix
  through a point-to-point link, for split VPN routes; DeleteNetRoute
  DESTINATION=<prefix> removes it.
- Point-to-point interfaces carry IPv6: ADDRESS6 and DESTINATION6 in the
  interface file, ConfigureNetInterface DESTINATION6=, and AddNetRoute
  DEFAULTGATEWAY <peer> for an IPv6 default route through the link.
- IPv6 programs built with the AmigaPorts GCC headers, where AF_INET6 is 23
  and struct sockaddr_in6 has no length byte, work.
- Up to four IPv6 default routes are kept, one per interface, so a VPN
  default fits beside routes learned on Ethernet and Wi-Fi.
- DeleteNetRoute DST=:: removes only a default route that was added by
  hand, never one learned from a router.
- Point-to-point interfaces: POINTTOPOINT and DESTINATION in an interface
  file, for drivers such as the OpenVPN client's vpn.device (IPv4).
- An address with a 255.255.255.254 or 255.255.255.255 netmask is no
  longer treated as a broadcast address, so TCP and ping to it work.
- DeleteNetRoute DST=0.0.0.0 removes the default route, as on AmiTCP.
- A network driver that refuses one kind of read, such as ARP or IPv6 on a
  point-to-point device, no longer keeps the stack's receive task busy
  asking for it again.
- Uploads through an NE2000-compatible card, a 3Com 3C589 or an A2065 copy
  each frame in longwords on the card's word boundary, which speeds up
  uploads on a 68020 to 68060; an A3000 with an X-Surf 100 sends 3% faster.
- TCP uploads build each segment's headers with word and longword stores.
- Receiving TCP reads the header fields it merges and the IPv6 checksum
  fields in words and longwords instead of one byte at a time.
## 1.0.0-rc3

- A WaitSelect() with a timeout times out again when its timer fires just
  as the call starts; it waited for the next packet or Ctrl-C before, and a
  queued name lookup could wait until Ctrl-C.
- NetShutdown no longer hangs when the last program closes
  bsdsocket.library while an ARexx KILL is being handled.
- A network driver that asks for a pause after it opens gets it; the stack
  skipped the pause before.
- A network driver that waits while an interface goes online or offline no
  longer stops NetMeter, ShowNetStatus, NetShutdown or programs opening
  bsdsocket.library until it returns.
- A DHCP offer or acknowledgement with unknown options no longer makes the
  DHCP client read past the received message.
- tls.library checks the length of every field in a server's ServerHello
  before reading it.
- A program waiting in recv() or accept() no longer holds up every other
  program once fifteen are waiting, so IBrowse can stop its connections and
  NetShutdown finishes.
- A program waiting for a free place in the stack stops on Ctrl-C.
- A network task that another program removes while it waits in the stack
  is no longer signalled afterwards, which could corrupt memory after
  IBrowse ignored its unfinished subtasks.
- A program removed while it waits in recv() no longer has a later packet
  written into its freed memory.
- WaitSelect() interrupted by Ctrl-C while the stack is busy returns EINTR
  instead of ENETDOWN.
- A program waiting in connect(), send(), a receive with a timeout or a DNS
  lookup no longer holds up other programs, and stops on Ctrl-C.
- A program removed while it waits in WaitSelect() with a timeout is no
  longer signalled by its timer afterwards.
- Replies from a host whose address ends in .0 or .255 on another network
  are accepted, so DA-Player gets CD titles from gnudb.gnudb.org.
- After a switch from the drawer installation to the system one, the tools no
  longer read interface files from the old drawer.
- A TCP connection whose IPv6 address expires or is withdrawn by the router
  no longer stops the network when a tail loss probe fires.
- A resent block that spans the 32-bit sequence number wrap is sent in full
  instead of waiting for another retransmission timeout.
- A blocking connect() returns as soon as the handshake completes instead of
  330 to 380 ms later.
- A listening socket holds new connections in the SYN cache once its backlog
  is full instead of refusing them, so a busy httpd no longer drops connects.
- WiFiPi no longer writes through a NULL pointer on a chip without an SDIO
  core, and BeginInterfaceConfig no longer crashes when no stack is running.
- Optional NetEnv commodity publishes current IPv4 and IPv6 addresses and
  default routes in ENV: for desktop tools such as NewMeter. It writes only
  changed configuration, removes stale values, and exports no traffic counters.

- A slow network driver such as plipbox is given only as many queued writes
  as it completes in about 20 ms, which cuts lost pings and latency during
  transfers; plipbox uploads no longer resend about one segment in ten.
- plipbox keeps a TCP receive window that fits its receive memory on paths
  with a round trip up to 95 ms.
- TCP holds new data while a network driver's write queue is half full
  instead of overflowing it, which ends multi-minute upload stalls over
  Pi Wi-Fi and other links slower than the CPU.
- After a retransmission timeout, a resent segment that is lost again is
  resent at once instead of after another timeout.
- TCP uploads hand the network driver blocks of up to 16 segments, which
  cuts the CPU cost per packet (all profiles except micro).
- Socket calls check for Ctrl-C by reading the task's received signals
  instead of calling SetSignal(0,0), which removes a Disable() per call.
- Sending on a socket makes no Exec call when the caller's event signal is
  already pending.
- anxgenet.device takes a block of up to 16 segments in one write (all
  profiles except micro).
- The TCP send buffer grows by itself on gigabit links with a long round
  trip; an explicit SO_SNDBUF keeps a fixed size.
- The TCP receive window grows by itself on fast links with a long round
  trip; an explicit SO_RCVBUF or TCPWANWINDOW keeps a fixed size.
- New TCP connections on a gigabit interface with a large packet pool
  start with a 10-segment window (RFC 6928).
- A TCP retransmission that is lost again is resent once later data is
  acknowledged, without waiting for the retransmission timeout.
- SACK loss recovery sends no more than the link carries, and a TCP upload
  over a lossy path completes.
- Frames leave in order when the driver's send queue is busy.
- NetShutdown removes bsdsocket.library and usergroup.library from memory
  once no program has them open.
- usergroup.library flushes the CPU caches after copying its jump table; an
  ixemul program no longer crashes with 80000004 on a 68040 or 68060.
- httpd listens on IPv4 when the IPv6 listener is refused.
- httpd -C starts without a readable front screen and checks the screen
  again when the console page opens.
- Installer writes WirelessManager lines live when only a commented-out
  line or NetWireless mentions WirelessManager.
- Installer leaves NetSwitch, NetMeter, NetPrefs, NetWirelessPrefs and
  NetWireless without a fixed icon position.
- NetSwitch has a Synchronize time checkbox that sets the clock by SNTP
  when an interface goes online.
- NetSwitch shows why a time synchronisation failed.
- sntp and httpd use the time zone that Locale shows when Locale prefs were
  never saved.
- TCP uploads keep up to 1024 segments in flight on a large packet pool, which
  doubles upload speed over long round trips.
- `TCPWANWINDOW` takes effect on gigabit interfaces too.
- TCP uploads no longer drop a burst of segments when the stack hears an
  ARP request from another host.
- WiFiPi no longer overwrites low memory when a multicast join runs out of
  memory, and handles multicast ranges wider than one request.
- Updated NetX Duo with upstream protocol and TLS fixes.
- TCP connections survive temporary loss of their local IPv6 address and
  can resume when that address is restored.

## 1.0.0-rc2

- The installer needs 2 MB of memory; the stacks still run in 1 MB.
- The trust store is Mozilla's root set of 20 October 2026, which drops the
  eMudhra emSign roots after their CA keys were found to be computable.
- IPv6 socket addresses use the BSD length/family prefix, as IPv4 does, and
  `sockaddr_storage` has `ss_family`. `AF_INET6` is 28, as in AROS.
- getaddrinfo() puts an IPv6 answer the Amiga has no route to after a
  usable IPv4 one (RFC 6724).
- getaddrinfo() accepts `AI_ADDRCONFIG` (0x0400, `<aminetxduo/addrinfo.h>`).
- anxnet.device sets up the X-Surf ISA bridge with interrupts off, so an
  IDE interrupt no longer disturbs the shared $7E register.
- CreateAmiNetXDuoStatusReport ADDRESSES records the server identifier bytes
  of the last DHCP request, and reports the running stack build and profile.
- anxnet.device drives the Ameristar A2065 (Zorro II 1053/1).
- anxnet.device works on a real A2065-class board: the LANCE gets its
  memory at $8000 and frame data in 68000 byte order.
- The archive's Installer is Commodore Installer 43.3 again, as in beta8.
- Installer sets up WirelessManager for a PC Card Wi-Fi with prism2.device.
- Installer no longer starts a WirelessManager older than 1.5; it installs
  1.5 beside the older copy and starts that one.
- A Wi-Fi interface obtains a DHCP lease within about 9 seconds of the
  card joining the network.
- Taking a prism2.device interface offline and online again while
  WirelessManager runs no longer stops the machine.
- `CONFIGURE6=OFF` is honoured for an interface added to a running stack.
- `anxnet.device` and CheckNetDevice leave an 802.11 PC Card alone.
- NetPrefs no longer asks for volume PROGDIR: in a drawer installation.
- NetPrefs has DNS 1 and DNS 2 fields for a fixed address.
- NetPrefs At boot switches a Wi-Fi interface's WirelessManager start with
  its AddNetInterface line.
- NetPrefs edits `KEYWORD value` lines in place, so no stale gateway
  remains after a change to DHCP.
- NetPrefs New refuses the name of an existing interface.
- `anxwifipi.device` uses Emu68's mailbox.resource when present.
- Removing the Pi Wi-Fi interface and flushing memory no longer resets the
  machine.
- The stack's timer tick holds Forbid() for one tick at a time, which
  shortens pauses for other tasks under load.
- The stack's timer tick runs at priority 19, one below input.device.
- CreateAmiNetXDuoStatusReport lists DHCP client counters and the last
  discarded reply's cause.
- A DHCP client with no answer to its request starts again with a
  discover after five requests.
- CreateAmiNetXDuoStatusReport lists the offered address, server identifier,
  transaction ID, last send status and restart count for DHCP.
- CreateAmiNetXDuoStatusReport lists the tick service cost, longest
  Forbid(), budget overruns, deferred ticks and timer wheel lag.

## 1.0.0-rc1

- Updating from 1.0.0-beta8 removes the icons beta8 left in C:, keeping
  a copy of C:.info that uninstalling restores.
- New NetSwitch takes network interfaces online and offline from
  Workbench.
- WatchTasks keeps selection on the same task as the live list reorders
  and asks for confirmation before sending Ctrl-C.
- New ShowTasks and WatchTasks commands list Exec tasks and DOS
  processes, and show live CPU and memory use per task in a Shell.
- With QUIET, AddNetInterface, AddNetRoute, DeleteNetRoute,
  ConfigureNetInterface and RemoveNetInterface print nothing and return
  5 on any failure, as in Roadshow.
- arp uses the AmigaDOS Command Reference template: SET host mac with
  TEMP, DELETE, ALL or -a, and FILE; host names are resolved. The
  arp <address> SET <mac> form is removed.
- ping accepts -v, which shows ICMP errors, and DONTROUTE; traceroute
  takes the packet size without its keyword.
- AddNetInterface waits 60 seconds by default and starts from an
  interface's Workbench icon, honouring its QUIET, TIMEOUT and PRI
  tool types.
- ConfigureNetInterface accepts every AmigaDOS Command Reference keyword.
  ALIASADDR and DELETEADDR add and remove additional IPv4 addresses;
  ADDRESS=DHCP and CONFIGURE=AUTO are accepted; a failed ONLINE
  returns 5.
- ssh converts between UTF-8 and the system character set in console
  windows, through codesets.library when installed and ISO-8859-1
  otherwise. Server window titles set the console title. CHARSET selects
  another local character set.
- Installer includes codesets.library 6.22 and installs it on Workbench
  3.0 or newer when no newer copy is installed.
- httpd uses UTF-8 for WebDAV names, the browser Shell, plain-text
  replies and the clipboard, converting to the system character set.
  Non-ASCII file names list and open correctly in WebDAV clients.
- CheckNetDevice reports the card in the A600/A1200 PCMCIA slot, its
  identification and matching driver, or "No card".
- The archive's Installer is a modified Installer 2.17 that needs less
  memory than Installer 43.3, and rejects over-long SCRIPT, APPNAME and
  LOGFILE arguments with an error.
- Installer detects ROM and registered network drivers, including
  uaenet.device and Amithlon drivers, without requiring a DEVS: file.
- Installation supports a 68000 A500 with Kickstart/Workbench 2.04 and
  512 KB chip plus 512 KB trapdoor RAM.
- Installer defaults to micro with up to 2 MB RAM, minimal below 8 MB,
  and full from 8 MB. PiStorm defaults to the new fat profile (-O2, 68020+).
  Intermediate and Expert can override the recommendation.
- Micro and machines with at most 4 MB RAM default to manual networking.
  Intermediate and Expert can enable automatic startup.
- Installer always installs the supplied network drivers. Micro uses
  smaller drivers supporting one hardware unit. All library profiles use
  32 KiB less runtime RAM.
- Installer includes the Xircom PCMCIA driver and pccard.library with
  their manuals, licences and source. Existing installed copies are kept.
- Installer detects Pi 4 and CM4 Wi-Fi, PCMCIA cards already in use, and
  branded NE2000 PCMCIA cards such as the DFE-670TXD at Novice level.
- Installer uses Emu68's genet.device on versions before 1.1 alpha.1 and
  reports when no usable network device is available.
- Installer preserves replaced libraries, commands and configuration in
  the AmiNetXDuo drawer's Backup. New Uninstall-AmiNetXDuo removes the
  installation and restores those files.
- Installer offers migration from another stack at Novice level. Updates
  over AmiNetXDuo keep its configuration and no longer ask to replace its
  own bsdsocket.library.
- Installer defaults the hostname to amiga- plus the card's last three
  address octets, enables clock setting from pool.ntp.org, and enables
  .local names on a 68020 or newer. Drawer location, boot startup, HTTP
  port and time-server settings are Expert options.
- Installer starts networking in the background and reports its status
  on the final page. Starting Wi-Fi beside another interface does not
  hold up boot.
- Pi Wi-Fi installation includes WirelessManager 1.5, firmware and
  licences, asks for the network and passphrase, and configures startup.
  An existing WirelessManager in C: is also started at boot.
- New NetWireless commodity shows Wi-Fi state and signal through an
  AppIcon, Tools menu item and ENV:WiFi. NetWirelessPrefs lists available
  networks, joins through WirelessManager, and reorders or removes saved
  networks. Shell commands include LIST, STATUS and JOIN. Both install
  with Workbench icons in SYS:Tools/Commodities and SYS:Prefs,
  respectively, or in the chosen drawer, and find configured
  prism2.device cards automatically.
- GetNetStatus returns 10 when another stack's bsdsocket.library is in
  memory, even when that stack has no port.
- Nightly pre-releases provide the latest tested build between numbered
  releases.
- X-Surf 100 with anxnet.device supports LINKSPEED=10; AUTO remains the
  default. The guide covers switch PAUSE settings and TCP receive windows.
- httpd's file browser accepts Return in the New drawer and Rename dialogs.
- NetMeter started from a Shell shows a full-window display with rates,
  peaks, averages, totals, errors and a history graph per interface;
  started from Workbench or with redirected output it opens its window.
- NetMeter starts from SYS:WBStartup without a "not responding" requester.
  Existing WBStartup icons need DONOTWAIT added in their Information window.

## 1.0.0-beta8

- An IPv6-only interface added with AddNetInterface starts DHCPv6: an explicit
  request, or a router advertisement asking for an address. It previously
  stayed at its link-local address without sending a request.

- Bundled NetX Duo and ThreadX include the full 6.5.2.202603 upstream
  releases.

- NetMeter survives a Workbench screen mode change when
  screennotify.library is installed: it closes its window for the change
  and reopens in the same place.

- The browser console shares the clipboard: a paste in the browser goes
  onto the Amiga's clipboard and is pasted into the active window
  (Right-Amiga V); text copied on the Amiga is offered in the console's top
  bar with a Copy button.
- The browser console sends a held right Shift, Alt or Amiga key as the
  right-side qualifier on every key.  Right-Amiga C arrived as Left-Amiga C.

- NetMeter remembers where it was: Project > Snapshot writes the window's
  position and size into its icon as the LEFT, TOP, WIDTH and HEIGHT
  ToolTypes, read at start; from a Shell they are also arguments.

- NetMeter: a small, resizable Workbench window with each interface's
  addresses and its receive and send rates as bars.  Hover a name for its
  definition file and device, a bar for the totals; click an address to
  copy it.  Drawn in the screen's font, proportional or not.  Installed in
  SYS:Utilities by a system installation.
- The stack counts the bytes each interface receives and sends (64-bit),
  read through the new NETSTATUS_IFBYTES selector.

- NetPrefs: the interface's state is plain text beside one action button,
  Go online or Go offline, instead of a framed box that read as a button.

- NetPrefs: the interface list keeps the chosen definition highlighted, and
  loading a definition no longer flashes through every settings page (OS 3).

- IPv6 to off-link hosts works again after an interface is removed and
  added back: the new address could be sent from another interface's
  link-local address, which routers drop (`ping www.google.com` timed out).

- D-Link DL10019/DL10022 PC Cards (DFE-670TXD and others): the station
  address from the chip, its 32 KB of buffer memory (18 receive frames
  instead of 8), full duplex set from the PHY's link, the real link speed,
  and a 10 Mbit/s link by default: a 100 Mbit/s burst overruns the card
  faster than the Amiga reads it.  A1200 (PiStorm), DFE-670TXD: AmiSpeedTest
  6.1 -> 9.4 Mbit/s down; up 9.1 (was 16-33 at 100 Mbit/s).
- X-Surf, X-Surf 100, X-Surf 500, Ariadne II, Hydra, LANRover and NE2000
  PC Cards claim a shared interrupt only when they raised it.
- 3Com EtherLink III PC Cards (3C589, 3CCFE556, 3CXE556) claim an interrupt
  only for an enabled cause.
- Every network command's messages rewritten short: about 790 messages in
  40 commands, the config-file warnings, httpd's error pages and the
  /console refusal reasons.  Explanations and next-step hints after a
  message are gone; CheckNetDevice reports one line per finding;
  GetNetStatus prints KEYWORD yes/no without a description column.
- Online attaches an interface defined in DEVS:NetInterfaces that the
  running stack does not have yet, instead of refusing it; ShowNetStatus
  reports such an interface as "not attached", not "offline".
- /console forwards the mouse wheel on AmigaOS 3.2 and later.
- /console on a ZZ9000: an idle screen costs a fraction of the CPU it did,
  and keystrokes show within 20 ms instead of up to half a second.
- A long path (round trip at or above TCPGROWRTT) is offered the full TCP
  receive window on a card with little receive memory, such as a 3C589 or
  an X-Surf 100 without flow control, instead of what the card holds.  If
  the card overruns while such a connection runs, that interface falls back
  to the card's size until it is next attached.  TCPWANWINDOW still sets
  the window outright.
- A connection that has taken no data for two seconds (an open shell, a
  page held open) no longer takes a share of the card's receive memory, so
  it no longer halves the window of a download beside it.
- Shorter messages from ConfigureNetInterface, ShowNetStatus and the other
  network commands.
- Connections receiving at once through one card share its memory: each
  is offered its part of the window the card holds, not all of it, and
  gets the rest back within a second of the others ending.
- The httpd /console uses the ZZ9000 console encoder only when it reports
  service version 2; otherwise the host encodes the screen.
- A received IPv4 frame shorter than its 20-byte header is dropped before
  its length field is read; a 1-byte frame could read past its buffer.
- SANA-II extension (anxs2ext.h): version 3 only, with a fixed 24-byte
  record; a driver ignores a v1/v2 record and a second record in the same
  taglist.  TxFlags is called only when a transmit feature was accepted.
- anxzz9000.device finds the asynchronous send of the current ZZ9000
  firmware (status at 0x68) and takes its receive window from the firmware
  (0x6C, 32 frames when absent).  A3000, 68060/50: 22.1 Mbit/s receive,
  13.0 Mbit/s send.  The firmware completes a TCP/UDP checksum only for a
  frame whose opener negotiated checksum offload.
- The X-Surf 100 (and any AX88796B card) offers IEEE 802.3x flow control to
  the switch, and while the switch agrees the TCP receive window grows from 8
  to 32 frames.  On an A3000 with a 68060 at 50 MHz and a switch port with
  flow control on: 16.5 -> 21.9 Mbit/s on the local network, 3.3 -> 10.4
  Mbit/s over a 25 ms path, AmiSpeedTest download 6.0 -> 14.0 Mbit/s.  Without
  flow control the window stays what the card's memory holds, and a
  connection already running follows within a second when the switch stops
  or starts agreeing to it.
- A card whose memory limits the TCP receive window no longer advertises a
  zero window at the end of every burst: the window offered stays at what the
  card holds, from a connection's first segment on, while the buffer behind
  it is twice that.  10% faster receiving on an X-Surf 100 without flow
  control.
- Receiving through a 32-bit card window (X-Surf 100) reads the card four
  longwords at a time while summing; 1.5% faster receiving on an A3000 with
  a 68060.
- The NE2000-family cards (X-Surf 100 among them) answer each receive
  interrupt's frames with one reply to the stack instead of one per frame
  (receive batches).  On an A3000 with a 68060 and an X-Surf 100: 2.5% more
  receive and 4% more transmit.  NetDevStats counts the replies as "Receive
  batches answered".
- What a burst leaves below the TCP acknowledgment threshold is acknowledged
  when the receive pass ends, not a round trip later.  On an X-Surf 100 over
  a 25 ms path with flow control the split burst held each window's tail
  for a whole round trip: 8.4 -> 10.3 Mbit/s.
- New interface option TCPWANWINDOW: the TCP receive window on a long path,
  for a card whose memory limits it.
- New interface option GROFRAMES: the most received TCP frames joined into
  one before TCP sees them (1 to 16, default 16).
- An unknown keyword in an interface file is reported as one this copy of
  AmiNetXDuo does not know (a file written for a newer version can carry
  some), pointing to the guide's list instead of naming eight keywords.
- New experimental interface option ACKPACE: TCP acknowledgments of a
  long-path connection whose window exceeds the card's memory leave at a
  set rate, so the sender is paced. On an A3000 X-Surf 100 without flow
  control: 25 ms path 3.3 -> 11 Mbit/s. ShowNetStatus counts paced ACKs.

- TLS accepts a handshake record that ends one fragmented message and goes
  on with the next ones: the messages after the last fragment are processed
  instead of the record being refused as invalid.
- TLS refuses RSA keys with an even modulus (N-171).
- TLS no longer clears a record's packets after TCP has taken them (GHSA-8w5x-ff58-2fr2).
- HKDF-Extract rejects invalid buffer arguments (N-160).
- ECDHE key exchange and ECDSA signing fail when key generation fails (N-156).
- RSA keys over 4096 bits are refused (N-146).
- TLS rejects certificates with empty version, public-key or signature fields,
  and correctly parses certificates containing unique identifiers.
- TLS rejects HelloRetryRequest cookies and ClientHello messages that do not
  fit their buffers, and reports failed key-share construction.
- TLS 1.3 handshake builder failures preserve the original error and release
  the unsent packet, instead of leaking it or trying to send it.
- TLS servers reject malformed curve and signature-algorithm lists without
  reading past them. Curve selection no longer mistakes a list's length for
  an offered curve.
- TLS rejects truncated or inconsistent Certificate and CertificateRequest
  messages before reading beyond their declared contents.
- TLS 1.3 Finished-key derivation stays within its destination buffers.
- AES byte packing uses unsigned shifts, avoiding undefined behavior for
  bytes with the high bit set.
- A task that asks for random bytes while another task is still collecting the
  pool's first entropy waits for it, instead of drawing output from an unseeded
  key.
- Where keyboard.device runs registered reset handlers, the network card's
  shutdown in that handler can no longer be interrupted by network or timer
  interrupts.
- NetStatus opener counts remain safe while another task resizes or closes
  its socket table.
- Refusing an incoming connection or exhausting descriptors no longer lets
  listener refilling race the connection's return to the listening port.
- A pending `accept()` keeps its listener alive if another task closes the
  descriptor, avoiding use of a reclaimed socket when the wait finishes.
- DHCP clients retain conflicts reported while declining another address and
  reject truncated options without reading past the reply.
- Raw socket endpoint changes preserve newly arriving packets while discarding
  queued packets that no longer match the endpoint.
- Sending out-of-band data on an IPv6 TCP connection is refused with
  `EOPNOTSUPP` before any bytes are sent, instead of silently delivering the
  urgent byte as ordinary data.  Receiving urgent data stays IP-version
  independent.
- The out-of-band filter only marks the segment that carries the urgent byte,
  not a pure acknowledgement that shares its sequence number.
- Transferring or sharing a listening socket also transfers pending
  connections' event ownership, keeping callbacks clear of a closed opener.
- Final library close preserves socket-release debts when ThreadX entry fails,
  so later cleanup can reclaim sockets parked for handoff.
- Descriptor-free callbacks cannot close or reuse the descriptor being freed;
  refusing the free still restores its original socket.
- `SocketBaseTagList()` reports the routing, interface-management, monitoring
  and status APIs as absent in builds that leave those families out.
- `WaitSelect()` reports a caller signal it consumed when a Ctrl-C ends the
  wait, clears the output signal mask on an immediate interruption, and puts
  a consumed Ctrl-C back on the calling task.
- Descriptor allocation, resizing and close preserve the current socket
  table across callbacks and concurrent changes by another task.

## 1.0.0-beta7

### Installation and compatibility

- Smaller libraries and commands use register arguments internally; public
  library vectors and external calling conventions remain compatible.
- Bundled commands use the GCC 16.2.3 runtime with corrected heap initialization.
- Older `anxnet.device`, `anxgenet.device` and `anxwifipi.device` drivers work
  with the new `bsdsocket.library`, without stalled traffic or stray writes.
- Drawer installs use `DEVICE=AmiNetXDuo:Devs/Networks/<driver>`. Moving the
  assign moves the supplied drivers with the library.
- Drawer reinstalls update kept absolute paths to the supplied drivers.
  Third-party drivers, other settings, comments and protection bits are kept.

### Network configuration and interfaces

- `TCPGROWRTT=<ms>` sets the handshake round-trip threshold for growing an
  interface's TCP receive window, from 1 to 65,535 ms; the default is 10 ms.
- `TCPACKMAX` sets an interface's TCP ACK-batching ceiling. WiFiPi defaults to
  11,680 bytes; other devices retain the 50,176-byte port default.
- DHCPv6 AUTO ignores router-advertisement flags from other interfaces and
  retries after a transient client start or request failure.
- Address-allocation requests send the requested DHCP lease time.
- Deleting an in-flight address-allocation message defers its disposal until
  the worker finishes.
- Explicit default-gateway changes remain effective across a racing DHCP
  update.
- IPv6 source selection rejects an unspecified destination and honors
  interface priority after choosing the longest matching on-link prefix.
- `IFA_HardwareAddress` correctly reads the NDK's length-and-address structure.
- IPv6 neighbor-cache updates reject inactive or out-of-range interface indices.
- Failed interface removal preserves the interface's capture registration.
- `RemoveNetInterface` no longer stalls other interfaces during driver shutdown.
  `FORCE` retains a device still holding requests; `TIME_WAIT` is not treated
  as an open connection.
- The `genet.device` keep-online workaround accepts driver paths and case
  variations.
- A refused repeat `S2_ONLINE` preserves a shared device's existing user count
  and live link state. Failed activation clears stale online flags.
- `AddNetInterface` keeps an attached `STATE=DOWN` interface down, avoids
  indefinite static-address readiness waits and defaults an omitted static
  netmask to /24.
- `Online` and `Offline` accept a unique driver at a nonzero unit without an
  explicit `UNIT`; ambiguous drivers require a unit.
- `Online` and `Offline` distinguish a vanished interface or failed status
  query from a timeout.
- `DeleteNetRoute 0.0.0.0` finds a static /0 route. Explicit masks require an
  exact match; missing IPv4 or IPv6 routes report an error.
- `ConfigureNetInterface` distinguishes failed IPv6 route queries from empty
  tables and checks IPv6 support before applying a mixed-family request.
- `ConfigureNetInterface` distinguishes DHCP timeout from Ctrl-C, labels
  `forcerenew` correctly and reports an unreadable MTU as unconfirmed.
- `NetSetup` bounds driver names, rejects an unspecified default gateway and
  refuses IPv6 configuration against an installed IPv6-off library.
- `NetSetup` accepts the same dotted netmasks interactively and on the command
  line, and restores the original file after ordinary open, write or close
  failures.
- Resolver `PREFER=static` and `PREFER=dynamic` settings order live DNS servers.
  An unset preference retains file-first ordering.
- A configured `name_resolution` hostname is not overwritten by hosts-file
  fallback data; new status tools identify the hostname's source.
- Configuration allocation failures are reported instead of loading another
  stack's `DEVS:` files or silently substituting built-in network databases.
- Interface-drawer allocation failures and rejected `NAMESERVER` values are
  reported; inert numeric `IPTYPE` settings are identified as ignored.
- `CheckNetConfig` uses the loader's parsing rules for all four network
  databases, including `networks`, quoted fields, numeric ranges and CR lines.
- `CheckNetConfig` reports dropped aliases, embedded NULs, unreadable or
  oversized files, incomplete reads and allocation failure.
- `CheckNetConfig` names the accepted setting's source and line, including
  repeated IPv4/IPv6 addresses, gateways, name servers and device settings.
  Long lines no longer distort line numbers or truncate reported paths.
- `CheckNetConfig` gives static-network gateway and name-server advice for
  AutoIP interfaces instead of treating them as DHCP.

### Sockets, packet capture and shutdown

- `WaitSelect` returns `EINVAL` when called by a task other than the
  library-base opener, including polling and untimed waits.
- Nested stack calls require the task that owns the library base's bracket.
- Library expunge unlinks the library before teardown can wait, preventing a
  racing open from acquiring a base about to be freed.
- Closing a shared socket transfers ownership and wakeups to a surviving
  holder; closing a `Dup2Socket` alias preserves the remaining alias's owner.
- `Dup2Socket` retains its source and claims its target across callbacks.
  Refused replacements restore the old descriptor unless the restoration
  callback also refuses.
- Parked socket wrappers are reclaimed after an unbracketed close once stack
  shutdown is confirmed.
- TCP sends and `MSG_WAITALL` receives share one finite socket-timeout budget
  across their internal waits.
- `WaitSelect` handles long timeouts without tick-conversion or re-arm overflow.
- Raw IPv6 `IP_HDRINCL` sends translate the header instead of sending it as
  payload, and reject invalid, mapped or unspecified header destinations.
- Raw ICMPv6 defaults to pass-all when ancillary messages are disabled.
  Socket options at the wrong protocol level are rejected.
- `gethostid()` prefers an online, addressed interface, with the previous
  primary-interface fallback when no interface is online.
- TCP-handler and ARexx startup handshakes use private signals.
  `TCP:` reports bytes already sent when a later write fails.
- Dead-task cleanup removes registered log and monitor hooks; callbacks
  already in flight remain outside this change.
- BPF has room for every configured physical interface plus loopback.
- BPF rejects zero-length reads and unaligned filter programs, rounds positive
  short read timeouts up and prevents large timeouts from wrapping.
- A waiting BPF read refuses a channel replaced during the wait. Capture-hook
  registration is serialized with bind-state changes.
- Contended transmit capture skips observational frames instead of blocking
  network sends.
- Capture timestamps account for the configured Locale GMT offset. Daylight
  saving or manual clock shifts without a matching offset remain unsupported.
- `NetTrace` and `NetCapture` reject malformed records whose lengths would
  wrap the capture-buffer bounds.
- Concurrent health-status publication no longer reinitializes a registered
  semaphore.

### Drivers and statistics

- `anxwifipi.device` supports WirelessManager 1.3 and 1.5, bounds unanswered
  control-reply waits to 2.5 s, returns queued reads on offline or flush, and
  fails an open when the Wi-Fi chip cannot start.
- `S2_OFFLINE` reply waits are limited to 2 s, plus 1 s for abort completion.
  An outstanding request stays owned until returned; the device cannot be
  brought online again while it still holds that request.
- WiFiPi targets 128 pending IPv4 receive requests unless `IPREQUESTS` is set;
  the available packet pool can reduce the queue depth.
- `anxwifipi.device` uses the library's single-copy receive path.
- Deferred TCP transmit checksums exclude Ethernet padding.
- ZZ9000 receive checksum copies fold carry from the final bytes correctly.
- DP8390 promiscuous receive drops CRC, alignment and FIFO-overrun frames.
- AX88796B flow-control configuration survives the post-attach reset.
- Blank NE2000 and EtherLink III MAC PROMs use the fallback address path.
- EtherLink III board activation uses the correct register bit in both bus
  byte orders.
- PCMCIA opens reject an impossible named card instance before claiming the
  single slot.
- Device-tree translation rejects parent addresses above the 32-bit range.
- Driver `BeginIO` rejects short requests without writing past their end;
  IPv6 receive verification checks short headers and payload-length overflow.
- Concurrent packet-type tracking updates cannot lose or duplicate a slot.
- Batch receive is advertised only when the opener supplies its copy callback.
  Beam-clock calibration runs at task level, not during interrupt service.
- Batch receive statistics count each frame once; multicast counts exclude
  only the complete Ethernet broadcast address.
- GENET clears stale link-speed reports on restart, uses the correct overflow
  counter register and bounds receive lengths to the descriptor's slot.
- Receive-verifier error and skip counters are present in normal builds;
  successful-packet counters remain optional.
- Failed mbuf slab allocation counts one drop, not two.
- `El3Diag` restores the live driver's register window before printing
  statistics.
- `CheckNetDevice` reports mapped packet-buffer probe failures, examined CIS
  entries and applicable transfer modes without inventing a failure cause.
  A refused pinned-card probe is not reported as proof that the card is absent.
- `NetDevStats CARD ""` is treated as an unpinned card request.

### TLS and account databases

- RSA key caches belong to their server certificate and are discarded before
  its buffers are freed.
- Verified TLS connections fail early when the certificate registry is full.
- Trust-store reads use a coherent index and root snapshot; verified session
  resumption checks current root certificates against saved bindings.
- TLS certificate-time checks reject malformed or overflowing Amiga dates.
- ALPN rejects oversized local protocol names and sends
  `no_application_protocol` when a configured server has no matching protocol.
- With timer.device, finite `TLSA_Timeout` values up to 4,294,967 ms share one
  network-wait budget per call. CPU time and lock contention are not included;
  larger values or a missing timer retain per-wait limits.
- Colon-format passwd and group files accept leading blanks and reject
  malformed numeric user or group IDs.
- Password input honors Ctrl-C where the console supports timed character
  waits; supplementary-group reads stay within the credential array.
- Concurrent receive threads cannot over-credit frame-arrival entropy.

### Commands, HTTP and remote consoles

- `scp` finds its sibling SSH client in drawer installs and reports transport
  startup failures instead of returning silently.
- `fetch` rejects missing or oversized redirect targets, unsolicited protocol
  switching and downloads shorter than their declared `Content-Length`.
  Empty successful downloads truncate an existing `TO` file.
- `host TIMEOUT` bounds resolver waits at the resolver's retry granularity.
  `nslookup TIMEOUT` distributes the requested wait across all three attempts.
- Timed tool connections fail instead of blocking indefinitely when the stack
  cannot enable nonblocking mode; a working monotonic timer drives the budget.
- `nslookup` labels truncated multi-string TXT answers.
- `ShowNetServices` preserves UTF-8 service names and text.
- `ping` handles large intervals without overflow and respects the remaining
  timeout during probe waits and pauses.
- `traceroute` uses the full EClock for probe waits and bounds `WAIT` below
  the clock's signed comparison range.
- `nc -k` closes each accepted socket, retries short TCP sends and honors
  Ctrl-C during an empty receive pause.
- UDP `nc -z` probes distinguish replies, port refusals and inconclusive
  silence instead of calling every port open.
- `iperf` reports the client's actual peer and port, bounds an idle TCP
  server's receive wait and sends a UDP report after reaching a byte target.
- `iperf` uses compatible UDP end-marker numbering, counts a missing tail and
  corrects loss for late unique packets within its 32-ID tracking window.
- `iperf` handles the minimum signed datagram ID, reports nonzero-byte
  sub-millisecond transfers with a 1-ms rate floor and requires room for
  a UDP receive report.
- `paysum` with a receive `LEN` reports a short transfer as a failure.
- Scripted `telnet` drains socket output between input chunks and preserves a
  carriage return before an escaped IAC byte.
- `sntp` encodes NTP transmit fractions correctly and watches reply sockets
  above descriptor 31.
- IPv4 `arp SET` rejects the unsupported `UNIT` option. IPv6 route-query
  failure is not reported as proof that an address is off-link.
- `ShowNetStatus` does not replay stale socket rows after the stack stops.
  Status reports distinguish an old, stopped or unavailable library; device-open
  events label the library status code correctly.
- Tools check the running stack's identity before calling DNS-list extensions.
  Interface-name suggestions omit unconfigured slots.
- Long diagnostic words are wrapped without dropping their tail.
- Configuration loading and command scratch buffers use less Shell stack space.
- Fresh `/shell` connections show the existing Shell prompt without requiring Return;
  reconnecting the same page avoids duplicating it. Scripted `hwshell` sessions
  restore the standard prompt instead of leaving a temporary `HWSH-` token.
- `httpd` enforces case-insensitive WebDAV path locks, rejects invalid calendar
  dates and refuses property lists longer than eight entries.
- Synthetic WebDAV roots do not inherit a previous request's file timestamp;
  lock-owner text is trimmed at whole UTF-8 characters.
- Freshly modified files use weak ETags during the timestamp ambiguity window,
  reducing same-tick `If-Match` lost-update risk. Arbitrary same-size rewrites
  preserving older timestamps remain outside this protection.
- HTTP dates beyond the 32-bit epoch range saturate instead of wrapping;
  304, 426 and 502 replies use the proper reason phrases.
- Remote console geometry rejects tile-index overflow and validates ZZ9000
  encoder replies before accepting a frame.
- WebSocket console allocation failure closes the session safely;
  terminal statistics retain all ten digits of 32-bit counters.
- Optional crash diagnostics handle out-of-order hook removal, defer DOS/log
  work out of alert context and restore the previous trap before reporting.

## 1.0.0-beta6

- A blocking `accept()` keeps waiting after rejecting a connection delivered
  to the wrong bound address or to an IPv6-only listener; it no longer returns
  `EWOULDBLOCK` until the socket is nonblocking or its receive timeout expires.
- Raw IPv4 multicast sends honor `IP_MULTICAST_TTL` and `IP_MULTICAST_IF`.
  A per-packet `IP_PKTINFO` interface takes precedence over the socket-wide
  multicast interface, matching UDP sends.
- The built-in mDNS responder remains the first unicast recipient on a shared
  UDP port 5353 regardless of bind order. A failed multicast copy increments
  the affected sibling socket's drop counter.
- Stored IPv6 scope IDs and `IPV6_PKTINFO` interface choices expire when an
  interface slot is removed and reused; they cannot silently name the new
  interface.
- `NSCMD_DEVICEQUERY` refuses a request whose `mn_Length` is below that of an
  `IOStdReq`, including zero, instead of guessing which of its fields hold
  the answer buffer.
- The last socket-library opener drains parked closing sockets even when an
  asynchronous worker still holds the stack or another program's open fails
  meanwhile. A stack stopped with sockets still open can be started again by
  the next program instead of failing until a reboot.
- Two programs closing the socket library at the same time no longer both
  skip draining parked closing sockets; the last one to close drains them.
- A sixteenth program with `bsdsocket.library` open no longer waits forever
  for another to close it: an idle opener's stack context is reclaimed and
  rebuilt on its next call.
- A program with two `bsdsocket.library` bases open no longer stalls every
  network program when one base waits in an Exec call while the other is idle.
- `InstallNetProbe` reads a PC Card's manufacturer ID with the card handle it just claimed.
- `anxnet.device` on a PC Card slot records the correct I/O mode in its diagnostic record.
- The installer can optionally run `sntp` at boot after `AddNetInterface`,
  using a chosen time server. The answer defaults to no and the server prompt
  defaults to `pool.ntp.org`.
- Multicast loopback follows the sending socket's option, including raw
  sockets. Memberships and send preferences from a removed interface expire
  before its slot is reused by another card.
- `NetPrefs` has a SANA-II device picker. Status tools report complete driver
  paths, and `AddNetInterface` accepts a full-path `DEVICE=` setting and
  explains when a renamed file contains a driver with a different internal
  name.
- Removing an interface no longer releases its memory or unloads the stack
  while its device still holds I/O requests. A held device and unit cannot be
  reopened until those requests are returned.
- TCP half-open connections tied to a removed interface or deleted IPv6
  address are discarded instead of retrying through a stale or reused slot.
- Known test limitation: the emulator's four-connection loopback socket-churn
  stress test times out under packet-pool pressure. This predates beta6; no
  ordinary-workload failure has been confirmed, and the cause is unknown.
- `SO_REUSEPORT` on a UDP socket now shares the port instead of being ignored,
  and `SO_REUSEADDR` opts into the same sharing for callers that know only that
  one. Two sockets that both set either before `bind()` may hold one port, a
  multicast datagram arriving on it is delivered to every sharer, and a unicast
  datagram still reaches exactly one. Sharing is offered only to a socket
  bound to the wildcard (`INADDR_ANY`, or `::` for IPv6) with an explicit port;
  a socket bound to a specific local address -- loopback, a multicast group, or
  one of the host's own addresses -- still binds successfully but never opts
  in, so it cannot over-receive multicast for a group it never joined. The
  built-in mDNS responder opts its 5353 socket in, so a second
  program can now share 5353 with it. `SO_REUSEADDR` keeps its TIME-WAIT meaning
  for TCP, and `SO_REUSEPORT` on a TCP socket still sets that same reuse;
  setting either option on an already-bound UDP socket is accepted and does not
  alter the socket's share, fixed at bind time.
- `anxnet.device`, `anxgenet.device` and `anxzz9000.device` now answer
  `NSCMD_DEVICEQUERY` sent in a plain 48-byte `IOStdReq`, as capability tools
  such as mcastfilter send it, instead of refusing it with
  `IOERR_BADADDRESS`. The query no longer looks for a SANA-II opener it does not
  need. A request shorter than an `IOSana2Req` can also open the device for
  that query, and Open, Close, BeginIO and AbortIO no longer read or write past
  the end of such a request; any other command in one is refused with
  `IOERR_NOCMD`. The query is also answered in the form mcastfilter sends:
  the opened `IOSana2Req` with the buffer in `ios2_Data` and its size in
  `ios2_DataLength`, so mcastfilter no longer reports these drivers as
  "not a NewStyle device". A full-size request is answered in that form
  only, and its `io_Data` is ignored. For the `IOStdReq` form from an 88-byte
  allocation, set `mn_Length` to that of an `IOStdReq`. A request with
  `mn_Length` 0 is a full `IOSana2Req`, as before; a shorter request must state
  its length.
- `anxnet.device` 1.0.0-beta5 no longer reboots a 68030 machine the moment it
  loads when its Zorro III card gets the transparent-translation cache guard
  (an A3000 with an X-Surf 100 took a Line-F dead-end alert in `ramlib`). The
  first TT0/TT1 write entered Supervisor() in a way that overwrote the calling
  function's frame pointer, and its return jumped into the card window. The
  call now saves and restores that register itself, and the build fails if any
  linked image clobbers its frame pointer this way again. `anxgenet.device`
  had the same call pattern around its 68040 cache flush and gets the same
  fix; its current build was not affected.
- `anxwifipi.device` opened with a plain `IOStdReq` for `NSCMD_DEVICEQUERY` now
  gets a valid unit; before, the query and the close wrote into low memory.
  The query is answered in the `IOStdReq` form for a short request and in the
  `ios2_Data` form for a full `IOSana2Req`, checks the buffer size first, and
  reports 16 bytes, not 20.
- `httpd` now has two independent, reconnectable Shell slots. `/shell` remains
  slot 0; `/shell?session=1` gives automation its own Shell. A disconnected
  slot keeps its working state for five minutes, and a live socket still has
  one owner unless explicitly taken over.
- New command `CreateAmiNetXDuoStatusReport` writes a support report to `T:AmiNetXDuoStatusReport.txt`.
- `anxnet.device` on the X-Surf 100 no longer exits its receive-overrun
  recovery the instant the overflow sets ISR.RST (the DP8390D raises RST on
  overflow itself), which skipped the 1.6 ms stop delay a frame still in
  flight needs to drain. It now waits the documented minimum stop delay
  unconditionally (timed by the beam clock with a measured per-line floor, or
  by a bus-cycle fallback when that clock is down) and decides whether to
  resend a cut-off transmit from the hardware's own state: a frame in flight
  with no completion is resent once,
  one that completed or errored during the stop is left for the normal
  completion path, and a stale "transmitting" bit with no queued buffer is
  never sent.
- The packet pool now holds exactly the number of packets it is sized for.
  Each packet was reserving 4 bytes that the network stack does not use, so
  the pool came out slightly larger than planned. On a machine big enough to
  reach the 4096-packet limit it held 4106 and used about 16 KB more memory
  than intended.

## 1.0.0-beta5

- The minimal and micro profiles now hide their public `AMITCP` port while
  opening a SANA-II device, just as the full profile already did. The
  X-Surf 100 vendor driver changes behavior when it sees that port; in the
  reduced profiles it sent no packets, breaking both DHCP and static
  configurations.

## 1.0.0-beta4

- `anxgenet.device` leaves its receive interrupt masked after a service
  pass that stopped at a frame whose reader had no read posted, and arms it
  again from the pass that gets past that frame. Unmasked, the chip raised
  the line again at once (nothing had been consumed), and the top and
  bottom halves ran the same empty pass with every cycle of the machine for
  1.6-2.1 s at a time -- the reader it waited for never scheduled, the
  sender starved inside its transmit lock. A1200, iperf out, 120 s runs:
  every run had such stalls and one in three ended in a chip reset; with
  the line held: no stalls, 397-412 Mbit/s. `NetDevStats` counts "receive
  line masked for a reader behind".

- The transmit watchdog no longer counts a vertical blank on which a task
  holds the transmit ring (`anxgenet.device`, `anxzz9000.device`): the
  core's completion reclaim stands off while it does, so no progress could
  have been recorded. The stall above was read as a wedged transmitter and
  the watchdog reset a chip whose ring was already empty, PHY included,
  which ended the transfer.

- `anxgenet.device` on the A1200 (PiStorm32, 1 Gbit peers): iperf 800-880
  Mbit/s in, 375-557 out depending on the peer, ping 0.9 ms (1.0.0-beta3:
  896-905 in, 231 out; 1.0.0-beta3 on 60 s runs, this on 120-300 s).  The receive path has no polling task any more;
  the vertical blank is only the backstop.

- Workaround in `anxgenet.device` for a GIC line found dead: a Raspberry Pi
  interrupt line left pending or active across a warm reboot is never
  delivered again, and the machine then receives through the vertical
  blank alone (seen once, 15-40 Mbit/s, ping 7-16 ms, until a cold start).
  The driver now clears its own line's pending and active state at start
  and whenever frames wait unmasked with no interrupt for three blanks;
  `NetDevStats` counts both and `CheckNetDevice` shows whether the
  distributor was found. The proper home for this is the interrupt
  library; the workaround goes when it does it.

- `bsdsocket.library` now binds NetX IP and packet-pool access to the opener
  reference that keeps those objects alive, and retires both before shutdown.

- `anxgenet.device` cleans the freshly allocated receive ring before giving
  it to DMA, so dirty `MEMF_CLEAR` cache lines cannot be pushed over the
  first frames when the ring is invalidated. Its transmit checksum path now
  validates the complete Ethernet/IPv4/TCP or UDP shape before programming
  hardware offsets. Oversized private receive batches are refused at the
  published 32-cookie limit instead of walking an unbounded opener record.

- `ANXD_CMD_RX_BATCH`: one IORequest carries a burst of received frames
  (`AnxdS2RxBatch`, negotiated as `ANXD_S2F_RX_BATCH` on the versioned
  extension record). The device answers it once per service pass, or when
  full; the stack posts two batches of 32 per packet type ahead of its
  CMD_READs, re-posts a batch before delivering its frames, and falls back
  to CMD_READs on a driver that does not know it. Offered by
  `anxgenet.device` only; the classic cores deliver one frame per interrupt
  and refuse it. Exec's request contract only. `SetEnv ANXDRXBATCH 0`
  turns it off. Build option `AMINETXDUO_RX_BATCH`, off in the micro
  profile.

- `anxgenet.device` serves at most 32 frames per masked pass and reads the
  GENET's RBUF overflow count into `NetDevStats`. A1200 + PiStorm32, iperf
  into the Amiga from a 1 Gbit peer: 399 Mbit/s on main `027a62c8`, 805 with
  the batch and the pass budget (896-905 on 1.0.0-beta3).

- The TCP receive queue's packet cap is sized from a 1200-byte segment with
  16 of slack, and NetX Duo counts a segment it drops at that cap in
  `netstat -s` "dropped on receipt".

- Transmit runs: a `send()` of more than one segment brackets its writes
  (`ANXD_S2_TXF_MORE` on the per-write flags, negotiated as
  `ANXD_S2F_TX_MORE`), and a driver that took the bit holds each frame's
  start for the next so the run leaves the wire back to back and the peer
  acknowledges pairs instead of every segment. `ANXD_CMD_TX_FLUSH` (quick)
  starts what is held; the stack sends it when the `send()` ends and before
  it waits for a window or a packet, and `anxgenet.device` also starts after
  eight held frames and on its tick. `NetDevStats` "GENET transmits held for
  company" counts them. `SetEnv ANXDTXRUN 0` turns it off; build option
  `AMINETXDUO_TX_RUN`, off in the micro profile with the batch.

- `anxgenet.device` no longer runs a polling task on the receive path.
  The task at priority -128 that read the ring for 500 us after every frame
  gave a request/response read 11-14 % and cost 8 % of a stream in, 30 % of
  a stream out and 10 % of the same protocol's writes (A1200, one boot:
  iperf 813/420 -> 862-882/541-557 Mbit/s, Fitz 64 MB 32 KB 27.5/31.2 ->
  30.5/27.5 write/read). One 500 us receive timeout, the interrupt and the
  vertical blank remain; the task that is left only looks at the PHY when
  asked. `NetDevStats` loses the three poll counters.

- A newer `bsdsocket.library` works with the beta1--beta3 network commands
  during an in-place update. The running interface priority now occupies a
  byte that was already reserved in the version 16 status record instead of
  growing the record and making the old boot-time `AddNetInterface` fail with
  "the network did not say which interfaces it has".

- GRO stream matching now lives in the stack's SANA-II receive layer. Every
  driver can coalesce verified contiguous IPv4 and IPv6 TCP segments; device
  checksum metadata only skips the verification walk. Drivers no longer keep
  flow state or emit `CONTINUES`, and a legacy hint is ignored.

- The private `RX_POLL` and `RX_CAPACITY` commands moved from NSD's
  OS-reserved `$4000-$7FFF` range to the third-party `$8000-$BFFF` range.
  `READ_BATCH`, manual reply-port list manipulation and signal-state peeking
  are gone; reads and completions use Exec's ordinary `BeginIO`, `GetMsg` and
  `ReplyMsg` interfaces.

- The optional SANA-II fast paths now negotiate through one versioned
  AmiNetXDuo `TAG_USER` record. They no longer allocate tags in Commodore's
  `S2_Dummy` block, and per-write checksum metadata no longer borrows an
  unassigned `io_Flags` bit. Invalid versions and short records fail closed.
  These SANA-II and NSD architecture corrections follow a detailed external
  code review by Rondoval on the English Amiga Board.

- `ConfigureNetInterface <if> PRIORITY <n>` sets a running interface's
  priority (-128..127) without a reboot: the route lookup and the default
  gateway follow at once, the interface file is left as it is. `ShowNetStatus`
  prints the value in force and says when the file differs.

- `CheckNetConfig` note for `METRIC=` names `PRIORITY=` as the keyword that
  orders interfaces; two dead `PRIORITY`/`PRI` rows left the inert table.

- `SocketBaseTagList()` returns the right 1-based index for a failing tag
  after a `TAG_SKIP`; the skip count was read from the item skipped to.

- The Installer release gate adds cancellation and four corrupt-download
  refusal cases plus Novice refusal when no network card is detected. A bad
  static IPv4 address and invalid interface and host names must now be rejected
  and corrected. Manual card selection without a vendor driver must produce a
  usable `anxnet.device` configuration, bringing the matrix to 38 scenarios.
  Existing-stack fixtures also cover stale `.old`
  backups, interrupted `.new` staging files, and a populated second `Work:`
  volume that must not become the destination.

## 1.0.0-beta3

- `AddNetInterface` no longer reports "no address from DHCP" when its wait
  runs out while the DHCP client is still asking; it says how long it
  waited, that the lease may still arrive, and how to wait longer. A GENET
  interface whose lease came a moment later read as a failure.

- `anxwifipi.device` joins with WirelessManager 1.5 (Aminet's `prism2v2`),
  the version the README points at. Every `S2_SETOPTIONS` used to restart
  the join with whatever that one call said, and 1.5 makes a second call
  after associating that names no network: the firmware was sent to an
  empty SSID, the driver reported `ff:ff:ff:ff:ff:ff` as the access point,
  and the handshake timed out. Only a call naming a network joins now, and
  only the tags present change anything. WirelessManager 1.3 unchanged.

- The micro profile starts configured interfaces at boot again; its private
  interface-control calls remain present.
- Shipped clients detect the micro profile's `getaddrinfo()` stub and use its
  classic resolver, restoring DNS there.
- The release gate covers system and self-contained installs of all three
  profiles, profile changes, Roadshow and AmiTCP_NG replacement/refusal,
  deterministic Emu68 Ethernet/Wi-Fi auto-detection outcomes, declining the
  supplied drivers, reconfiguration, manual startup and browser services: 29
  scenarios, with missing ingredients counted as failures. Installer answers
  are scripted per page and every requested answer must be consumed.
- Changing a full installation to the minimal or micro profile moves the old
  `tls.library` to `tls.library.old`. It no longer leaves that incompatible
  half of the full stack live beside the reduced `bsdsocket.library`.

## 1.0.0-beta2

- The installer's "serve them at boot" answer starts `httpd` with the
  display (`/console`) as well as the volumes, the file manager and the
  Shell.

- `AddNetInterface DEVS:NetInterfaces/<name>` -- the line the installer writes
  into `S:Network-Startup` -- reaches a self-contained installation's drawer
  on a machine whose system `Devs/NetInterfaces` still exists. It went
  through a DOS pattern match that stopped at the first DEVS: member with
  such a drawer, empty or not, and the machine booted with no network. Only a
  wildcard is expanded now, in the drawer the loader reads.
- The installer puts the `AmiNetXDuo` drawer under `SYS:` unless one is
  already assigned, in which case that drawer is reinstalled. The Installer's
  own default was `Work:` whenever that volume existed, and a reinstall of a
  drawer installation was offered a second drawer and refused.

- The GitHub release page leads with the archive link, then the downloads a
  machine may need (Emu68, WirelessManager, the ZZ9000 driver package), with
  the change list folded below. `dist/release-links.tsv` holds the links.

## 1.0.0-beta1

- `NetPrefs` no longer hangs the machine after a Save made from a page other
  than General. The Name gadget was disabled through GadTools while its page
  was detached, which drew it over the current page and left Intuition's
  gadget list inconsistent; the next page switches and a click froze the
  A1200 (reproduced twice: New, Save from the Device page, cycle to General,
  click a checkbox). Off its page only the gadget's flag changes now.

- `ShowNetStatus` no longer says an interface's "configuration file was
  changed after the network started" when nothing changed. The status record
  carries the device name in 31 characters, and a system installation's
  `Workbench:AmiNetXDuo/Devs/Networks/anxnet.device` is 48, so the cut copy
  never matched the file and every drawer installation saw the NOTE on every
  interface. The interface line now prints the file's full spelling.

- `NetPrefs` runs on its own 16 KB stack when started from a Shell (a
  Shell gives a command 4,096 bytes; the editor's frames plus a requester or
  a GadTools refresh are more). Its boot checkbox uncomments an existing
  `; C:AddNetInterface` line instead of appending another; its reader of
  `S:Network-Startup` follows `Run`, `>NIL:` and `>>log` redirections to the
  interface name: such a line counts as "at boot" and is not added a second
  time. Alias keywords (`IPADDRESS`, `SUBNETMASK`, `PRI`, alphabetic
  `IPTYPE`, `IPADDRESS6`, `IPTYPE6`) are edited in place as the keys they
  stand for; numeric `IPTYPE` remains the independent SANA-II packet type.
  The busy pointer is up while `Save & Start`, `Online` or
  `Offline` runs; the live-state poll is every 5 s, not every second.

- `ShowNetStatus` and `netstat -i` print `multicast in`, the group-addressed
  frames the driver delivered (broadcasts excluded). A driver that accepts a
  multicast join and never passes the frames up -- X-Surf-100 firmware up to
  1.16, plipbox and Warp WLAN were reported this way -- reads as a joined
  group beside a zero here, where before mDNS, SSDP and IGMP just did not
  answer and nothing said why; `FILTER=EVERYTHING` in the interface file is
  the way round such a driver. The status record version is 16.

- The `/console` viewer stays live under a heavy drag on a slow link. A frame
  it cannot decode is dropped and the next frame's sequence gap asks for a
  fresh screen; the tab no longer freezes until a reload. When the viewer
  falls behind, frames are dropped, not queued, and the connection is no
  longer stale-closed mid-drag. A frame whose ops are deflated (the ZZ9000
  console offload) is inflated with the browser's native `DecompressionStream`.

- `NetPrefs` is a native Workbench editor for interface definitions. It adds,
  edits, starts, stops and safely parks interfaces, and controls whether the
  selected definition is named in `S:Network-Startup`. Saving replaces only
  the fields shown in the window: comments, ordering and advanced Roadshow
  keywords remain intact. A system installation puts its icon in `SYS:Prefs`;
  a self-contained installation keeps it in the drawer's `C` directory.

- A UDP datagram or a raw send larger than the link goes out, fragmented by
  the stack, up to the 65,507 bytes BSD allows; only beyond that is
  `EMSGSIZE`. The limit was the interface MTU less the headers -- 1,472 on
  Ethernet -- so an NFS-over-UDP write of an 8 KB block, or `ping -s 1473`,
  was refused and never sent, although the stack has fragmented on transmit
  since 0.17. Measured on an A1200 through a 1,400-byte hop before and after
  (`tests/tools/run-pmtu.sh`): 1472 crossed, 1473 was "error 40"; now 1473,
  3000 and 8000 cross, 8000-byte UDP datagrams arrive whole at the far end,
  TCP and a 20 MB fetch pass through the hop. Datagrams past about 24 KB
  still fail on a card whose receive ring cannot hold their fragments at
  wire speed (the A2065 holds 16 frames); that is the card's ceiling.

- `gethostname()` returns a qualified name: a configured name with no dot
  -- DHCP option 12, `HOSTNAME` in `name_resolution`, the name derived from
  the card -- gets the domain in force appended (DHCP option 15, a router
  advertisement's, `DOMAIN`, `SetDefaultDomainName()`). AmiTCP 4 answered so
  after a lease; Roadshow answers `localhost` on a DHCP machine, and Fitz's
  GUI client needed a workaround for it, since a service is identified by
  the fully qualified host name. The short name alone when no domain is
  known.

- `ping SIZE` goes to 65467, from 1400. The classic MTU probe -- `-s 1472`,
  a full 1500-byte datagram, beside `-s 1473`, the first that fragments --
  could not be typed; a card that drops full-size frames (genet.device 3.x
  did, and SMB2 froze on it until `MTU=1450`) could only be found with
  another stack's ping. The buffers are sized to the request, so the
  command's memory is unchanged for the usual 56.

- `FILTER=EVERYTHING` in an interface file opens the driver promiscuous
  (`SANA2OPF_PROM` at `OpenDevice()`), Roadshow's keyword with Roadshow's
  meaning; `LOCAL` and `IPANDARP` are accepted and change nothing. It was
  a note saying it did nothing. A driver whose multicast filter accepts a
  join and delivers nothing -- three were found in the a1k.org multicast
  study of September 2026 -- loses IPv6 neighbour discovery and `.local`
  names silently, and this is the switch that gets them back.
  `anxnet.device` honours the flag.

- `httpd` appends why it exited, with the Amiga clock, to
  `AmiNetXDuo:httpd.log`, following the Installer's assign when the drawer is
  not on `SYS:` (its output is on `NIL:` when started from `S:User-Startup`).
  A failed wait for a connection no longer ends the server
  on the first failure: it drops its connections and waits again, up to eight
  times a quarter second apart, and the ninth failure in a row ends it.

- `ShowNetStatus` shows every interface the stack is running, not only the
  ones described in `DEVS:NetInterfaces`. `AddNetInterface` takes a file from
  anywhere, and an interface added from `RAM:` pinged and routed while
  `INTERFACES` left it out and `ShowNetStatus <name>` said there was no such
  interface. Such an interface is listed after the drawer's own, marked
  `(not in DEVS:NetInterfaces)`, and the named form works for it.
  Its detailed report labels an address configuration outside that drawer
  as unknown.

- `iperf -n` moves exactly the bytes asked for. The socket is non-blocking and
  a send can legitimately come back short when the window fills; a full-size
  send after a short one overshot a 64 KB target to 103,660 bytes once in
  five emulator runs. The last send is now the remainder, including when the
  accepted 4 GB maximum crosses the byte counter's 32-bit boundary.

- A name resolved before `NetShutdown` no longer resolves after it. The
  resolver's cache was consulted before the stack looked for a name server,
  so `gethostbyname()` kept answering from the last lease for the rest of
  each record's TTL with no interface on the machine, and a program that
  decides "online" by resolving a name -- AreWeOnline, the tool behind
  AmiTCP_NG's issue #4 -- read a shut-down machine as connected. Roadshow
  refuses the lookup. The NetX Duo client now drops its cache whenever a
  server is removed from it: a lease ending, an advertisement expiring, an
  interface removed, a `RemoveDomainNameServer()` call. A renewal that keeps
  its servers keeps its answers, and a gate holds the patch in the vendored
  client across submodule bumps.

- The eight TCP host tests run twice more, with the sequence numbers
  straddling 2^31 and 2^32. Roadshow 1.15 wedges a sender whose send
  sequence crosses 2^31 (`snd_una` stuck at 0x7fffffe6 on a 1.7 GB SMB2
  upload, zz9000-firmware #29); nothing here had ever put a flight across
  either edge. All sixteen arms pass. The first run of the 2^31 arm failed,
  in the fixtures: a socket built without a SYN left `recover` at zero, which
  the RFC 6582 check compares against modularly -- right on a connection,
  where the SYN seeds it at the ISN, wrong against zero once the high bit is
  set -- so the fixtures now seed what the SYN leaves.

- The Installer detects Emu68 GENET and Wi-Fi devices and creates interfaces
  using `anxgenet.device` and `anxwifipi.device`.

- Reinstalling with “Keep it” preserves `S:Network-Startup`; Installer device
  detection, validation, cancellation, and question ordering are corrected.

- TCP SACK recovery retransmits a second loss at the tail without waiting for
  its retransmission timeout.

- DP8390 receive-overrun recovery no longer strands the next queued packet.

- `anxwifipi.device` rearms fallback reception after control requests.

- TLS packet-pool sizing rejects overflowing counts.

- Browser console scheduling remains monotonic across wall-clock changes.

## 0.28.9

- `httpd` sleeps between the web console's passes. With a viewer attached its
  main loop woke every 2 ms whatever the console had to do -- 500
  `WaitSelect()`s a second, each a timer request and a dispatch, 6-9% of an
  A1200 + PiStorm32 (Emu68) looking at a still screen whose passes were
  already half a second apart. The wait is now the console's own: 2 ms only
  while a frame or a pass is in hand, otherwise until its next pass or
  pointer look is due (a key, a click or a close still wakes it at once
  through the socket). Measured with a viewer on a still screen: timer wake-
  ups 500/s -> 30/s.

- `anxwifipi.device` idles at 0.4% of an A1200 + PiStorm32 (Emu68), from 2%
  after the previous entry and 10% before it. Profiled at 1 kHz: a tick costs
  155-220 us whichever `timer.device` unit fires it -- 40% in timer.device,
  22% in Exec's wake and dispatch, 20% the driver's own header read -- so
  what is spent is the count. A frame in or out, or a write waiting for TX
  credit, is followed by five 2 ms ticks (credits ride the next frame's
  header; a slower tick there halved TX); for a second after an exchange the
  tick is 10 ms; after that it rides the vertical-blank interrupt, every 40
  ms. Measured: idle 0.42%, 2.4% for the second after an exchange; TCP 34 in
  / 52-54 out Mbit/s; ping at 5 Hz 8-15 ms (up to 10 ms of tick on the first
  frame after the poller's watch); at 1 Hz the chip's power save decides.

- One receive task per interface, not three. A SANA-II device wants a
  CMD_READ per Ethernet type, so the IPv4, ARP and IPv6 reads are three rings;
  each ring had a task of its own, and every frame of every type serialised on
  the one IP lock anyway, so a machine with three interfaces ran nine reader
  tasks and 72 KB of reader stacks for no concurrency. One task per interface
  now waits on one reply port for all three rings, re-posts every ring's
  reads in one `READ_BATCH` and polls the unit once per pass instead of three
  times. `AmiNetXDuo anxgenet rx` in a task list; the A1200 with eth0, genet
  and wifiN goes from 21 stack tasks to 15. Emulator A/B against the same
  tree without it, interleaved: a2065 five rounds, receive 4.75 -> 4.79 and
  send 4.34 -> 4.40 Mbit/s (means); X-Surf 100 Z3 two rounds, receive 21.7
  and 28.4 -> 30.8 and 32.2, send 29.3 and 23.6 -> 30.4 and 31.1.

- `anxwifipi.device` costs 2% of an idle A1200 + PiStorm32 (Emu68), not 10%.
  Its receiver looked at the card every 2 ms, and on Emu68 a `timer.device`
  MICROHZ tick is an emulated CIA and an emulated interrupt -- 179 us each,
  9.8% of the machine with nothing on the air (sampled at 1 kHz over 30 s);
  every broadcast the LAN made started the poller's 10 ms watch for another
  0.8%. After two seconds with no frame for this station and nothing sent
  the tick now slows to 20 ms; the first frame or write of the next exchange
  brings the fast tick and the poller back for as long as it lasts, and the
  LAN's broadcasts count as neither. Measured: receiver 9.8% -> 2.0%, poller
  0.8% -> nil; ping from the LAN at 2 Hz and 5 Hz 6-7 ms as before, at 1 Hz
  10-24 ms with outliers to 440 ms that the wake-up counter attributes to
  the chip's power save, not the tick; TCP 34 in / 61 out Mbit/s, unchanged.

- A task list names the card behind every task of the stack's. The readers
  were `AmiNetXDuo rx ip`, `rx arp` and `rx ip6` for every interface alike --
  nine readers under three names on a machine with three interfaces -- and
  the drivers' own tasks used a short word (`genet poll`, `wifi receiver`)
  the readers did not. Every one of them now carries the device it serves,
  before the role: `AmiNetXDuo anxgenet rx`, `AmiNetXDuo anxgenet poll`,
  `AmiNetXDuo anxwifipi receiver`, `AmiNetXDuo anxnet pcmcia`; a unit other
  than 0 follows the device as `.1`, a third-party driver appears as it is
  named (`AmiNetXDuo x-surf-100 rx`). A sorted task list groups a card's
  tasks.

- `anxwifipi.device` leaves a multicast group when the stack leaves it. The
  driver's `S2_DELMULTICASTADDRESS` handler compared the command against the
  add command (a copy of the add handler), so every single-address leave --
  the form every stack sends -- built its lookup from the destination field a
  leave does not fill and matched nothing: the group stayed in the firmware
  filter and in the driver's range list until the next boot. Measured on an
  A1200 + PiStorm32 (Emu68): join 239.1.2.3, leave, send 200 datagrams to the
  group with nothing listening -- the driver counted 166 more frames, about
  17 of them background traffic. The join itself works: 291 of 300 datagrams
  in 30 s over Wi-Fi through the joined socket, 494 of 498 over
  `anxgenet.device`. A multicast list the firmware refuses
  (more groups than its filter holds) now falls back to accepting every
  multicast frame with the driver's own range list narrowing it, as brcmfmac
  does; before, the join succeeded in the driver and the frames never came up
  the bus.

- The web console (`httpd -C`) looks at a still screen twice a second, not
  fifteen times. The idle after a pass that found nothing was a multiple of
  the pass's own cost, which on a machine where a pass is cheap is no idle at
  all: an A1200 + PiStorm32 (Emu68) reads and compares a 1024x768x8 VideoCore
  screen in 13 ms, waited 52, and spent 14.6% of itself on a screen nobody was
  drawing on (286 passes in 26 s, nothing found in any of them). The idle now
  has a floor in time that doubles with every empty pass -- 60, 120, 240, 480
  ms, then half a second -- and a pass that found only a tile or two (a shell's
  cursor blinking, a clock's digit) keeps that ladder where it is instead of
  starting it over. Anything the viewer types or clicks still ends the wait at
  once and restarts the ladder at its short end. Measured on that machine:
  14.6% -> 5.6% with windows being moved on the screen; a still screen costs
  two passes a second, 2.6%. Scrolling text on a VideoCore screen is a
  different bill: the profile shows 78% of the machine in rtg.library's own
  software scroll, the console's share of a scroll is 13-20% per viewer at the
  2-3 frames a second its share allows.

- The web console draws the pointer on a graphics-card screen a pixel to a
  pixel. It scaled it by the display database's sprite-to-pixel ratio, the
  chipset's rule, and on a 1024x768 VideoCore screen under Picasso96 the arrow
  came out five times too wide. A card draws the pointer 1:1, so the scale on
  a chunky screen is 1.
- Every task the stack runs is named `AmiNetXDuo <what>` in a task list
  (Scout, Xoper, TaskE): `AmiNetXDuo kernel`, `tick`, `ip`, `rx ip`, `rx arp`,
  `rx ip6`, `dhcp`, `dhcpv6`, `dhcpv6 work`, `autoip`, `mdns`, `stack`,
  `address allocation`, `arexx`, `TCP: handler`, `TCP: session`, `proxy`,
  `httpd terminal`, and the drivers' `genet poll`, `pcmcia`, `wifi unit`,
  `wifi poller`, `wifi scanner`, `wifi receiver`. They were `ThreadX`,
  `ThreadX tick`, `AmiNetXDuo`, `sana2 rx ip`, `NetX DHCP Client`, `mDNS
  Thread`, `anxgenet poll`, `WiFiPi Poller` and so on, one convention per
  source. The four NetX Duo addon names come from `NX_*_THREAD_NAME` in
  `nx_user.h` (fork f2f19bf5); the four WiFiPi ones from `WIFIPI_TASK_*`
  (fork c5920bd). The vertical-blank interrupt server is `AmiNetXDuo tick`
  with its task; the drivers' card interrupt and reset servers keep their
  device names.

## 0.28.8

- TCP sends leave slow start on the first loss, not at the window the peer's
  SYN carried. NetX Duo set the initial slow-start threshold to that window:
  a SYN's window is never scaled (RFC 7323), at most 65,535 bytes, 42,340
  from an Ookla server; RFC 5681 3.1 asks for an arbitrarily high threshold.
  On a 23 ms path with no loss a 60 MB upload had 43 KB in flight after two
  round trips and then grew one segment a round trip: 415 KB and 86 Mbit/s
  after five seconds against a peer window of 660 KB on a 300 Mbit/s link
  (A1200 + PiStorm32, AmiSpeedTest, 2026-09-18). The threshold now starts at
  `NX_TCP_INITIAL_SSTHRESH` (0x7FFFFFFF, `nx_tcp.h`); a loss sets it from the
  flight as before. Invisible on a LAN, where a segment a round trip is a
  segment a millisecond. `test_tcp_slowstart` drives the real handshake
  handlers and the send/acknowledgment path: the flight reaches a 534 KB peer
  window in 13 round trips; the old rule was at 62 segments after 40.

- `anxwifipi.device`: the Raspberry Pi 4's own Wi-Fi behind a PiStorm32
  running Emu68, in `DEVS:Networks` beside `anxgenet.device`. It is the MPL-2.0
  fork of Michal Schulz's WiFiPi.device (`github.com/tinic/WiFiPi.device`,
  branch `gcc16`, submodule `third_party/wifipi`), built by the tree with its
  own name, `$VER` and gates (`src/wifipi/CMakeLists.txt`; the ROMTag is a link
  root and `tools/check-image.sh` proves the chain in the bytes). Against the
  driver Emu68 ships (git 9ac02f7, 2019), on an A1200 + PiStorm32 Lite on a
  5 GHz network: TCP in 29.6 -> 35.9 Mbit/s, out 57, round trips 12.7 -> 6.4 ms
  under load and 51 -> 6.3 ms after a quiet second. What changed in the
  receiver: every queued SDPCM frame is taken per wake-up, not one; a task at
  priority -128 watches the card's line in the SDHCI status register (the
  card's interrupts enabled, the host's IRQ enable not -- the line the SD card
  driver holds is never touched) and wakes the receiver within microseconds;
  writes leave 200 us after they are queued instead of at the next timer tick;
  the idle tick backs off to 2 ms instead of 100; the card's status and mailbox
  are serviced the way brcmfmac does (the upstream `GetIntStatus` cleared
  chipcommon's register, not the SDIO core's); AmiNetXDuo's single-copy
  receive (`RX_DIRECT`/`RX_FILLED`/`RX_LINK_HDR`/`RX_FLAGS`) is offered, so
  every frame is claimed at the device and summed on the way in; nine
  receiver counters answer `S2_GETSPECIALSTATS`. Measured dead ends stay out:
  power save 0 (no change), waking on every write (TX -33 %), the card
  interrupt through gic400.library (its line is the SD card's, one server per
  line). The device needs Emu68's Wi-Fi firmware in `DEVS:Firmware` and a
  supplicant such as WirelessManager (Aminet `driver/net/prism2v2`) to join a
  network; the installer installs it like the other two drivers.

- The web Shell (`httpd -T`) answers a program that reads its window size from
  the console unit -- `ssh` and `htop` run over it, and `More`. The terminal
  handler points the IORequest it returns from `ACTION_DISK_INFO` at a `ConUnit`
  holding `cu_XMax`/`cu_YMax`; with those left unset a client took 80x25 (`ssh`,
  and `htop` then filling only that) or read no rows (`more Work:busybox/mklinks`
  showed "--- More (0%) ---" and a blank page). The size follows a browser resize

- The web Shell (`httpd -T`) no longer forwards a program's `CSI 6 n`
  cursor-position query to the browser; it swallows it. The browser's answer
  crossed the network and landed in the pager's key reads, so `more <file>`
  filled the screen with "--- More ---" on a page-down and Space would not
  page. `More` counts lines on its own when no answer comes.

- The web Shell (`httpd -T`) renders a form feed (`0x0C`) from a program as a
  screen clear and cursor home, the way the Amiga console does; a browser
  terminal treats it as a line feed. `More` clears each page with it, so its
  old "--- More (n%) ---" prompt scrolled into the next page instead of the
  page starting clean.

- The web Shell (`httpd -T`) completes the word before the cursor on Tab, the
  way PowerShell does: the first match replaces the word and further Tabs cycle
  through the rest. Filenames come from the Shell's current directory, and a
  path keeps its directory while only its leaf completes; at the command
  position the commands in every directory C: is assigned to come too. In raw
  mode -- `ssh`, `Ed`, `More` -- Tab still reaches the program.

- The web Shell's top bar switches the terminal colours between the Workbench
  palette (the default) and standard ANSI, remembered per browser. `Echo
  "*e[33m"` is the Amiga's blue on the first and yellow on the second.

- The web Shell (`httpd -T`) keeps its command history across page reloads,
  per browser, and Ctrl-R searches back through it: type to match, Ctrl-R for
  the next older, Enter to accept it, Ctrl-G to cancel.

- The web Shell's bar has a Find (the button, or Cmd-F / Ctrl-Shift-F) that
  searches the scrollback and highlights the match, since a browser's own Find
  cannot see the canvas the terminal draws on. Enter steps to the older match,
  Shift-Enter to the newer.

## 0.28.7

- `NetShutdown` removes the interfaces instead of leaving them attached with
  the link down. Left in place they kept two things alive: the TCP
  connections of the programs that had not let go, suspended in their
  receives until TCP gave up minutes later -- a file-system handler suspended
  that way never saw its dismount (mja65, 0.28.5, smb2-handler: "the Amiga
  then hangs when I try and kill the network share") -- and the slots
  themselves, which the next `AddNetInterface` found and reported as online
  with the old address while nothing could be sent ("network unreachable",
  no address from the next driver until a reboot). The removal resets those
  connections and closes the SANA-II device, so the dismount goes through
  and the next `AddNetInterface` is a real one: on the A1200, share mounted,
  `NetShutdown`, dismount, `AddNetInterface` for both interfaces, DHCP, ping
  and the web Shell all back inside a minute

- `AddNetInterface` on an interface that is already attached but down --
  after `Offline`, or a shutdown that left it -- brings it back up, the way
  `Online` does, and reports the state it then sees; before, it answered
  "online, address x" with the link still down

- `anxgenet.device` hands the GENET back the way a cold boot presents it:
  its stop resets the PHY and restores the RGMII pad control, and its next
  start sets the PHY up again instead of trusting what it left. Running
  Emu68's `genet.device` and then this driver on the same chip gave a link
  that was up and no DHCP address, until a power cycle (mja65, 0.28.5, with
  the two drivers the other way round); on the A1200 the sequence
  anxgenet -> genet.device 3.14 -> anxgenet now comes up with its address
  and its full 910 / 563 Mbit/s

## 0.28.6

- `anxgenet.device`'s idle poller runs only for AmiNetXDuo's own stack. A
  plain SANA-II opener -- Roadshow, AmiTCP -- gets the interrupt path alone,
  the one that had already served Roadshow's 691 MB SMB reads; under
  Roadshow 1.15 with the poller a Fitz transfer took the A1200 off the
  network twice within minutes. The poller's stack is 32 KB, sized for
  another stack's receive hooks as well as this one's

- The web Shell (`httpd -T`) never raises a DOS requester on the machine's
  screen. A command typed from a browser naming a volume that was not
  mounted -- `Copy SMB0:file TO RAM:` after the share had gone -- put "Please
  insert volume SMB0:" on the Workbench in front of the owner, blocked that
  Shell behind it, and waited for a hand at the keyboard; the remote user saw
  only a session that stopped answering. The Shell's process now refuses
  requesters (`pr_WindowPtr` = -1): the same command fails with the ordinary
  error, and everything it starts inherits the refusal

## 0.28.5

- `anxgenet.device` delivers without an interrupt whenever the machine is
  free to take it: a task at the lowest priority watches the receive ring for
  half a millisecond after a frame last came or went and runs the service
  pass itself the moment one is there, so a reply lands microseconds after
  its last byte; a stream leaves the poller its gaps and the interrupt
  delivers as before when the gaps do not come, and a CPU-bound task above
  it simply starves it back to that. On the A1200 + PiStorm32, on top of the
  timeout change below: a Fitz share read 26.5 -> 31.6 MB/s, iperf in
  832 -> 910 Mbit/s, out 541 -> 564; in a ten-second receive run half the
  frames arrived with no interrupt at all

- `anxgenet.device` answers a request four times sooner. Its receive
  interrupt waited 2 ms for a batch of 32 frames to form, and a reply shorter
  than that -- a ping, a DNS answer, a file server's 32 KB read -- sat the
  whole 2 ms in the ring; a Fitz share read on the A1200 + PiStorm32 ran at
  11.8 MB/s (one 32 KB request in flight, 2.7 ms each) and a ping came back in
  2.3 ms. The wait is 500 us: the same read 26.5 MB/s, the ping 0.83 ms; a
  stream still fills its 32-frame batch first, receiving 832 Mbit/s against
  896 and sending 541 against 619 (an acknowledgment batch is now smaller)

## 0.28.4

- `dist/make-dist.sh`'s shipping check reads the commands the build system
  built (`tools.manifest`, written by `src/tools/CMakeLists.txt`) instead of
  scanning the build directory, where a reused tree keeps the binaries of
  commands the source no longer has: `ActivateAmiNetXDuo`, gone in this
  release, read as "built but ships nowhere"

- A lost segment no longer costs a sender the rest of its transfer. The
  fast recovery counted a hole the peer had described (SACK) as data in
  flight, so it was filled one segment per acknowledgment, each a round trip
  behind the receive coalescing, and every partial acknowledgment of a
  coalesced batch resent segments the next acknowledgment in the same batch
  already covered; one drop in ten thousand ran an A1200 + PiStorm32 send
  at 63 Mbit/s out of 640, and one run in thirteen to a busy peer collapsed
  that way on its own. The fork now takes what lies below the peer's blocks
  as lost (RFC 6675), sends the hole under the congestion window as each
  duplicate acknowledgment moves a block, resends nothing twice in one
  recovery, and resends nothing on a partial acknowledgment from a SACK
  peer that reports no block. Same A1200, segments dropped at the peer:
  1 in 10,000 63 -> 537 Mbit/s, 1 in 1,000 162 -> 178, 1 in 100 23 -> 26,
  clean unchanged; `tests/netstack/host/test_tcp_lossrecovery_host.c`
  holds the captured scenario
- `httpd` reads a request body 16 KB at a time, not 512. The WebDAV PUT sink
  read the body into a 512-byte stack buffer and `Write()` it to disk a
  `recv()` at a time -- two dozen socket reads and two dozen DOS packets per
  receive window, so the socket drained slower than it filled and the window
  sat at zero half the time. On a real A3000 an upload to `Ram Disk:` held
  ~1.3 Mbit/s no matter the link (wifi and wired alike, confirmed by a
  sender-side capture: no loss, RTT fine, the receiver just could not drain).
  The buffer is a 16 KB static now -- one read and one write clears the
  card's 8-segment window -- and the same upload runs at **3.4 Mbit/s, 2.5x**,
  close to the stack's own receive ceiling; the bytes are identical. A
  counted (`Content-Length`) body still reads no further than its end; a
  chunked body's read stays bounded to what the pipelined-request buffer can
  hold

- `anxgenet.device` has the chip write the TCP checksum of a frame on its
  way out (the TBUF's 64-byte transmit status block, TBUF_CTRL 64B_EN, set
  outright and cleared at stop like the RBUF's): the library puts the
  pseudo-header sum in the field and flags the write, under a new private
  buffer-management tag (`ANXD_S2_TX_CSUM`, `include/aminetxduo/anxs2ext.h`)
  the device answers; a device that leaves the tag alone is never sent a
  flagged write, and every other card keeps the fused copy. The frame sits
  two bytes into its transmit buffer so both sides of the copy are longword
  aligned. A1200 + PiStorm32 iperf out to a 1 Gbit peer: 337-340 -> 359-361
  Mbit/s; the peer counted 0 checksum errors over 1.4 million segments and a
  61 MB file arrived with its md5

- `anxgenet.device` pushes its ring pages to memory with a plain call, not
  through `Supervisor()`: on Emu68 the trap alone is 1.5 us and the page push
  behind it 0.2, and the emulator executes `cpushp` from user mode. The
  attach probes exactly that, one page of its own memory under the task's
  trap handler, and keeps the `Supervisor()` entry where a privilege
  violation is raised (`NetDevStats`: "page push without the trap"). Per
  transmitted frame 3.3 -> 1.1 us; A1200 + PiStorm32 iperf out 359-361 ->
  460-462 Mbit/s, in unchanged (883-886, 64 KB reads), 61 MB each way with
  its md5

- `anxgenet.device` sets the receive-buffer registers it depends on instead
  of or-ing its bits into whatever the previous driver left there, and puts
  them back when it stops. Those two registers survive the chip's resets
  and a warm reboot, so a driver that ran before -- one that uses the
  64-byte status block -- left the next one reading the block as every
  frame's Ethernet header: link up, "unknown types" climbing, DHCP never
  answered. Reproduced on the A1200 on 2026-09-17 after a warm reboot from
  a test build; it is the shape of the report from a PiStorm32 Lite where
  `genet.device` had run before `anxgenet.device`
- `anxgenet.device` signals the stack's reader once per burst only when
  the reader is not already holding that signal, and takes no interrupt
  mask of its own for the reply list (every caller already holds one): the
  two were a 14 us trap pair per burst on Emu68. A1200 + PiStorm32 iperf
  in: 870 -> **898 Mbit/s** (64 KB reads), 730 -> 763 (4 KB); out 337-340

- `iperf` reads and writes 64 KB at a time by default, from 4 KB (`-l`
  still sets it). The stack was faster than the tool measured: A1200 +
  PiStorm32, the same library and driver, 730 Mbit/s in with 4 KB reads
  against 870 with 64 KB

- `anxgenet.device` takes the receive checksum from the chip: the RBUF's
  checksum block sums each frame from the end of its Ethernet header into
  a 64-byte status block in front of the frame, and the driver reads it
  there -- and the frame's length and status too, instead of a register
  per frame -- so the copy into the stack's buffer is the plain movem copy.
  Equal to the software sum for 1.18 million of 1.18 million frames on the
  A1200. iperf in from a 1 Gbit peer: 787 -> **870-875 Mbit/s** (64 KB
  reads), 659 -> 730 (4 KB reads); every frame still verified, 0 checksum
  errors; out unchanged

- TCP congestion avoidance grows the window by the bytes acknowledged
  (RFC 3465): one segment once a window's worth is in, the remainder
  carried, instead of `MSS*MSS/cwnd` on every acknowledgment. The same
  growth, one segment a round trip, without a division per ACK -- on the
  68000 build that was a subroutine, 1.7% of the A1200's transmit profile

- `WaitSelect()` keeps its timer.device request outstanding across calls
  instead of sending and aborting one per call: it is reaped on entry,
  cancelled only when the next wait wants an earlier deadline, and
  re-armed for the remainder when it fires early. On Emu68 each of the
  three requests was a trap; iperf's non-blocking loop paid them on every
  turn of the receive window. A1200 + PiStorm32, same driver, back-to-back
  boots twice: in 610-638 -> 651-659 Mbit/s (64 KB reads), out 315-332 ->
  326-343; emulated X-Surf 100 and A2065 unchanged

- `anxgenet.device` copies and sums a received segment with the stack's
  movem form of the loop (src/net68k, its 68020 arm) instead of a C loop
  with a carry test per longword: on Emu68's JIT that loop cost 4.3 us a
  frame against a 0.4 us copy, two thirds of what the driver spent on a
  frame. A1200 + PiStorm32, iperf in from a 1 Gbit peer: 593 -> **787
  Mbit/s** (64 KB reads), 590 -> 659 (4 KB reads); every frame still
  verified in the driver, 0 checksum errors; out unchanged. A measurement
  build (`-DGE_PROBE_ST`) times the driver's receive phases on the Pi's
  system timer and reports them through `NetDevStats`

- A connection accepted across a long path grows its receive window the way
  one this end opened does: the SYN cache times its own handshake, SYN-ACK
  out to ACK in, on the E-Clock, and the accepted socket settles for that
  round trip. Nothing is measured across a retransmitted SYN-ACK, from a
  cookie, or before the timer is up, and such a socket keeps the LAN window.
  A1200 + PiStorm32 receiving from a peer through an emulated 300 Mbit,
  26 ms link: 42 -> 278 Mbit/s (window 184 KB -> 1 MB), 0 retransmits;
  LAN unchanged
- `anxgenet.device` takes Forbid() around a write, not Disable(): its
  interrupt only reclaims finished frames and stands off while a task is
  mid-transmit, so the trapped Disable() pair -- 5.5 us on Emu68 per frame
  against a 0.4 us copy, a fifth of the transmit path -- is taken only when
  the ring is full and the write joins the unit's list. A1200 + PiStorm32
  iperf out: 275 -> 323-333 Mbit/s to one peer, 283 -> 357 to another; in
  unchanged, 0 transmit errors over a 25 s bidirectional run.
  `anxnet.device` is untouched
- `https://` downloads from a server that sends 16 KB TLS records -- nginx's
  and OpenSSL's default -- completed at last. `tls.library`'s packet pool held
  8 blocks, sized for one 10 KB handshake flight; but nx_secure keeps every
  block of an incoming record queued until the record is whole
  (`nx_secure_record_queue_header`) and then allocates a SECOND chain from the
  same pool for the decrypted plaintext, so a 16 KB record needs ~7 blocks of
  ciphertext and ~7 of plaintext at once. The pool ran dry mid-record,
  `_nx_packet_allocate` blocked with nothing to free, the receive window
  pinned at zero, and the transfer was RST. On a real A3000 (X-Surf 100) every
  such download died at ~128 KB with zero body bytes; a 512 KB file now
  arrives byte-perfect. The pool is sized for one maximum record each way, the
  ciphertext side counted at the MSS since a window we have driven small draws
  one segment per block. Only servers using small records (many CDNs) ever
  worked before. `tls.library` is unchanged in size; the per-connection pool
  grows from about 21 KB to 74 KB, freed at `TLSClose`. `tools/ci.sh` runs the
  host `tls_packet_pool` test, which now pins the full-record contract

- `bsdsocket.library`'s `memcpy()` is net68k's `movem.l` copy again. Every
  `-flto` build up to 0.28.3 linked libc's instead: GCC emits the `memcpy`
  calls after the archives are scanned, the linker rescans only libc, and
  the 68000 libc's `memcpy` copies a byte at a time whenever a pointer is
  not longword aligned. Profiled on a real A3000 (25 MHz 68030, X-Surf 100),
  `fetch http://` of 24 MB at 3.06 Mbit/s: 18.3% of every sample on that
  byte loop, in the `recv()` copy, CPU 98% busy, idle 1.8%. The link names
  the symbol (`-Wl,-u,_memcpy`), `tools/check-memcpy-hook.sh` reads the map
  in every cross arm. Library 12 bytes smaller. Measured on that A3000 with
  only this change: `fetch http://` 3.06 -> 3.87 Mbit/s, the copy 18.3% ->
  8.3% of the CPU; iperf 4.15 receive / 3.22 send unchanged, its 4,096-byte
  aligned reads never took the byte loop
- A socket may keep a round trip's worth of segments in flight when it
  sends: an eighth of the pool, 513 on a machine with 4,096 packets, where
  it was pinned to the 32 writes the SANA-II ring holds. A write that finds
  the ring full waits in the stack's own queue, in order, and the completion
  that frees a slot launches it; before, it slept a 20 ms tick. A1200 +
  PiStorm32 through `anxgenet.device`, iperf out: 180 -> 275 Mbit/s on the
  LAN; through an emulated 26 ms path 12.2 -> 198 Mbit/s. `ShowNetStatus`
  counts the writes that waited and the ones a full queue dropped
- `DEVS:` is redirected into `AmiNetXDuo:Devs` only for a file or drawer
  that is there. A self-contained installation whose interface files were
  written into the system's `DEVS:NetInterfaces` before it (both bench
  machines) had every interface answer ENOENT, the drawer having Networks
  and Internet but no NetInterfaces

- A socket that connects across a long path (a 10 ms round trip or more)
  may grow its receive window to 1 MB, from 262,144: the window is the
  transfer rate there, and 262,144 over 26 ms is 80 Mbit/s whatever the
  link. The card's ring no longer caps it on a gigabit card over such a
  path -- the far link paces the data, the card drains at wire speed -- and
  on a machine whose pool is 2,048 packets or more TCP receive may take half
  the pool instead of an eighth, so one download beside the web shell's
  connection gets the whole megabyte; a socket the peer has finished with
  no longer counts against the next one's share. Gigabit LAN sockets keep
  262,144, 10 and 100 Mbit cards keep everything as it was. A1200 +
  PiStorm32 downloading through an emulated 300 Mbit, 26 ms link: 47 -> 272
  Mbit/s (window 184 KB -> 1 MB); AmiSpeedTest over the real WAN 70 -> 96
  Mb/s to a server 27 ms away. An accepted socket still settles for the
  LAN: it has no handshake this side timed

- A self-contained installation is LAST in `LIBS:`, `C:` and `DEVS:`, not
  first. `ActivateAmiNetXDuo` is gone; the managed block is the three
  `Assign ... ADD` lines AmiTCP and Miami wrote, and the drawer answers only
  for what the system does not have. The head of a multi-assign is where
  every other installer's `Copy foo LIBS:` lands and what `Dir C:` and
  `DEVS:Networks` show, and the drawer was that head from 0.26.5
- What selects the stack is `S:Network-Startup`. In the drawer layout it
  runs `AmiNetXDuo:C/AddNetInterface`; every command opens
  `PROGDIR:/Libs/bsdsocket.library` and `tls.library` before the name
  through `LIBS:`; `bsdsocket.library` opens `AmiNetXDuo:Libs/usergroup.library`
  before the system's; once one stack's library is in memory every later
  open gets it. `httpd` started from the drawer's block is named through the
  assign too
- The installer refuses the drawer layout while `LIBS:` already has a
  `bsdsocket.library`, naming its version and changing nothing: last in
  `LIBS:`, the drawer's would never run. The system layout, which renames
  that library to `.old`, is the answer on such a machine. The drawer's own
  library, reached through `LIBS:` on a machine that already has this
  layout, is told apart by checksum, so a reinstall into the drawer goes
  ahead
- The library and the commands read and write `DEVS:NetInterfaces` and
  `DEVS:Internet` inside `AmiNetXDuo:Devs` when that drawer exists, and in
  `DEVS:` as before when it does not. With the drawer last, a Roadshow
  machine's own `DEVS:NetInterfaces` hid the drawer's. `tls.library` still
  keeps its session cache at `DEVS:Internet/tlssessions` through the assign
- A connection accepted on a gigabit link gets the receive window the
  policy already gave one this end opened: the SYN-ACK's window scale is
  now derived from the window the socket may grow to, not the one it
  starts with. Since 0.28.0 an accepted socket negotiated scale 1 from its
  100,352-byte opening window, the grown 262,144 was not expressible in it,
  and every inbound transfer to a server on this machine -- iperf, `httpd`,
  scp in, an ssh session's output -- ran at 100 KB in flight for its whole
  life. A1200 + PiStorm32, iperf in: 522 -> 575-588 Mbit/s from a 1 Gbit
  peer, receive-window-limited still, 0 retransmits; out unchanged
- `anxgenet.device` states what its ring holds as 128 full frames, not
  128 x 2 KB buffers: the opener counted a third more segments than
  there are buffers and advertised 248 KB against a 128-frame ring. 184 KB
  now. Measured against a peer on a 10 Gbit uplink through a 1 Gbit switch
  port: 248 KB in flight lost frames in the switch every burst (240-404
  Mbit/s, 90-256 retransmits a run), 184 KB none (575-579)

## 0.28.3

- The ThreadX port's critical section reads `SysBase` from the library's own
  fast RAM instead of location 4: on an A1200 location 4 is chip RAM, behind
  a PiStorm32 a bus cycle through the emulator, and NetX Duo enters a
  critical section about a dozen times per segment. Two of the five chip
  accesses per entry/exit pair are gone; `TDNestCnt` and `AttnResched` stay
  where Exec keeps them. A1200 + PiStorm32 iperf out 130 -> 205 Mbit/s,
  in 412 -> 522. `bsdsocket.library` +2,252 bytes (a long absolute load
  per site, was a short one)

- `scp` closes the file it was writing (or reading) when Ctrl-C ends a
  transfer. It exited with the descriptor open, and AmigaDOS kept the file
  "in use" until a reboot

- `PRIORITY=` in an interface file (Roadshow's keyword; `PRI` too): -128 to
  127, 0 when left out. When more than one interface could carry a packet
  -- two cards on one subnet, two routers each offering a default -- the
  higher PRIORITY carries it; equals keep attach order, an offline
  interface is skipped and the next best carries the traffic until it is
  back. IPv4 routes, the default gateway's binding and IPv6 (on-link and
  default routers) all follow it; `ShowNetStatus` shows it. On an A1200
  with a PCMCIA card as eth0 in slot 0 and the PiStorm32's own Ethernet
  brought up second, a new connection left through the 3c589 at 8.3
  Mbit/s; with `PRIORITY=5` in the GENET's file it leaves through the GENET
  at 130, comes back through the 3c589 while the GENET is offline, and
  AmiSpeedTest through the default gateway runs at 63 Mb/s with both cards
  up
- `httpd -C`: a 16-bit screen is packed by the pixel. PackBits on the
  console's RGB565 format counts two-byte pixels, so a flat area is a run
  where by the byte it was two alternating values and never one. A
  1280x720x16 Workbench on a real A3000 (25 MHz 68030, ZZ9000) went out as
  1.82 MB of raw tiles after 18 s of encoding; it is now 150 KB, the first
  band is on the wire 2.3 s after the page opens and the whole screen in
  7.4 s. Packing also gives up on a tile whose first quarter has no run in
  it, so a photograph is sent raw without the two full passes that
  proved it. The browser page and the encoder ship together; an old page
  cached against a new server misreads the tiles, so reload it

- `httpd -C`: the first pass of a session, and the first after the screen
  changes shape, goes out in bands, so the top of the screen is visible
  while the rest is still being read

- `httpd -C` looks at a screen nobody is drawing on less often the longer
  it has been still: a pass that found nothing is followed by up to four
  passes' worth of idle, never more than two seconds, and anything from
  the viewer ends the backoff at once. On the A3000 above a pass over the
  card's 1.84 MB costs a second of reading and comparing, and the idle
  console held 72% of the machine; it now settles under 25%

- `httpd -F`, and every file the server sends: a file is read 32 KB at a
  time into a buffer of its own instead of 2 KB into the header buffer.
  On the A3000 a download off the CF card went 117 -> 330 KB/s and one
  from RAM: 247 -> 399 KB/s

- `httpd -T`: the Shell no longer hangs on 3.2's `Dir`. It asks the window
  its size by writing to Output() and reading the answer back from the
  same handle, as any console lets it; the terminal's handler served a
  read on the output handle from the output ring, where no keystroke ever
  arrives. A read is keystrokes and a write is the screen whichever of
  the three handles carries it now

- `httpd` started on the dual-stack wildcard printed whatever the stack
  held where the `-T` and `-C` lines name the machine's address; it now
  prints the host's own address

## 0.28.2

- The packet pool is sized from the fastest memory the machine has, not
  from all of it: the Fast RAM Exec lists at its highest priority, summed
  across headers at that priority. On the A3000 above that is the 12 MB of
  motherboard RAM (481 packets) instead of 268 MB (the 4,096 cap), and the
  block stays free for what loads after the network; a machine with one
  kind of memory gets the pool it always did. `ANXDPOOLPACKETS` still
  overrides

- `SetEnv ANXDPOOLPACKETS <n>` sets the packet pool's size outright (16 to
  4,096; `ShowNetStatus MEMORY` shows what it is and the fewest ever
  free). For a machine whose memory is not all one speed: an A3000 with
  12 MB of motherboard RAM ahead of the ZZ9000's 256 MB computed a
  4,096-packet pool of which 93 were ever used, filling the fast block,
  and everything loaded after the network ran from the Zorro III card's
  RAM, which a 1 MB read timed 26% slower. `ANXDPOOLDIV` is documented
  beside it

## 0.28.1

- Transmit completions on our own drivers cost no reply: a `CMD_WRITE` to
  `anxnet.device` or `anxgenet.device` goes out `IOF_QUICK`, the driver
  finishes it inside `BeginIO()` and posts nothing, and the stack hands the
  slot back on the spot instead of reaping a `ReplyMsg()` (a `Disable()`
  pair, two traps on Emu68) per frame. Third-party drivers are never offered
  the flag. Emulated X-Surf 100 iperf out 20.9 -> 21.5 Mbit/s, A2065 3.35 ->
  3.40, receive unchanged

- `iperf` reads the clock every eighth transfer, was twice per 4 KB: on an
  A1200 + PiStorm32 a `ReadEClock()` is two traps and six CIA bus cycles,
  22 us, and the tool spent 11% of a send profile and about a third of a
  294 Mbit/s receive in it. The byte target is still checked per transfer
  and a paced UDP sender still reads it per datagram

- **The X-Surf 100 on a real A3000 (25 MHz 68030).** A TCP window of
  100,352 bytes into a 13 KB receive ring: 42 overruns and 42 chip resets in
  ten seconds, 2.8 Mbit/s received. Now the driver answers what its card
  holds from the wire (`ANXD_CMD_RX_CAPACITY`) and the socket's window stays
  inside it, 8 segments on that card; the overwrite recovery is the DP8390
  datasheet's, which keeps the ring and resends the cut-off transmit, not a
  chip reset that threw away every frame and every queued write. Vendor
  drivers whose hardware is known are capped by name, and `RXBUFFER=` in
  the interface file sets the number by hand. `NetDevStats` shows
  "Interrupts claimed" beside the vertical-blank polls. The X-Surf 100's
  station address is read through the 16-bit port: through the 32-bit
  window a warm card answered A4:A6:A3:AC:28:CD for 28:CD:4C:FF:F2:A6, and
  came up on another address. Then the profile of that machine: the mDNS
  thread was 9% of the CPU during a transfer, decoding and caching every
  other machine's announcements on the LAN, and now caches a response only
  while a lookup or browse is open or the record carries one of this
  machine's own names; the window fit applied to an accepted socket at last
  (it read the segment size from a field only a connecting socket fills);
  a ring-sized window announces every two segments instead of parking the
  sender on the delayed-ACK timer at every edge; and the driver's register
  accesses are one table lookup each where they were two calls. Measured
  with iperf on that A3000: received 2.6 -> 3.5 Mbit/s, sent 1.7-2.3 ->
  2.8, two overruns in a minute of transfers where there were 38 in five
  seconds. The machine's limit is now the CPU: of every 3.9 ms a segment
  costs, 0.6 is the Zorro II port copy and the rest is the stack and the
  copy to the application. And Zorro III mode on a 68030, where the
  card had failed its buffer test ("$0002: $49 written, $54 read back":
  the port's first word served again from the data cache): before
  attach the driver asks the chip whether reads are honest and, if not,
  marks the board's 16 MB block cache-inhibited through a free
  transparent-translation register, or turns the data cache off for as
  long as it holds the board when neither is free or memory shares the
  block; CheckNetDevice reports which. On that A3000 (Buster -06) Zorro
  III now attaches through TT0 with the data cache on: 3.9 Mbit/s in and
  3.0 out, from 3.5 and 2.8 in Zorro II

## 0.28.0

- **Receive offload (GRO).** `anxgenet.device` verifies each IPv4 and
  IPv6 frame's header and TCP or UDP checksum itself, from the sum its copy
  already produced, and marks a TCP segment that continues the one before
  it (same stream, next in-order bytes, same acknowledgment, window and
  flags). The stack skips its own checksum pass on a verified frame and
  chains continued segments into one delivery of up to sixteen frames, the
  receive side of a large-receive offload, for IPv4 and IPv6 alike. On the
  A1200 + PiStorm32, iperf into the Amiga: 142 -> 186 Mbit/s, no
  retransmissions; a 20 MB upload over IPv6 arrives byte for byte. The two
  SANA-II extensions that carry it, `ANXD_S2_RX_FLAGS` and the VERIFIED and
  CONTINUES bits of `RX_FILLED`'s flag byte, are published in the Developer
  drawer as `include/aminetxduo/anxs2ext.h` for any driver to implement.
  VERIFIED is negotiated independently, so a driver can add stateless
  checksum verification without flow tracking or GRO; CONTINUES is requested
  only by a GRO build. `anxnet.device` also reports VERIFIED, without flow
  state or GRO, when its EL3 or word/long NE2000 direct drain has already
  accumulated the checksum. `NetDevStats` shows the verified frames, the
  continuing frames, the runs, the largest burst and the frames
  that found no read posted. Build options
  `AMINETXDUO_RX_CHECKSUM_OFFLOAD` and `AMINETXDUO_GRO`, both on by default

- On a gigabit link the stack posts 128 reads per stream reader, the size of
  the GENET's receive ring, where every card had 32; a 10/100 card keeps 32
  and the slots are allocated to what was planned, so no other machine pays
  for it. The driver empties its ring in one pass, and a burst longer than
  the reads posted lost its tail with no error but the driver's new counter:
  36-frame bursts against 32 reads cost 685 frames and 632 retransmissions
  in one ten-second transfer. `IPREQUESTS` may now ask for up to 128

- Transmit through `anxgenet.device`, A1200 + PiStorm32, iperf out of the
  Amiga: **65 -> 107 Mbit/s**, receive 270 -> 294. Four things: the driver
  retires finished transmits when asked, before a write is queued behind a
  ring that only looked full; one interrupt-disable per write instead of
  two, since the copy is cheaper than the mask on Emu68; no `GetMsg()` per
  send when nothing has completed (one lock-free test, one splice when it
  has); and the receive interrupt coalescing timeout is 2 ms instead of
  500 us, now that the read queue holds the longer bursts -- a lone frame
  waits at most 2 ms, and the acknowledgment stream of a transmit costs a
  quarter of the interrupts it did

- The receive path pays Exec once per burst instead of three times per
  frame, which on a PiStorm32 is the difference between 202 and 270 Mbit/s:
  `anxgenet.device` replies a burst's completed reads together (one list
  operation and one signal per port), the stack takes its reply port's whole
  list in one step instead of a `GetMsg()` per frame, and re-posts the
  burst's reads with one `ANXD_CMD_READ_BATCH` (`anxs2ext.h`) instead of a
  `BeginIO()` each. Emu68 traps every interrupt-disable and signal at about
  5.5 us. Batched replies, the batched re-post and the poll are GENET-only
  (its ring holds frames while the reads are away); a classic card declines
  the batch and the poll (`S2ERR_NOT_SUPPORTED`) and gets every read back at
  once, as before -- posted late, the emulated X-Surf 100 received 24-26
  Mbit/s where it receives 39-41. The common port drain is shared. A1200 +
  PiStorm32, iperf into the Amiga: 202 -> 241 (replies and the port) ->
  **272 / 272 / 269 Mbit/s** (re-posts), no frame lost

- `anxgenet.device` hands the GENET back in its power-on reset state when it
  stops (receive buffer and MAC through their resets, filter off, interrupts
  masked), so a warm reboot into `genet.device` 3.14 finds the chip as a
  cold boot would. Twice today 3.14 came up after such a reboot with the
  link up and no DHCP request reaching the wire until it was removed and
  re-added; three warm-reboot cycles under traffic now give it its lease
  every time

- `anxgenet.device` keeps a burst's tail in its receive ring when the
  stack's reads have run out, instead of dropping it: a unicast frame waits
  there for the reader to catch up (at most 100 ms), a broadcast is dropped
  as before, and the stack asks the driver for what it holds at the end of
  every pass over its reads (`ANXD_CMD_RX_POLL`, `anxs2ext.h`; any driver
  that does not know the command is asked once). With only 16 reads posted
  the transfer still runs at 175 Mbit/s without a lost frame; with the
  normal 128 and the 262,144-byte window, **202 Mbit/s** (186 before). Two
  more `NetDevStats` records: passes held, and frames left waiting

- The Raspberry Pi 4 GENET core is its own driver, `anxgenet.device`
  (24,688 bytes; `DEVICE=anxgenet.device`, `UNIT=0`). `anxnet.device` is
  back to the Amiga cards, 48,064 -> 41,480 bytes. The installer puts both
  in `DEVS:Networks`; `CheckNetDevice DEVICE anxgenet.device` reads its probe
  record

- A TCP socket settles its receive window when its handshake completes:
  262,144 bytes on a round trip of 10 ms or more or on a gigabit link,
  unchanged otherwise. AmiSpeedTest download on the A1200 + PiStorm32 9.4
  -> 25-72 Mb/s. The packet pool clamp is 4096 packets, was 512; a machine
  with 8 MB or less is unchanged

- `NetDevStats` ships in C:, 6,132 bytes: every SANA-II counter and named
  record of any driver

- **`anxnet.device` drives the Raspberry Pi 4 / CM4's own Ethernet behind
  a PiStorm32 running Emu68: card type `genet`.** The GENET v5 MAC is found
  through Emu68's device tree (`devicetree.resource`: register window,
  interrupt, station address, PHY), its interrupt arrives through
  `gic400.library`, and the BSD-licensed NetBSD `bcmgenet` register
  sequences drive it. Rings of 128 receive and 32 transmit 2 KB buffers in
  fast RAM, one cache operation per burst, not per frame, transmits
  kicked as they come. Cache maintenance is the 68040 page push, which
  Emu68 runs as a range operation (1.7 us) where `CacheClearE()` is a whole
  cache (43 us clean, 290 us under traffic). A `ColdReboot()` patch and a
  keyboard reset handler stop the DMA before a warm reboot. On an A1200 +
  PiStorm32-lite, Emu68 1.1.0-beta.1: iperf RX 123 Mbit/s, TX 65, SMB2 read
  of 691 MB 67 s (10.3 MB/s); genet.device 3.14 on the same machine 66, 29
  and 120 s. Shipped as `DEVICE=anxgenet.device`, `UNIT=0` (above); the
  `CARD=genet` row of `anxnet.device` it began as is gone. `CheckNetDevice`
  reports the tree's answers, the PHY identifier
  and whether the engine was still running from before the reboot. Going
  offline or rebooting leaves both rings' pointers and indices at zero:
  genet.device 3.14 takes the producer index as it finds it, and after a
  128-descriptor ring it was looking 142 descriptors away from the frames.
  The receive copy carries the checksum, one pass over the payload instead
  of two; coalescing 32 frames / 500 us (750 us: RX 117 / TX 69, 1 ms:
  112 / 73)

- **`NetDevStats`** prints every counter a SANA-II unit keeps -- the
  standard block and the driver's own named special statistics -- for any
  driver, `DEVICE`/`UNIT`/`CARD` optional. `ShowNetStatus` shows the seven
  it has names for

- The X-Surf 100 and X-Surf 500 (AX88796B) run with IEEE 802.3x flow control
  on: the card sends PAUSE when seven receive pages remain instead of
  overrunning and resetting. 28 bytes in `anxnet.device`

- The A2065 and Ariadne receive ring is 16 buffers, 19 ms of back-to-back
  maximum frames at 10 Mbit; it was 8. 30,980 of the 32 KB SRAM in use

- `CheckNetDevice` reports the 3c589's transmit FIFO size, read once at
  attach from an empty FIFO. A real card answers 3068 bytes, two 1514-byte
  frames

- Interface status polling no longer retains a SANA-II pointer across a
  sleep. Removing an interface during a statistics refresh could otherwise
  make the next poll read freed memory

- The public `RemoveInterface()` vector now performs both its name lookup and
  removal on the library's 64 KB worker, under the same master lock as the
  other interface changes. It no longer runs a SANA-II driver on a Shell's
  stack or races a reusable interface slot

- Minimal and micro builds keep eight SANA-II transmit requests per interface,
  saving 2,832 bytes for each attached interface. The full build retains the
  32-request ring that improved throughput

## 0.27.6

- **`Online genet` after `Offline genet` took the machine down with
  8000 000B.** `genet.device`, the PiStorm32-lite's Ethernet, releases 1.3
  to 3.15: `S2_OFFLINE` destroys the driver's PHY object and `S2_ONLINE`
  then reads through the NULL pointer, in the driver's own task. Seven
  boots of a real A1200, seven gurus, the stack's last logged line the
  `S2_ONLINE` it had just issued. The stack no longer sends that driver an
  `S2_OFFLINE`: its `AbortIO()` returns queued reads, so the readers stop
  without one, the unit stays online across `Offline`, and the `S2_ONLINE`
  at `Online` is the driver's no-op. Every other driver is offlined as
  before

- **`Online`, `Offline` and `RemoveNetInterface` ran the SANA-II driver on
  the Shell's stack.** A link change is 808 bytes of the library's own
  frames to the driver's `BeginIO()`, `Online` is 1228 deep where it calls,
  the vector 884, and a Shell gives a command 4096. The four run on the
  library's own 64 KB process now, the way `AddNetInterface` has since
  0.27. `ConfigureInterfaceTags()` state changes the same

- **A TCP segment `anxnet.device` copied twice went out with no checksum.**
  The transmit checksum fused into the copy was stored in the driver's buffer
  only, and a write the card had no room for is copied again from the
  packet. On a real A1200 with a 3c589 every third frame of a burst was
  lost, 22% of the segments retransmitted, `iperf` at 0.17 Mbit/s; 8.3
  Mbit/s and 0 retransmitted with the checksum stored in the packet as
  well. An NE2000 or A2065 the same once its buffers are full. UDP was
  never affected

- **A 3c589 counted 32 collisions, 32 FIFO underruns and 32 transmit errors
  at start, reset its transmitter for each, and never saw a transmit status
  entry again.** The status byte sits at an odd offset, which a byte read
  through Gayle's PCMCIA window does not return; it is read as the upper
  half of the word beside it now, and the status stack is popped before
  every transmit. 0 of each on the same card

- **`ShowNetStatus` and `netstat` show the card's own transmit trouble:**
  collisions, FIFO underruns, chip resets, transmitter watchdog resets and
  the chip's transmit error count, from `anxnet.device`'s special
  statistics. A 3c589 was losing 42% of what it sent with every visible
  counter at zero. netstatus version 15

- **Sending from a fast card was capped at eight segments a round trip, and a
  non-blocking sender was never woken by an acknowledgment.** On an A1200
  with a PiStorm32 and `genet.device`, whose round trip is about 5 ms on its
  own, that put `httpd` at 17 Mbit/s and `iperf` at 5.7 where Roadshow sent
  44 and AmiTCP_NG 56. The transmit queue is now sized from the packet pool
  (an eighth of it, never below the old eight, up to the driver's write ring,
  which grows from 8 to 32 requests, Roadshow's default for every driver;
  `SO_SNDBUF` may ask up to 64), and an acknowledgment that makes room posts
  `FD_WRITE` to a writer parked in `WaitSelect()` or waiting on
  `SetSocketSignals`. A 1 MB machine keeps the old depth. Reported as
  "Roadshow has better performance", and it did

- **`SBTC_LOG_HOOK` is answered.** One hook for the machine, handed every
  `syslog()` an application makes as a `struct LogHookMessage`: priority,
  `DateStamp`, the opener's tag, the calling task, the text. What Roadshow's
  `NetLogViewer` installs. Not called under `Forbid()`, from the tick, or
  from itself. `SBTC_LOG_FILE_NAME` reads as no file and refuses a set with
  `ENOSYS`

- **`IPREQUESTS`, `ARPREQUESTS` and `WRITEREQUESTS` in an interface file now
  set the queue depths.** The two read keys take 1 to 32, over the depth the
  stack plans from the wire speed; `WRITEREQUESTS` takes 1 to 32. Above the
  ceiling is the ceiling, and `CheckNetConfig` says so. The same by tag:
  `IFA_NumReadRequests`, `IFA_NumARPRequests`, `IFA_NumWriteRequests`. The
  three were read and dropped, with a note calling the depths fixed

- **Specific routes in `DEVS:Internet/routes` now survive a restart.** `DST`,
  `HOSTDST` and `NETDST` entries with a `VIA` gateway fill the same four-entry
  table as `AddNetRoute`. Routes waiting for a DHCP interface are installed
  when its address arrives; deleting one at run time keeps it gone until the
  next stack start.

- **Existing Roadshow account files now work with `usergroup.library`.**
  `DEVS:Internet/users` and `groups` are read first in Roadshow's native
  ReadArgs-line format. The Unix/AmiTCP `passwd` and `group` fallbacks remain.

- **`ShowNetStatus` could print a `.local` name that was not answering.** An
  mDNS object already contains its configured name before an address record
  exists, and retains it after every collision retry fails. Status now reports
  the system name and an interface's "answering" state only while that enabled
  interface has an announcing or valid A/AAAA record -- the same states the
  responder itself will answer from.

- **`ShowNetServices TYPE ...` could miss a service, and its "More answered"
  warning counted every type.** The library now matches the type; the answer's
  48 entries hold only that type. New selector `NETSTATUS_SERVICES_TYPE`,
  netstatus version 14

## 0.27.5

- **`ShowNetStatus` reported a DHCP machine's `.local` name as unclaimed for
  as long as it ran.** The name answered throughout: 42 of 49 queries, median
  23 ms. The status line now shows it. Reported from an A3000

- **`scp` hung at the unknown-host question.** `/dev/tty` did not resolve, so
  Dropbear read the answer from standard input, which in the `ssh` that `scp`
  starts is the file-transfer pipe. It now reaches the console the command was
  invoked from, the one 0.27.3 gave the password prompt. Reported by mja65

## 0.27.4

- **`httpd -F` serves a file manager at `/files`.** The WebDAV root and the
  browser show every mounted volume under one virtual root.
  Browser-displayable files open inline, including extensionless Amiga text
  such as startup-sequence; binary files still download. Text files can be
  edited directly with line numbers, undo, search and keyboard saving. An ETag
  check refuses a save when the file changed after it was opened. Uploads, new
  drawers, renames and deletion use the same DAV namespace. The self-contained
  page follows the browser's light or dark setting, handles Amiga filename
  bytes, and is about 107 KB compressed. An explicit drawer argument remains
  available for a deliberately restricted share

## 0.27.3

- **`ssh` could wait forever after an unknown-host answer.** Amiga console
  input ends a cooked line with CR, while Dropbear's stdio path drained the
  answer until LF. The client shim now performs the POSIX newline translation,
  so answering `y` advances to authentication
- **`scp` could not authenticate with a password.** Its private `ssh` process
  mistook the SCP protocol pipe for the terminal: it read the password from
  that pipe and wrote the prompt into it. The process hand-off now carries the
  invoking console separately; authentication reads there and sends its prompt
  to the console/error stream without touching file-transfer bytes
- **Ctrl-C could not stop a hung `scp` or a pre-session `ssh`.** The SCP parent
  forwarded the Amiga break signal, but its hosted `ssh` process did not include
  that signal in socket waits; direct `ssh` subscribed only after terminal
  takeover, and a password prompt could sleep inside a blocking console read.
  Socket waits now cancel before an interactive channel exists, the hosted
  client treats a forwarded break as cancellation, and password input polls the
  console while checking for Ctrl-C

## 0.27.2

- **`AddNetInterface` and `Online` returned before DHCP had answered.** An IPv6
  link-local address, a global IPv6 address, AutoIP, or an IPv4 address becoming
  visible is not proof that the DHCP lease, routes and resolver options are
  ready. Both commands now wait for the named interface's DHCP state to become
  `BOUND`; the query also installs pending resolver options before it returns.
  One `TIMEOUT` covers both link-up and DHCP, and `Online`'s default zero still
  means no time limit. A host regression holds DHCP in `WORKING` after addresses
  appear and verifies that neither command's shared wait returns early.
  Reported by mja65, where `Online genet` printed no IPv4 and `sntp` run next
  could not find its server unless startup inserted `wait 3`

## 0.27.1

- **`NetCapture` could not capture on an interface that was up.** It reported
  `no interface '<name>' to capture on` for a card the stack listed, on any
  machine where no capture channel had yet been opened. The interface was never
  registered with the packet filter and nothing reported it. Affects
  `NetCapture` and anything else opening the BPF device

- **The installer named a vendor driver that was not on the machine.** The
  `DEVICE=` line always carried the card's own driver file, so an install with
  no vendor driver wrote a configuration that could not come up. It now writes
  `DEVICE=DEVS:Networks/anxnet.device` and a `CARD=` line for the board. A
  vendor driver already in `DEVS:` still wins
- **An interface that took over another's slot never announced its mDNS
  services.** Removing an interface cleared two of the nine fields the stack
  keeps per slot; the next interface in that slot inherited the rest. The one
  that showed was the "services already registered" flag, so the new interface
  skipped registration and nothing said so. Reached by `AddNetInterface` after
  a `RemoveNetInterface`, and whenever an interface nobody named gives up its
  slot to one somebody did. Removal now clears every field, so the DHCP state
  and last address the new interface compares against are its own

- The `AmiNetXDuo` drawer icon is a picture: a globe on a bus between two machines, with the protocol on a plate under it
- The installer icon is the familiar arrow going into a drive slot, and the `Docs` and `Examples` drawers use the stock Workbench drawer shape
- The example interface files for the Ariadne II, AmigaNet, X-Surf and X-Surf 100 name the drivers those cards ship with: `ariadne_ii.device`, `hydra.device`, `x-surf.device`, `x-surf-100.device`
- The ReadMe and the manual describe the current installer, the three stacks, `S:Network-Startup`, `scp`, `ShowNetStatus EVENTS`, and every interface-file keyword
- **A static interface whose address the stack refused was reported as
  configured.** `nx_ip_interface_address_set()`'s result was thrown away and
  the interface was marked resolved regardless, so a machine with a static
  address that could not be applied came up believing it had one: no error and
  no address. The interface now reports the refusal and is not counted as
  resolved
- **Changing a route's interface reported success and left the route where it
  was.** Adding a route whose interface differs deletes the old entry first;
  the delete's result was discarded. A delete that did not happen left the
  route on the old interface and answered 0
- **TLS session setup no longer continues past a step that failed.** Six
  calls -- the ECC tables, the packet buffer, the remote certificate
  allocation, the SNI extension, the clock, and the certificate callback --
  had their results discarded. The last is the certificate check itself: a
  registration that failed left the handshake running with nothing verifying
  the peer's certificate, and the connection succeeded
- `setsockopt()` answering 0 is a promise the option is in force.
  `SO_REUSEADDR` and `SO_RCVBUF` answered 0 whether or not NetX Duo took the
  value; both now answer `EINVAL` when it did not
- DHCP says when it cannot report. A client whose state-change callback would
  not register took a lease that nothing was told about, and one whose client
  ID was refused sent requests a server keying on it would not match. Both are
  reported, as is each option the server will not be asked for
- A WebSocket handshake no longer answers with a `Sec-WebSocket-Accept` it
  could not compute. `http_ws_sha1()` reports failure and the reply is not
  sent, instead of a digest of whatever was in the buffer
- A listening port that is relisted but not re-armed says so. The next
  connection to it was dropped with no trace at all

- **The installer no longer moves a library aside before it has the
  replacement.** `bsdsocket.library`, `usergroup.library`, `tls.library` and
  `anxnet.device` are copied in under a `.new` name first and swapped after, so
  a copy that fails or is declined leaves the installed file in place. The old
  order left `LIBS:` with no `bsdsocket.library` at all. A leftover `.new` that
  cannot be removed now stops the installer instead of being mistaken for the
  copy staged by the current run

- `AddNetInterface` takes a path as a path. Search order is now the file as
  given, then `DEVS:NetInterfaces`, then `SYS:Storage/NetInterfaces` — the
  Roadshow and AmiTCP_NG order. `AddNetInterface Work:mycfg` previously read
  `DEVS:NetInterfaces` and started a different interface of that name, or
  none. The interface is still named by its file part, as `Online`, `Offline`
  and `RemoveNetInterface` expect. A name that carries a device or a directory
  names one file: if it is not there the answer is "not there", never the
  drawer's file of the same name
- `ConfigureNetInterface` takes `MTU`, `ONLINE`, `OFFLINE`, `UP` and `DOWN`,
  the five Roadshow keywords it was missing. `MTU` is clamped to what the card
  carries and refused under 68 bytes. `DOWN` stops transmitting and leaves the
  device on the network; `OFFLINE` takes it off
- `ShowNetStatus` takes `IGMP`, `MULTICASTROUTING` (`MR`), `ROUTING` (`RT`)
  and `QUIET`, the four Roadshow keywords it was missing. `IGMP` lists the
  multicast groups this machine has joined, which interface each is on and how
  many programs hold it; `QUIET` drops the "What to look at" advice and keeps
  the report and every error
- `NAMESERVER` and `DOMAIN` in an interface file are read, as the last source
  after `DEVS:Internet/name_resolution` and the netdb file. AmiTCP_NG's
  installer writes them there; nothing read them, so a machine migrated from
  AmiTCP_NG came up with no name server and no message. A note says where the
  value came from and where it belongs
- `WaitSelect()` with a timeout, called from a task that did not open the
  library, waited on a signal bit `timer.device` was signalling to another
  task: the timeout never fired, the call sat there, and the opener's own
  `socket()` then returned `ENETDOWN`. The timer belongs to the opener, and a
  task that did not open the base is refused a timeout with `EINVAL`. One base
  per task is what Roadshow's autodoc recommends for this
- **`crypt()` accepted any password for a locked account.** Its failure string
  was `"*"`, the locked-account marker, so
  `strcmp(crypt(typed, salt), pw->pw_passwd)` matched. Failure now returns
  `"*0"`, or `"*1"` when the setting starts with `"*0"`, so it cannot repeat
  the supplied setting
- **Install `bsdsocket.library` and the commands together.** netstatus version
  12 -> 13, library revision 8 -> 9: `NetStatusControl` carries the interface
  file with its path. A 0.27.0 command refuses the call
- Eight vectors wired to an ENOSYS stub reported as implemented in the profile
  matrix (`tests/profiles/lvo-matrix.tsv`). They are the mbuf block and one
  RoadshowData vector; they now read `enosys` in every profile

## 0.27.0

### Interfaces are started, not found

**Upgrading from 0.26.x needs one line in your startup.** A file in
`DEVS:NetInterfaces` is a definition; it no longer starts the interface it
describes. `AddNetInterface <name>` does, from your startup script, where you
can change it. Roadshow starts interfaces from `S/Network-Startup`, AmiTCP_NG
ships the same script, and AmiTCP from `startnet`; none of them opens a network
card from inside the library.

- Opening `bsdsocket.library` opened every interface file in the drawer, up to
  four, whether or not anyone had asked for them. A PiStorm with `genet.device`
  and `wifipi.device` defined brought both up, and the unassociated card took
  an AutoIP address nobody wanted
- The network starts from **`S:Network-Startup`**, the file Roadshow and
  AmiTCP_NG both use. `S:User-Startup` holds one line: `Execute
  S:Network-Startup`. Edit `S:Network-Startup` to add a card, to start every
  definition with `AddNetInterface DEVS:NetInterfaces/~(#?.info) QUIET`, or to
  comment the line out and stop the network starting at boot. An existing
  `S:Network-Startup` is renamed to `S:Network-Startup.old` first
- If the Installer wrote your boot script and you chose networking at boot, it
  already names an interface and nothing changes. If you declined, or added a
  second interface file by hand, put a line in `S:Network-Startup` for each
  interface you want: `C:AddNetInterface DEVS:NetInterfaces/eth0 QUIET`
- Opening the socket library creates a complete loopback-only stack, as
  Roadshow and AmiTCP_NG do, but opens no network driver. Local sockets on
  `127.0.0.1` work immediately, as does `::1` in the IPv6 build.
  `AddNetInterface` or `Online` opens exactly the named physical interface;
  other definitions remain inert

## 0.26.6

### New

- A third stack, **micro**, installs from the Installer's "Micro, one interface"
  choice and lives in `Libs/micro`. It is the minimal stack with the route,
  address-allocation, `getaddrinfo`, netstat-query, out-of-band and ancillary-data
  vectors left out, and one network interface instead of two. DHCP works
- Micro is built for the 68000 alone. Its code is the same code the full stack
  already runs on a 68000; what it drops are the 68020, 68040 and 68060 variants
  it would never select
- Micro holds 212,148 bytes of RAM while it is up against the full drawer's
  426,436: half the stack on a machine that has none to spare
- The Installer quotes memory when it asks which stack to install. Minimal
  holds 166 KB less RAM than full, and micro 43 KB less again

What each drawer costs, in bytes. File sizes are what the archive holds; RAM
figures are code, data and BSS after `LoadSeg`. The two images below stay open
for as long as the machine is up, and `sizeof(AmiNetStack)` is the stack's one
runtime allocation. `usergroup.library` and `tls.library` are opened by the
programs that want them.

| | full | minimal | micro |
|---|---|---|---|
| `bsdsocket.library`, file | 338,216 | 213,916 | **168,548** |
| `bsdsocket.library`, in RAM | 321,476 | 202,228 | **159,308** |
| `anxnet.device`, in RAM | 37,308 | 37,308 | 37,312 |
| `sizeof(AmiNetStack)` | 67,652 | 16,792 | **15,528** |
| **RAM while the stack is up** | **426,436** | **256,328** | **212,148** |
| `usergroup.library`, on open | 7,284 | 7,284 | 7,284 |
| `tls.library`, on open | 195,636 | not installed | not installed |

### Compatibility

- AmiTCP `syslog()`/`vsyslog()` now honors each opener's log tag, `LOG_PID` and
  priority mask, and expands `%m`. Accepted messages reach the serial
  diagnostic sink only in a build with `AMINETXDUO_LOG`, and follow
  `ENV:ANXDLOGLEVEL` there

### Several network cards in one machine

- An interface with no IPv4 address no longer carries the machine's traffic. It
  had address 0 and netmask 0, and NetX Duo asks "is this destination on your
  network?" as `(mask & destination) == network`, so it answered yes to every
  address and took the routes and the default gateway from the interface
  holding the lease. Two cards, the address-less one first in
  `DEVS:NetInterfaces`: every packet left the wrong card, and `ping` of the
  router that issued the other card's lease was 100% loss
- DHCP on several live interfaces no longer lets the last lease or renewal take
  the machine-wide default route. The first interface named to
  `AddNetInterface` owns it; before one is named, the first configured
  interface is preferred. Another live interface carries the default only while
  the preferred one has no usable gateway. Route-file and run-time default
  routes stay authoritative, and the selected interface is kept even when two
  cards share a subnet and advertise the same router
- An unbound IPv4 raw socket asks the routing table which interface to use. It
  was pinned to interface 0, so `ping` could not obey a corrected route. TCP
  and UDP were never affected
- IPv6 was never affected: source and interface selection there is RFC 6724
  (`src/ipv6/ipv6_srcsel.c`), which has no "matches every destination" state

### NFS

- `getdtablesize()` answers 64 again. It answered 256 from 0.24.0, and an
  AmiTCP `fd_set` holds 64, so `select(_rpc_dtablesize(), ...)` -- what every
  Sun RPC client does -- had `WaitSelect` read 32 bytes out of an 8-byte set
- That returned `EBADF` on the first RPC call and surfaced as
  `RPC: Port mapper failure - Unable to receive`. `ch_nfsc` mounts now
- A program that wants a larger table sets `SBTC_DTABLESIZE`, still to 1024
- `usergroup.library` reads AmiTCP 4's own pipe-delimited `passwd` and `group`
  files. An existing AmiTCP user database is used as it stands, with no
  conversion
- A credential query from a task that never opened the library keeps the
  querying opener's session instead of failing. This is how `ch_nfsc` obtains
  credentials for the task it mounts on
- The credentials umask is initialized to 022
- An Amiga raw-LVO regression test shaped like `ch_nfsc`'s own call sequence
  now runs against the library

### Diagnostics

- `netstat -s` reports `unaligned copies`: receive frames a SANA-II driver
  handed over at an odd address. Measured 0 of 21,178 on x-surf-100.device
- Every `usergroup.library` vector logs its entry under `AMINETXDUO_LOG`. A
  CHK exception names no function; this names the vector it happened in

### Building from source

- Eleven parts of the stack become options, each off in micro and on everywhere
  else: `AMINETXDUO_DNS`, `_DHCP`, `_NETSTATUS`, `_ADDRINFO`, `_ROUTING`,
  `_ADDRALLOC`, `_HANDOFF`, `_NETMONITOR`, `_RAWSOCKET`, `_OOB`, `_CMSG`. A
  vector whose option is off answers `ENOSYS`, `EAI_NONAME` or `ENOENT` rather
  than being absent

## 0.26.5

### Compatibility

- Every SANA-II reader again retains its 8 KiB stack floor; measurements from one device no longer reduce stacks used by third-party drivers
- Odd-address SANA-II receive buffers are copied and checksummed in one pass instead of rereading the device buffer
- DHCP and DNS have on-demand private packet pools, so data traffic cannot consume the packets needed for lease renewal or name resolution
- The established capacities of 32 listening ports and a 32 KiB mDNS peer cache are restored
- Resident cost of those restores: `sizeof(AmiNetStack)` grows 42,340 to 67,628 default, 16,064 to 16,776 minimal
- The 24 KiB of that growth is the mDNS peer cache; `AMINETXDUO_MDNS=OFF` recovers it

## 0.26.4

### Compatibility

- DHCP on `genet.device` (A1200/PiStorm32): DHCP task stack restored from 2 KiB to 4 KiB for synchronous SANA-II transmit calls
- DHCPv6 client task stack restored from 2 KiB to 4 KiB: it sends through the same synchronous SANA-II bridge, so a third-party driver's BeginIO runs on it too
- Resident cost of the two stack restores: `sizeof(AmiNetStack)` grows 2 KiB, 40,292 to 42,340 default and 14,016 to 16,064 minimal
- `ch_nfsc` obtains credentials for a task that never opened `usergroup.library`. An unknown task inherits the querying opener's credentials; NFS mounts authenticate again
- `ssh` no longer writes a longword through address zero before `main()`. Both the CLI and Workbench startup paths are repaired
- Every multilib crt0 is checked at configure, at client build, and by `tests/toolchain/test_crt0_gate.py`. An unsafe or unrecognised startup shape is refused
- Locally built toolchains patch newlib to give `__argv` real backing storage
- A self-contained install coexists with another TCP/IP stack. It no longer renames system libraries or `anxnet.device`, creates `DEVS:Internet`, or claims `AmiTCP:`
- `ActivateAmiNetXDuo` selects the private drawer at boot, putting its `LIBS:`, `C:` and `DEVS:` entries ahead of the existing multi-assigns, all of them preserved
- The ixemul fix stays the resident `usergroup.library` hold plus the fallback through an existing `AmiTCP:`; neither mutates the namespace

### Receive

Clean build per arm, both md5s checked before a round ran, order alternated.
Totals are end to end; per-change figures do not sum to them.

| | before | now | |
|---|---|---|---|
| iperf tcp-rx | 5,553,818 | **5,796,608** | **+4.1%** |
| iperf tcp-tx | 2,982,376 | **3,130,634** | **+5.1%** |
| iperf tcp-rx, earlier in the cycle | 5,347,499 | 5,522,706 | +3.0% |
| Fitz write, kbytes/s | 2,541.5 | **2,607.0** | +2.4% |
| Fitz read, kbytes/s | 3,272 | 3,562 | +9.0% |

| change | rx | tx |
|---|---|---|
| TX completion handback takes a compiler barrier, not `Forbid()`/`Permit()` | X-Surf 100 carries bytes both ways on the vendor driver | same path |
| the SANA-II reader stops sweeping 32 read slots per drain to post nothing | +3.16% | +5.30% |
| the LANCE receive buffer starts two bytes in, landing the payload on a longword | +3.09% | flat |
| `le_rint` stops rewriting a descriptor field the chip never writes | none | none |
| CMD_READ reaches its handler without the generic command dispatch | none | none |

- Transmit moved by the reader change alone. The rig's ~4.5 ms acknowledgement sets that floor
- Fitz is application-visible file throughput, not a wire rate. `fitz_read` cannot resolve a few per cent; two sets disagreed in sign
- One A/B settles nothing between one and three per cent. Three null controls on identical binaries read +0.22%, +2.75%, -0.29%

Later in the same cycle, measured with the harness rebuilt around what the rig
can actually resolve: twenty boots an arm, four receive transfers a boot
averaged into one value, the harness itself pinned to one revision so both
arms are measured by the same code.

| | before | now | |
|---|---|---|---|
| iperf tcp-rx | 5,995,824 | **6,076,460** | **+1.34%**, p=0.0012 |

| what it cost to lose | |
|---|---|
| the fused copy-and-checksum, forced off | **-8.7%**, p<0.00001 |

| | |
|---|---|
| unit | the boot, not the transfer: four transfers inside one boot are correlated, and permuting them as independent put this result at p=0.0001 instead of p=0.0012 |
| the fused fill | a card whose receive fill produces no sum has every frame walked a second time; `netstat` prints `summed while filling` against `copy/direct fill` |
| floor | ~1.0% at ten boots an arm; a single five-round A/B settles nothing below three per cent |

## 0.26.3

### Memory a running machine keeps

`bsdsocket.library` and `anxnet.device` are open for the life of the machine.

| | v0.26.2 | now |
|---|---|---|
| Resident allocation, full drawer | 118,868 | **40,292** |
| Resident allocation, minimal drawer | 64,624 | **14,016** |
| SANA-II reader stacks, per interface | 24,576 | 18,432 |
| `bsdsocket.library`, full drawer | 361,360 | 351,300 |
| `bsdsocket.library`, minimal drawer | 233,996 | 224,272 |

Largest reductions, all with the same features built:

| | Saved |
|---|---|
| Half-open connection cache, 512 entries to 32 | 34,768 |
| mDNS peer cache, 32 KB to 8 KB | 24,576 |
| Resolver packet pool, 16 packets to 4 | 7,680 |
| SANA-II reader stacks, 8 KB to 6 KB | 6,144 per interface |
| DHCP and DNS draw packets from the stack's own pool | 5,648 |
| Thread stacks sized to their measured high-water | 4,608 |
| Service-discovery config built only with mDNS | 2,752, minimal drawer |
| Listening-port table, 32 entries to 16 | 704 |

### Install

| | |
|---|---|
| The installer can put the stack in its own drawer (issue #9) | `Assign AmiNetXDuo:` plus `LIBS:`, `C:` and `DEVS:` `ADD` in `S:User-Startup` |
| `S:AmiNetXDuo-drawer` picks that layout with no prompt | any user level |

### Speed

Bits per second, median of five rounds, the comparison point rebuilt in the
same sitting.

| iperf, a2065 | v0.26.2 | now | |
|---|---|---|---|
| Receive | 5,041,231 | **5,401,214** | **+7.1%** |
| Transmit | 2,666,277 | **2,959,056** | **+11.0%** |

A file copy over the Fitz network filesystem: an application, not a
benchmark. The RAM-disk control moved 5,950 to 5,903 and 3,022 to 3,000, so
the delta below is network-side.

| Fitz | v0.26.2 | now | |
|---|---|---|---|
| Read | 531 | **580** | **+9.2%** |
| Write | 477 | **511** | **+7.1%** |

| Where it came from | |
|---|---|
| RFC 1323 timestamps no longer offered | +5.4% and +6.8% read, two sittings |
| A dead byte-count call removed from the readiness sweep | +3.7% receive on its own |
| The reader releases finished writes itself | instead of waking the IP thread |
| The Ethernet header built without calling the copy routine | too small to measure alone |

| Timestamps: what is given up | |
|---|---|
| Twelve bytes of every data segment, and a parse of every segment that arrives | the gain |
| PAWS, against a wrapped sequence number | 2^32 bytes on one connection: about 76 minutes at 938 kb/s, under 20 at 34 Mbit/s |
| RFC 1323 round-trip timing | falls back to Karn's algorithm, which samples once per window and not at all from a retransmit |
| Both ends lose it: it is negotiated | matters on a lossy or high-latency link, not on a LAN |
| `-DAMINETXDUO_TCP_TIMESTAMP=ON` | puts it back |

### Behaviour

| | |
|---|---|
| 16 simultaneously listening ports, was 32 | `listen()` past the last one sets `ENOBUFS` |
| Past the half-open cache, SYN cookies carry the connection | no change to connections in flight |
| `netstat -s` and `ShowNetStatus` no longer print TCP and UDP counters as zeros | both say `not counted in this build` |

### Build options

| | |
|---|---|
| `AMINETXDUO_DNS_PACKETS` removed | the resolver has no private pool left to size |
| `AMINETXDUO_TCP_TIMESTAMP` now defaults to `OFF` | was `ON`; see Speed above |

### Development

| | |
|---|---|
| `tools/check-ram-size.sh` gates the resident allocation | full 40,292 of 41,000, minimal 14,016 of 15,000 |
| The throughput gate runs five rounds at a 12% tolerance | was three at 25%, which a whole campaign could regress through |
| `tests/tools/run-mdns.sh -B` records the wire itself | 27 assertions, was 10 |

## 0.26.2

| Fix | Measure |
|---|---|
| Receive throughput restored (`sana2_rx.c`) | rx 2.02 / 3.74 / 2.94 -> 4.82 / 4.88 / 4.76 Mbit/s; tx 2.65 -> 2.68; spread 85% -> 2.3% |
| Reported regression, A3000 | `anxnet.device` 938 -> 257 KB/s; `x-surf-100.device` 918 -> 252 KB/s |
| Reader blocks only on an empty port | `AMI_SANA2_RX_RUN_MAX` retained as drain batch size |

## 0.26.1

| Change | Measure |
|---|---|
| `AMINETXDUO_LOG` is a build option again, OFF when shipping | `bsdsocket.library` 389,376 -> 361,428 |
| | `usergroup.library` 7,840 -> 7,172 |
| | `tls.library` 195,708 -> 195,568 |
| | `anxnet.device` 38,620, unchanged |
| Fault reporting | event ring, BSS only, printed by `ShowNetStatus` |
| Log build | `-DAMINETXDUO_LOG=ON`; `log` cross arm |

## 0.26.0

**Receive**

| Change | Measure |
|---|---|
| Direct-fill frames carry their checksum | Ariadne II 778 -> 1380 KB/s (+77%); PC Card 950 -> 1262 KB/s (+33%) |
| Receive ring re-armed before delivery | burst of N no longer leaves N reads short |
| Lazy SANA-II transmit completion | bulk reads +2.6 to +6.4% |
| IPv6 extension-header walk | ND no longer costs a full payload pass |
| `iperf` read size | 8192 -> 65536 |

**Fixed**

| Defect | Detail |
|---|---|
| `Offline` left readers running, `Online` refused | 15.5 s, reboot required |
| `S2_ONEVENT` always answered "not supported" | `ios2_WireError` is that command's input, was cleared |
| HTTPS broken in every `tls.library` program | protection mutex never created |
| `netstat -s` leaked the library | 3 exits |
| `ShowNetStatus` reported a non-existent default route | |
| CNet16 PCMCIA refused on warm reboot | NE2000 reset port is register 31 |
| PCMCIA register offset assumed, not read | every config-table entry now walked |
| 64-bit divide, 68000 / 68060 | ~5600 -> ~690 cycles (divisor < 65536), ~1975 (wider) |

**`tls.library`**

| Added |
|---|
| Runs on any `bsdsocket.library` (Roadshow, AmiTCP, Miami) |
| Server handshake: `TLSA_Server`, `TLSA_Certificate`, `TLSA_PrivateKey`, `TLSA_KeyType`. RSA = TLS 1.2, EC = 1.3 |
| ALPN (RFC 7301) |
| SFD + `clib`/`inline`/`proto`/`pragmas`/`lvo` headers in `developer/` |

**Added**

| Item | Detail |
|---|---|
| `scp` | both directions, recursive, timestamps, no `fork()` |
| `AddDomainNameServer()` / `RemoveDomainNameServer()` | accept IPv6 literals |
| Two static `ADDRESS6` per interface | each with its own prefix length |
| Serial fault reporting in every binary | `ANXDLOGLEVEL`; reverted to a build option in 0.26.1 |
| DHCPv6 lease in `netstat` and `ShowNetStatus` | |
| `netstat -h` tick catch-up count | |

**Console**

| Change | Measure |
|---|---|
| Truecolour keystroke latency | ~75 -> ~20 ms; A3000 + Picasso96 800x600x16 |
| Band read back per slice, not whole screen | was 600 KB at first band |
| `.pfs` recording exports animated PNG | encoded in browser |

## 0.25.5

- Removing one interface no longer takes the machine's default gateway with it. DHCP installs the gateway at bind, so the last interface to come up owns it machine-wide -- and detaching that one cleared it, leaving the surviving interface able to reach its own subnet and nothing else. Every off-link connection and every name lookup that had to leave the subnet failed, on an interface that was up, had an address and answered an on-link ping. A gateway is now reinstated from a surviving interface after a detach, taking the survivors' next hops in slot order and letting the stack pick one that is on a live subnet
- Removing one interface no longer takes its sibling off the wire. `S2_ONLINE` and `S2_OFFLINE` are unit commands and every interface on one unit shares one wire, so on a card with two interfaces on `UNIT=0` -- or four -- the first one removed sent the whole unit offline underneath the others. The openers of a unit are counted now, keyed on device, unit and board, and the offline command is issued only by the last interface to leave
- A 3c589 is no longer declared dead on a fast machine. Three waits inside `anxnet.device` -- the command-register wait, the EEPROM read and the coax converter's start-up -- polled a hardware bit a fixed number of register reads rather than for a length of time, so the faster the processor the sooner each expired, and a perfectly good card failed to come up on exactly the machines that should have been the safest. All three are clocked against the raster beam now, with the old count kept as an unconditional floor so no machine waits less than it did before
- An empty expansion slot is no longer reported as a card. Gayle's bus keeps the last byte that was driven on it, so a probe that writes a register and reads the same address back is reading its own write, and both `CheckNetDevice` and the ISA-PnP probe took that echo for a card that was not there. The probe now drives a different byte at a second register between the write and the read, so a floating bus cannot answer correctly
- IPv6 stateless autoconfiguration forms an address per interface. Two interfaces sharing a prefix previously did not each get one

- Four interfaces can be online at once, up from two. An A1200 with a PiStorm32 has two conventional cards -- a 3c589 in the PCMCIA slot, and room for another -- and two more the accelerator supplies, `genet.device` for the Pi's gigabit Ethernet and `wifipi.device` for its WiFi, so four is what that machine has. It costs 4,872 bytes of resident memory on every machine, whether it brings up one interface or four -- 4,032 of the single allocation the stack makes, 808 of interface-list floor and 32 of `bsdsocket.library`'s BSS -- which a 2 MB A1200 with no Fast RAM was measured carrying traffic with. A machine that would rather have the bytes builds fewer slots with `cmake -DAMINETXDUO_MAX_INTERFACES=2`
- An `AddNetInterface` that fails puts back the interface it displaced. On a machine with every slot in use, bringing up an interface takes a slot from one the boot started on its own -- and if the new interface then fails after its device has opened, which is what a copied interface file with an address the machine already has does, the one that stood down was left defined and not attached, with nothing said about it. It now comes back up, with its address, its DHCP and its routes
- An interface whose `GATEWAY` cannot be reached still comes up. A next hop on no network this machine is on is refused by the stack, and `AddNetInterface` treated that as a reason to destroy the interface -- which on a full machine also cost the interface that had stood down to make room for it, so one mistyped line in one file took the network off a working machine. The interface comes up, and the command says the route was refused and which line of which file to look at
- `NetShutdown` takes the machine off the network, and a second one can put it back. Three separate faults, each of which left something running after the command reported success. The card was told the stack's belief about the wire rather than the fact it had been sent an offline command, so one out-of-service read stopped `S2_OFFLINE` ever reaching that interface again -- and `a2065.device` 2.16 ignores `AbortIO()`, so the reads already posted stayed with the device, the reader timed out reaping them and the close was refused while the card went on receiving. That is one of two ways a reader stop fails and not the only one: it is reads the device will not give back, and the warning that names it is "survived AbortIO". A reader that never reaches its stop test at all is the other, and leaves no such line. The interface count was then written to zero over the top of whatever the close loop had actually managed, so everything that walks the stack -- the capture taps, the mDNS and DHCPv6 loops -- walked slots that were still occupied. And the `TCP:` handler was never asked to go down, so the first machine to open `TCP:` kept a Process, its DOS entry and 371,648 bytes for the rest of that boot, with `bsdsocket.library` unable to expunge
- A receive window too small to be useful is advertised as zero rather than as a number the sender cannot use. RFC 1122's silly-window-syndrome rule: below one maximum segment the window goes on the wire as zero, so the sender waits for a real opening instead of dribbling undersized segments at a receiver that has no room for them
- 64-bit arithmetic is faster, and four shipped programs stopped carrying a second copy of it. `iperf`, `httpd`, `Profile` and `profspin` were resolving `__udivdi3` out of libgcc rather than this tree's own, because GCC invents that call late in link-time optimisation, after our archive has already been scanned. The helper that now serves them is 4.8x libgcc's on the common path, and the wide-divisor branch -- a 64-bit divisor, which was a 64-iteration shift-and-subtract loop -- goes from 847 to 57 microseconds an operation on a 68020. The flag that used to trim the unused helpers charged every program that linked them 0.8 to 6.6 per cent of its whole size for it, and no longer does
- A machine with no Fast RAM gets a packet pool it can actually receive into. The pool was a sixteenth of free memory, which on a 2 MB A1200 with 1.2 MB free buys 47 packets, and the receive window derived from it was then overridden by an 8 KB floor -- so the socket advertised a window larger than the pool that had to hold it. Measured on an A2065 bridged to a real sender for 15 seconds: zero-window events fall from 113 to 6 and throughput rises 10.9 per cent
- `getsockopt(SO_RCVBUF)` on a UDP socket answers the datagram queue rather than a TCP window. It returned 8192 whatever the queue actually was, which is a TCP number on a socket that has no TCP in it
- A 3c589 under load loses fewer frames, and the counters say which loss it was. The receive FIFO's head packet was held for the whole of the call up into the stack, occupying receive memory that arriving frames needed; it is released after the last read from the FIFO now. Transmit underruns were also being added to the overrun counter, which SANA-II reports as "Receive ring overruns", so a card with a transmit problem read as a card that was being flooded. They have their own counter
- The libraries build for 68020 and 68060 again. The check that refuses a program whose PC-relative branches cannot reach was reading local symbols out of an Amiga load file, which has none, so it refused every build of every target for those processors -- the shipping libraries among them
- Three commands answer correctly where they used to answer plausibly. The browser console's first `SetMode()` or `WaitForChar()` of a session was refused with an invalid-lock error, because neither the break port nor the shell task is known until after the first packet. `CheckNetConfig`'s four IPv4 checks -- no default route, an off-network router, no name server, an off-network name server -- were dead on every configuration an IPv6 build parses, which is all of them. And `ConfigureNetInterface` told a user with a working DHCP client that the machine had none, because the client being mid-allocation answers `EBUSY` and only one of the four possible errors was being read

## 0.25.3

- `DEVS:NetInterfaces` may hold as many interface definitions as you put in it. The reader stopped at two: the third and later files were discarded as they were read, in whatever order the filesystem handed them over, so which two survived was not something the drawer told you -- and nothing said a word about it, so `CheckNetConfig` went on reporting the card and the driver healthy for a machine whose configuration it had only half read. The list has no ceiling now. The one that remains is the hardware's -- two interfaces attach at a time -- and it is a refusal at the moment you ask, naming the interfaces that are holding the slots
- The interface you name is the interface that comes up, whichever file it is in `DEVS:NetInterfaces`. Two interfaces can be online at once and a drawer may describe more than two; the boot brought up whichever came first alphabetically and took both slots, so `AddNetInterface wifi0` on a machine that also had `eth0` and `eth1` was refused "no space left on device" with nothing else in use, and the card the machine was allowed to use was decided by the alphabet. An interface the boot started on its own now gives its slot to one you ask for by name, and says which one it was and how to bring it back. An interface you named keeps its slot: a third `AddNetInterface` is still refused, with the names of the two that are holding them
- An interface reports its own name. When an earlier interface file named a card that is not in the machine, the machine came up on the next card with the next card's address and reported it under the missing card's name -- in `netstat -i` and in `ShowNetStatus`, which also said the interface file had been changed after the network started, about a file nobody had touched -- while the interface that was actually running was listed as offline
- A mistyped `DEVICE=` costs a message and nothing else. Bringing up an interface whose driver is not on the machine never takes down one that is working
- A keyword this stack reads and ignores on purpose is no longer filed as a problem with your file. An interface file written for Roadshow carries `IPREQUESTS`, `WRITEREQUESTS`, `COPYMODE` and `MULTICAST`, which are accepted so that a stock file loads here unchanged and are then acted on by nothing -- and every command that loaded the configuration printed six lines about each of them under the heading "Problems in the configuration:", ending with the sentence "The line is harmless and can stay". One machine's `netstat -i` was thirty-three lines, twenty-one of them that lecture, before the table, and `ShowNetStatus DHCP` answered with the same essay and then said there is no interface called DHCP. Ordinary commands now say nothing about them; `CheckNetConfig`, whose job is auditing the file, prints every one with its line and its reason under a heading of its own, and a file whose only findings are those is told it has nothing wrong with it. A real fault is still printed by every command, with the file and the line -- and by `AddNetInterface` once rather than five times, which is how often it reads the file
- `netstat -i` names an interface that is defined and did not attach. The table is built from the live stack, so on a machine describing more interfaces than there are slots the ones that did not come up appeared in no column of that command at all; there is a line under the table for them now, the same fact `ShowNetStatus` reports as the `defined` state
- A bring-up that fails says which call failed and what it answered, rather than describing the trouble in prose and then sending you to a debug log a shipped build could not write
- The waits inside `anxnet.device` measure time rather than counting instructions. Every one of them was a spin over a bus read whose count had been calibrated on a 14 MHz 68020 -- including the three hundred milliseconds a PCMCIA card is held in reset, which the card's own documentation puts at one to two hundred as a minimum -- so on an accelerated machine each of them finished early, and by as much as the processor was faster. They are clocked against the raster beam now, which runs off the chipset oscillator and keeps the same time on every Amiga, and each one is floored by the old count as well, so no machine waits less than it did before. This was found by reading the code while looking into an accelerator report, and it is not established to have caused that report or any other. `CheckNetDevice` prints the spins it measures per raster line, which is the number that says whether a machine was affected -- tens on a stock A1200, tens of thousands on an accelerator
- IGMP receive checksums are checked again. A guard that should read "unless the interface and the packet BOTH say the checksum has already been done" was negated the wrong way round in the vendored NetX Duo on 2026-08-06, and every build that ships has interface capabilities compiled in, so since that day an IGMP membership message has been accepted without its checksum being looked at at all
- A transfer into this machine no longer stops dead for a third of a second at a time. Two faults in the vendored TCP, both measured on the A1200 against a Linux sender. A window that fell below one segment could only be reopened from the receive path, which a program parked in `recv()` never reaches, so the sender sat in persist backoff long after the application had made room; and the sender's window probe -- one byte past the advertised edge -- was trimmed away to nothing and then matched none of the conditions that produce an acknowledgment, so it went unanswered and the probe interval doubled, and doubled again. The window is now reopened from the delayed-acknowledgment timer once two full segments fit, and a segment trimmed to nothing is answered with the current sequence and window, which is what RFC 1122 asks for. About one transfer in ten used to lose five to ten per cent this way and the occasional one collapsed outright
- Multicast name service no longer takes the machine off the air for half a second at a time. The responder drained its whole receive queue in a single pass with its mutex held, and every record in every packet is compared against the entire peer cache: on a 14 MHz 68020 with a populated cache that measured one hundred to five hundred milliseconds, during which the IP thread never ran and no acknowledgment left the machine, and one transfer in six crossed a burst of LAN chatter and lost five to ten per cent to the dead air. The thread hands the processor back between resource records now, not merely between packets -- one multi-record response on its own was holding the machine one hundred and thirty milliseconds
- A certificate chain signed with RSASSA-PSS verifies. It was not failing verification, it was failing to parse: `id-RSASSA-PSS` is the one signature algorithm in X.509 whose parameters are not `NULL`, the parser refused the `SEQUENCE` they arrive in and answered that the certificate was invalid, so any chain with a PSS link anywhere in it was simply unreachable
- A 3c589 in the PCMCIA slot keeps its own hardware address. Read straight after the attach-time reset the card's EEPROM answers with words that have not settled, and they look enough like an address to pass every check there was, so the machine took a different made-up address on each boot -- measured on the wire as `54:00:72:65:1b:03` one boot and `40:4c:00:10:09:db` the next, where the card's real address is `00:10:4b:df:09:db`. A new address every boot is a new DHCP identity every boot. The address is now read only once the part says it has settled, every word is read twice and believed only when both reads agree, and a card whose EEPROM never answers gets the same stable derived address the driver already gives a card with no EEPROM at all
- A PCMCIA card that comes up deaf is reset and tried again instead of needing the machine rebooted. Whether a 3c589's receiver hears the wire is decided at power-up, on an A1200 the slot is never reset properly at power-on -- Commodore's unfixed bug, and 3Com cards are the documented sufferers -- and no register a driver can write changes it. The claim now holds the slot in reset for the three hundred milliseconds the card's documentation asks for, writes the activate bit that nothing on an Amiga has ever written, and if the unit is online and has transmitted and heard nothing back two seconds later, halts the chip and tries again until the first frame arrives. `CheckNetDevice` counts the retries
- A card whose interrupt line has stopped delivering keeps receiving. Transmit needs no interrupt, so a machine in this state looks online and is deaf; the driver counts the interrupts its servers actually claim, and while none have arrived -- or after ten vertical blanks with traffic outstanding and none claimed -- it services the chip from the blank it is already on. A network at fifty frames a second where there was none, and the first genuine interrupt hands the work back
- `httpd` answers on IPv6 as well as IPv4. One wildcard listener now carries both families, because NetX keys its listen table by port alone and a second socket on `[::]` cannot be opened beside the first: the earlier attempt at two listeners answered the IPv6 connection from the IPv4 socket and then reset it. Naming an `ADDRESS` still picks that address's family, which is what naming one asks for
- `httpd <drawer> -C` starts from `S:User-Startup`, which is the machine that most wants it. Intuition's screen list is empty until something opens a screen, and `LoadWB` is at the end of the startup sequence, so the check that exists to make a machine which *cannot* serve a screen refuse at once rather than answer 503 to the first person who asks was reading "not yet" as "no" -- and it took the whole server down with it, on exactly the headless machine being brought up over the network. An empty screen list is a state now, not a verdict: the server starts, says once that there is no screen, and the console begins working by itself when Workbench opens, with nobody restarting anything. A machine that can never serve a screen -- graphics or intuition below V39 -- still refuses, and so does a screen that is in front and cannot be read
- The installer offers to install `anxnet.device`. The archive has carried the driver in `Devs/Networks/` for as long as it has existed and the installer left it sitting there for a user to copy across by hand. That did not make an upgrade safer, it made the driver unmaintainable: every reinstall put the rest of the software back and left whatever driver was already on the disk exactly where it was, so a fixed driver and a stale one were indistinguishable from outside the machine -- which cost an evening on a real A1200, several build verdicts recorded against the wrong binary, and a bug that had already been fixed reading as a fix that did not work. It is a page of its own now, defaulting to yes, and copying the file changes nothing by itself: which driver a machine opens is the `DEVICE=` line, and the installer still writes that with the driver that came with the card. An existing `DEVS:Networks/anxnet.device` is renamed to `anxnet.device.old` exactly the way the libraries are, and a driver missing from the archive is refused before anything on the disk is touched
- The `Examples` and `Terminal` drawers the installer creates have icons, so Workbench draws them. A drawer's icon is a sibling of the drawer and not a file inside it, and every copy in the installer that handles a drawer copies that drawer's contents -- so `Examples.info` and `Terminal.info` were packed in every archive and copied out of none of them, and both drawers arrived on the disk holding the right files and invisible to anybody who did not open a Shell. What let them ship that way was that nothing compared the two lists that describe a release, what the packer packs against what the installer copies; something does now, and it refuses to build an archive holding a file nobody has decided about

## 0.25.2

- `AmiTCP:` is assigned, so a program that opens `AmiTCP:libs/usergroup.library` as a file finds one. 0.25.1 made ixemul clients work by holding `usergroup.library` open, which satisfies a path-qualified `OpenLibrary` because Exec falls back to matching the file part; that does nothing for a program which `Lock`s or `Open`s the path instead. The installer makes the assign and writes it into `S:User-Startup`, and the library makes it on first open if nothing else owns the name -- so a hand-installed library works too. A machine with a real AmiTCP on it keeps its own
- Every shipped binary is smaller. `bsdsocket.library` 395,328 to 352,960, `tls.library` 242,312 to 188,312, `usergroup.library` 7,684 to 7,172, and `anxnet.device` 33,228 to 30,540. Nothing about the code changed; the toolchain can now do link-time optimisation, and `anxnet.device` was additionally being built `-O2` for the whole image where the rest of the tree is `-Os` -- measured on the A1200 with an A2065, that cost 21 KB for no read-throughput difference that survives interleaving
- The network is faster on the same hardware. An A1200 with an A2065 reads 595 KB/s where it read 543, and writes 331 KB/s where it wrote 321. Nothing about the stack changed; the toolchain can now do link-time optimisation, and the whole-program view is worth about ten per cent on the receive path. Measured interleaved over twenty-six runs, thirteen per arm, with the two distributions not overlapping at all
- Building from source needs the toolchain that `tools/fetch-toolchain.sh` installs, and refuses an older one rather than producing something subtly wrong. The previous pin cannot do link-time optimisation at all -- its `ld` answers `-plugin PLUGIN (ignored)` -- and its own gcc revision no longer exists upstream, so `tools/build-toolchain.sh` could not fetch it either

## 0.25.1

- Programs built against ixemul.library work. `wget` and every other GeekGadgets client reaches the network through `ixnet.library`, which opens `bsdsocket.library` and then looks for `usergroup.library`; not finding one, it closed the stack it had just opened and reported no network at all, so every socket call in that program answered "Function not implemented" while the interface was up and `ping` worked. The library now holds `usergroup.library` open for as long as it is loaded, which is what the other stacks do

## 0.25.0

- A DHCPv6 lease is renewed once, when it is due, rather than rebound twenty-five times a second forever. A server that answers with T1 and T2 of zero is telling the client to pick its own renewal times; the client read zero as "renew now" and re-entered the rebind state on every pass, which also meant a renewal never actually reached the wire and the address's lifetime shrank each time. On the lab's network that was 2544 rebinds in five minutes, and is now none
- The remote desktop shows the screen and not the memory beside it. A graphics card rounds a screen's bitmap up to the board's own pitch, and the console took its width from the bitmap, so a 1368-pixel-wide screen was served as 1600: two hundred and thirty-two columns of whatever the card had off the right-hand edge, on every frame, and seventeen per cent more data to send than the screen contains. A planar screen had the same, rounded up to sixteen
- An encrypted connection is three to five times faster and no longer takes the machine off the network while it runs. A 4096-bit certificate -- which is what every Let's Encrypt chain ends at -- was handed to the reference arithmetic instead of the 68k routines, one silent block of about ninety seconds per handshake, and the routines that did run gave the rest of the machine a turn only seventeen times in an operation. `fetch https://www.gnu.org/` goes from 100 seconds to twenty or thirty, and a machine that used to stop answering for its own address for a minute at a time now answers throughout
- `NetSetup` no longer writes uninitialised memory into the interface file. A call that did not pass `IPV6=` emitted a `CONFIGURE6` line holding whatever was on the stack, into a file the stack reads on the next boot
- A DHCP server's domain is accepted in the forms servers actually send it: an underscore, which a great many consumer routers use, and the fully qualified form ending in a dot, which is stored without it. Refusing either left the machine with no default domain and no search suffix at all, because both come from that one option
- A malformed DHCPv6 option no longer costs the client the configuration it already had. The DNS servers and the search list are now replaced only after the whole message has parsed, so one bad option in a Reply cannot leave the machine with neither
- A DHCPv6 exchange that fails on a new network no longer republishes the previous network's DNS servers, and a setup that fails once no longer disables DHCPv6 for the life of the machine
- A DHCP option that could not be read asks to be read again on the next pass, for the host name, the domain and the search list as well as the servers. One that can never succeed keeps what it has and says so once, rather than retrying forever
- A router's advertised DNS servers and search domains expire when their lifetime runs out, and belong to the interface and the source that advertised them, so one card's advertisement no longer withdraws another's
- Multicast name service clears its cache when asked, keeps a browse alive while more than one program is using it, retries a publication that failed, and gets its goodbye onto the wire at shutdown. A lookup across two cards no longer spends the whole timeout on the first
- A second network card that cannot attach is dropped rather than taking the whole stack down, and `AddNetInterface` keeps a card that could not get a link-local address instead of removing it
- `telnet` to a name whose first address does not answer no longer takes three minutes. The retry now draws from the timeout the caller asked for rather than starting a fresh one
- `nslookup` reports a record it cannot read and carries on, rather than abandoning the answer
- `httpd` serves a drawer containing a name too long to list, minus that entry, instead of dropping the connection for every client that asks
- The WebSocket console refuses malformed control frames, oversized control words and invalid UTF-8, and keeps pipelined input under backpressure
- `getnameinfo()` no longer fails when the port has no name in `DEVS:Internet/services`. The flag that requires a name is about the host, and the peer's port on an accepted connection never has one
- The release archive contains `C:ssh` again. The packer only copied a client somebody else had built, so an archive made any other way was simply missing it

- A connected UDP socket becomes readable again. The readability test and `FIONREAD` read the source port from a packet still on the receive queue, where the UDP header has not yet been stripped, so the port never matched the peer and the socket looked permanently empty; `sntp` timed out on every attempt and `iperf` in UDP mode burned each slice
- `FIONREAD` on a datagram socket reports the payload without its UDP header, and agrees with what a peeking read returns
- A UDP socket reports an ICMP error as readable and clears it through `SO_ERROR`, instead of leaving a program waiting for a datagram that will never arrive
- A datagram socket honours `shutdown()`: a socket shut down for reading reports no bytes, and the disconnected state is consistent between two tasks looking at it
- A UDP or raw socket only accepts what its bind and its connect name. Datagrams from other peers, and to other local addresses, were delivered to a socket that had asked for one endpoint
- An IPv6 link-local address keeps its zone through bind, connect, accept and receive, and a local zone is no longer confused with the peer's. An address on a machine with two cards named whichever interface the stack looked at first
- IPv6 multicast honours the scope zone of the address, and a UDP disconnect clears the zone it was using
- The path MTU is measured on the interface actually selected for the destination, not the first one
- `getnameinfo()` with `NI_NAMEREQD` returns the numeric port when the service has no name. The flag is about the host half -- the peer port on an accepted connection is ephemeral and is never in `DEVS:Internet/services`, so the whole call failed and the caller lost the host name that had in fact resolved
- Undefined flags to `getnameinfo()` are refused rather than ignored
- A TCP socket reports its queue depths correctly. The receive walk followed a field that holds a sentinel on a ready packet -- an odd address, so a `NetStatus` query on a socket with two or more queued segments took an address error -- and Send-Q counted headers as application data
- Encrypted connections work above descriptor 255, no longer race two tasks creating a session at once, and honour `nfds` when waiting on buffered data
- A resumed encrypted session is bound to the parameters that were cached with it, so it cannot come back with different ones
- The router-advertised DNS servers and search domains expire when their lifetime runs out, and are owned per interface and per source, so one card's advertisement no longer withdraws another's
- A DHCP lease's DNS servers, host name, default domain and search suffix are reconciled against what the lease actually offers, and a server withdrawn from a renewed lease is withdrawn from the resolver
- A statically configured DNS server survives a lease withdrawal
- Multicast service discovery retries a publication that failed, reports every publication failure rather than the first, keeps a shared browse alive while more than one program is using it, and gets its goodbye onto the wire at shutdown
- A multicast name lookup across two cards no longer spends the whole timeout on the first one
- `httpd` conditional requests compare entity tags exactly, distinguish weak from strong, and keep a complete tag list rather than the last entry
- `httpd` parses byte ranges without guessing, and refuses a malformed request version, a malformed header field name, an unsupported expectation, an undelimited transfer coding and an invalid WebDAV `Overwrite` directive
- `httpd` keeps the old file until its replacement is complete, never truncates an existing file to hold a temporary, and reports a failure on the final write instead of returning success
- `httpd` refuses a `MOVE` or `COPY` whose destination is inside its source, never deletes the source after a partial copy, and refuses a name it would have to truncate anywhere in the tree
- `httpd` aborts a directory listing when the scan fails, rather than serving the part it managed to read as though it were complete
- `httpd` matches a WebSocket negotiation token exactly and requires an exact takeover query
- The WebSocket console rejects a non-minimal frame length, a prohibited or malformed close code, invalid UTF-8 in a text message or close reason, and enforces the message ceiling across a fragmented message
- The WebSocket console keeps pipelined input under backpressure, evicts only at a frame boundary, preserves a queued close over a ping, and stops polling an input socket that is blocked
- `telnet`, `whois` and `nettrace` finish a write that the stack accepted only in part, instead of sending a truncated request
- `telnet` renders a bare carriage return as the NVT defines it
- `nslookup` confines a name to its own RDATA field, so a malformed record cannot read past it
- `tftp` removes a partial download when the local write fails, and accepts the transfer port only from the server it asked
- `nc` and `iperf` honour IPv6 for a wildcard listener and in server mode; `iperf` ignores a truncated UDP datagram and pins a UDP run to its first peer
- `nc` times out a UDP listener that never receives a first datagram
- Every command-line tool refuses a negative or overflowing numeric argument -- timeouts, units, ports, scope indices, port ranges, capture geometry and workloads -- rather than narrowing it into something else
- A service entry without a protocol, an oversized protocol number and an oversized service port are refused by the name database
- `SIOCGIFCONF` reports the bytes written when given a buffer, so a caller cannot walk past the end of a short one
- Socket option buffers that are not aligned are tolerated rather than read as though they were
- A socket timeout of a full day no longer wraps, and a finite wait is charged the time it has already spent
- A raw or packet-filter channel is safe to use from two tasks at once: interface replacement is transactional, and property, readiness, sizing and signal-mask queries are taken under the lock
- The SANA-II layer bounds a receive to the data actually copied, and reaps writes after the final drain
- The `AddNetInterface` and `ConfigureNetInterface` tools honour a hardware address and an initialisation delay supplied at run time
- `make-dist.sh` builds what is missing instead of describing the commands and stopping

- A certificate that is not allowed to be used the way the connection needs is refused. A leaf's keyUsage was never checked, so a certificate marked for encryption only, or for signing only, was accepted for either; a program is now told which of those it hit rather than being told the handshake failed
- DHCP runs on the interfaces that asked for it. The client enrolled interface 0 whichever way it was configured, so a machine with a fixed address on its first card and DHCP on its second leased for the wrong one
- An interface that goes down and comes back gets its address again. Neither the DHCPv6 client nor the router solicitation was restarted, so the machine kept whatever it had before the cable moved, or nothing
- Multicast name service survives being switched off and on. Disabling an interface tested whether it was enabled outside the lock that protects the answer, enabling one that then failed left records published for a service that was not running, and deleting the responder left it in its multicast groups and left callbacks pointing into freed memory
- A network service that fails to start no longer leaves its worker running. Telnet, TFTP, MQTT, the cloud client, both DHCP servers and the mDNS responder each created threads and timers and then returned an error without stopping them, so a failed start left the machine slower and the second attempt fighting the first
- Browsing for services stops reading at the end of the caller's array. It kept comparing against entries past the end when there were more services than room for them
- A DHCPv6 packet whose first option is one we do not know is handled the same way every time. The unknown option left the result of the previous option's parse standing, which was whatever the compiler had put there
- PCMCIA network interrupts now run through `card.resource`'s status-change callback, including the V39 post-status phase and the Kickstart 2.x Gayle acknowledgement, instead of registering a raw PORTS server that bypassed the socket owner
- Removing a PCMCIA card takes the unit offline without touching the empty socket, releases ownership from task context, and keeps the handle ready for a validated reinsertion. Reinsertion reruns CIS, COR and chip attachment and restores an online unit unless the caller explicitly put it offline
- A PCMCIA card configured for use is reset before its handle is released, and an empty or initially busy socket can be claimed on a later `OpenDevice()` instead of requiring the device resident to be reloaded
- `cnet16` detection repeats the complete reset-port pulse after switching odd-register reads to the 16-bit path. The old retry changed the ISR read width only, after the reset read that needed the same workaround had already failed
- Creating or resetting a ThreadX thread fails cleanly when Exec cannot allocate its native Task. The failed Task creation was invisible to ThreadX, which published and could start a thread that had nothing underneath it
- Thread teardown still detaches the native Task and recovers the scheduler baton when the reaper has no spare signal bit. That fallback returned before recording the live zombie, so the caller could free its stack and the scheduler could remain owned by a thread that no longer existed
- Thread stacks are rejected whenever their ranges overlap, including when the new range wholly contains an existing one. That containment passed the endpoint-only check and let two Tasks use the same memory as a stack
- A TLS host name too long for both certificate verification and SNI is refused instead of silently shortened. Truncating the identity could verify or contact a different host from the one the program requested
- A transmit request that finds the hardware ring full after copying is now marked asynchronous before it is requeued. It still carried `IOF_QUICK`, so its eventual completion was not replied and the caller could wait forever
- The mbuf cluster limit remains a limit when two tasks grow the pool together. Both could observe the last slot free while allocation ran outside the lock and each add a cluster
- `httpd` refuses a document root longer than it can hold instead of serving a shortened one, which named a different directory
- The 68020 modular-squaring primitive is a no-op on an empty modulus rather than running its loop backwards through memory. Nothing in the stack calls it that way; a program using the routine directly had no way to know that was required
- Asking to share the library base no longer loses the rest of the request. The answer is still no -- signals and timer state belong to the task that opened the library -- but refusing the tag discarded every tag after it in the same call, so a program that asked to share and linked its errno in one go ran without an errno for its whole life
- Leaving a range of multicast addresses removes the ones that are there. A program that joined them one at a time, or that had already left one, was told the whole request failed and stayed in every group in the range
- `getaddrinfo()` with no hints resolves a service that exists only over UDP again -- `tftp`, `ntp`, `syslog` and the rest. Tightening the protocol checks moved the lookup to after the socket type was defaulted, and the "try both protocols" step could then never run
- A program killed while it was inside the stack no longer stops the network for everything else. Its claim on the stack could not be given back by a task that no longer exists, and nothing else was allowed to give it back either
- Two programs closing encrypted connections at the same time no longer corrupt the list the encryption library keeps of its open sessions
- Shutting the stack down no longer frees memory a stuck driver request can still reach. When a device refuses to return a request, the interface is deliberately left behind, and the packet pool it points into was deleted anyway
- Asking for another task's credentials returns a copy. The pointer named that task's own context, which could close the moment the search released the scheduler, so the caller read it after it was gone
- A TCP: session no longer looks at its socket after closing it. If another holder closed at the same moment, that close was the last one and the memory was already free
- An unbound interface only releases a packet for commands that carry one. A control command's packet field is whatever was there before, and it was being freed as though it were a packet
- A LANCE card keeps sending across a multicast filter change. Changing the filter reinitialises the chip, which threw away frames it had already accepted and reported as sent
- Two interfaces can no longer be bound to the same slot. The search stopped at the first free entry and rebound it even when the interface already held one further along
- An interface that survives a failed device open keeps its configuration. The map from device to configuration kept naming the pre-compaction entry, so a later lookup lost a working interface
- `S2_ONEVENT` with an empty mask is refused instead of waiting forever, since no event can share a bit with it
- A failed name-server query replies as the request it was made with. The reply went out through the SANA helper, which writes a byte count into the field an IOStdReq uses for something else
- A write that raced going offline is refused rather than queued onto a stopped unit, where nothing was left to send it
- Waiting for online or offline no longer misses a transition that lands between the state test and the queue
- Capture channels survive being closed and reopened while another call is in flight. A read, a close, an ioctl or an arriving packet could all act on the replacement channel that took the same number
- The random pool credits entropy without wrapping. A large credit through the public interface could carry a partly seeded pool back toward empty
- A multicast range no longer wraps its reference count
- The library refuses an unsolicited TLS renegotiation. There is no renegotiation API here and one connection is one handshake, but the vendored stack would accept a server's request to start a second one without asking
- A reader that outlives its removal no longer has its stack freed underneath it. The teardown read a gauge of how many such tasks were alive, and that number can be unchanged across the window if an older one exits as this one is created, so the check passed and the memory went back while the task was still standing on it
- A LANCE card that reports a buffer error or an underrun starts sending again. Both clear the chip's transmit enable, so retiring the frame left a card that says it is running and never transmits another packet until the machine is rebooted
- The transmit watchdog resets a card that is stuck, not one that is busy. It fired whenever the ring stayed full for the interval, which under a sustained transfer is a card that is keeping up, and the reset dropped what was queued
- Adding or removing a multicast address is one transaction. The exact list and the hardware filter built from it were updated separately, so a program doing this from one task while another received could leave the card filtering on a list that no longer matched
- Configuring an interface by name keeps hold of it for the whole call. The name was turned into a slot number once, and the slot could be freed and reused underneath, so the rest of the call could configure a different interface. Removing an interface now waits for such a call rather than pulling the slot out from under it
- An address allocation started with `BeginInterfaceConfig()` survives the program that asked for it closing the library. The worker outlives the caller by design, and could be left polling a slot on a stack that had been taken down and rebuilt behind it
- Removing an interface by name removes the one that was named. The name was resolved to a slot, the lock was dropped, and the slot was reused, so a program could take down a different interface than it asked for
- The resolver's configuration is read and written one whole change at a time. A program reading the name server list or the domain name while another set them could see a half-written table or a torn string
- A socket option passed by reference with a null pointer is refused. The pointer was written through, and on a machine with no memory protection that write lands on the interrupt vectors at address zero
- `recvfrom()` refuses a source-address buffer that arrives without its length, before it takes a datagram off the queue rather than after
- `recvmsg()` reports the size of the source address when the buffer given for it is too small, instead of leaving the caller with nothing
- `getaddrinfo()` refuses hints whose output fields are not clear, which is how a reused or partly initialised structure shows itself
- `getnameinfo()` appends the zone to a link-local address only when asked for it with `NI_WITHSCOPEID`
- An event or an error that arrives while a program is reading them is no longer lost. Reading the pending error, the urgent-data mark and the event set each took two steps, and the network task posts between them, so a new event could be erased by the write that cleared the old one
- `Dup2Socket()` reserves a descriptor. Asking for one without a socket did nothing, so the descriptor a program was holding for later could be handed to the next socket it opened
- `getaddrinfo()` fails cleanly when it runs out of memory. A failed allocation was added to the list anyway, so the call could report success with a list shorter than the answer, or empty
- `getaddrinfo()` checks the protocol it is given. `ai_protocol` was never looked at, so a request for UDP with no socket type was answered with the TCP service, and a contradictory pair such as stream over UDP was accepted
- The source address in a message's own control data decides where a multicast datagram leaves from, ahead of the standing interface option
- `WaitSelect()` reports a stack that went away while it was waiting, instead of returning as though the wait had simply timed out
- `SBTC_CAN_SHARE_LIBRARY_BASES` answers FALSE and refuses a request to share, because signal masks and timer state belong to the task that opened the library. Asking is refused; passing FALSE is not, so a program setting several tags at once does not lose the ones after it
- The library is not unloaded while a ThreadX Task can still be running code inside it. Stopping the kernel can refuse, or time out once stopping has begun, and the refusal was logged and then ignored: the segment went back to the operating system anyway, with tasks still standing on it
- `connect()` stops trying when it gives up. On a timeout or a break it returned the failure and left the SYN retransmission running, so a reply arriving afterwards could connect a socket whose caller had already been told the connection failed
- `accept()` no longer answers a handshake twice. A wait that expired inside it wound the connection back to listening, and the next call sent a second SYN and acknowledgment for a connection already half open, with different sequence numbers
- `MSG_DONTWAIT` works. It was accepted and discarded, so a program asking for one operation not to wait waited anyway
- A large `SO_RCVTIMEO` or `SO_SNDTIMEO` is the timeout that was asked for. The conversion to ticks overflowed, so a long timeout became a short one, and one value landed exactly on "wait forever". Out-of-range microseconds are refused rather than rounded
- `recvmsg()` reports ancillary data it had to discard. With no room for it, or no buffer at all, the data was dropped and `MSG_CTRUNC` was not set, so the caller was told nothing was missing
- A read with a zero-length buffer on a datagram socket discards the datagram, which is what that read is for. It returned zero and left the datagram queued
- `DeleteRouteTagList()` reports a route that was not there. NetX Duo answers success without looking when its table is empty, so deleting a route that never existed failed on a machine with routes and succeeded on one without
- `ObtainSocket()` does not lose the socket when it runs out of descriptors. The registry entry was removed and freed before the descriptor was allocated, and the failure path put back a different entry
- A link-local address is chosen for the interface that needs it, on every attempt. The interface was picked when the address object was first built and never again, though stopping it only suspends it, so after an interface came or went it probed on the wrong one
- The wait after a DHCP timeout is skipped when there is nothing to wait for. A failed link-local fallback was followed by fifteen seconds of waiting for an address that could not arrive
- The release test installs on every card the archive supports, and boots each one. It had only ever booted the A2065, which is how an installer that could not detect five of the nine cards reached eight releases
- A PCMCIA card is found on a machine with 8 MB of Fast RAM in the test rig. Zorro II Fast RAM covers 0x200000 to 0x9fffff and the A1200's PCMCIA windows are at 0x600000 and 0xa00000, so they collided and the driver reported no card while the slot reported one
## 0.24.1

- The installer finds the card that is in the machine. It looked for four driver names that are not files anyone ships -- `ariadne2.device`, `amiganet.device`, `xsurf.device`, `xsurf100.device` -- and had no entry at all for the Hydra or the LAN Rover, so a machine with an Ariadne II, Hydra, LAN Rover, X-Surf or X-Surf 100 could not be installed at Novice level, and at Intermediate the card list defaulted to the A2065 and `DEVICE=a2065.device` was written for whatever card was really there
- The PCMCIA question is asked of somebody who chose PCMCIA. It was keyed on a position in the card list, and the list grew
- The ReadMe arrives with its icon, so it is visible in the drawer on a stock Workbench. It was copied without one, while the installer's own closing text tells the reader the ReadMe in that drawer covers the rest

## 0.24.0

- An interface with only IPv6 on it comes up. `CONFIGURE=NONE` was read as "static, with no address", so such a machine waited thirty seconds for a lease nobody asked for, took an RFC 3927 169.254 address it had no use for, waited fifteen seconds more and then failed to open `bsdsocket.library` at all -- leaving it with no network of either family, while five commands reported that it had no address
- `CONFIGURE6 = DHCP` asks a DHCPv6 server for an address, and `CONFIGURE6 = AUTO` follows the router: a router that sets the managed bit sends the machine to the server, one that sets only the other-configuration bit is asked for name servers alone. The address is renewed, and released when the interface goes down
- The stack announces the multicast groups it listens to. A switch that snoops MLD forwards multicast only where a listener has reported, so on such a segment neighbour discovery for this machine was being pruned and the first report now goes out before the machine has finished proving its own address
- A source address is chosen by the RFC 6724 rules rather than by taking the first that fits: same address, then scope, then a deprecated address only as a last resort, then the longest matching prefix, with the policy table that puts native IPv6 ahead of 6to4 and IPv4-mapped
- A listening socket no longer halves the receive window of every connection it accepts. The window was divided by the number of sockets the stack had created, and a server has two before a connection exists, so `iperf -s` on an 8 MB A1200 advertised 36 KB where it had 72 KB to offer
- IPv6 receive is four to five times faster: 386 to 1959 kbit/s on an 8 MB A1200, with IPv4 unchanged beside it. The three read queues now share one budget instead of each holding a private number, and the IPv6 one was two frames deep because it had been sized for neighbour discovery rather than for the whole protocol
- A flood of connection attempts no longer stops the machine answering. A half-open connection costs 80 bytes in a cache instead of a socket and a held packet, and past that the machine answers without keeping any state at all. Measured on nine cards: a legitimate connection completes five times out of five during a flood that previously blocked all five
- `NetCapture` writes what is on the wire to a `.pcap` file that Wireshark and tcpdump open, filtered by host, port or protocol. `NetTrace` already did this for a transfer it ran itself; this one captures what other programs are doing
- `ChangeRouteTagList()` changes a route. It was in the vector table and did nothing, so a route could be added and deleted but not altered
- A small write is no longer sent into a window too small to carry it, which is the sender half of RFC 1122's silly-window avoidance. `setsockopt(TCP_NODELAY, 0)` is now refused rather than accepted: there is no Nagle in this stack to turn on, and reporting success said there was
- A connection that nothing answered is reported as timed out, not refused. Every tool said `connection refused` when it had simply run out of retries, because the stack filed the same error for silence as for a reset. `whois` on an address with no server took 191 seconds to say the wrong thing
- The 68060 build works. One file wrapped its 68020 instructions in a `.chip` directive that names 68000 again afterwards rather than restoring, so every instruction the compiler emitted after it was assembled for the wrong processor. A 68060 arm is now built in CI so it cannot break unnoticed again
- `iperf -u` says what rate it is sending at, and `-b 0` says `flat out`. It defaults to 1000 kbit/s, which read as a fault when a measurement came back at exactly that
- `anxnet.device` drives the X-Surf. The card carries its chip on a private ISA bus, where it decodes nothing until Plug and Play has isolated it and given it an address, so the driver had been claiming a card it could not use
- A CI arm that tested nothing no longer reports that it passed, and the emulator arm runs again. It had been failing since the toolchain changed, because the cache pointer to the current toolchain never moved and every build on that machine quietly used the old one
- `anxnet.device` posts the SANA-II events it accepts. `S2EVENT_ERROR`, `_TX`, `_RX`, `_BUFF` and `_HARDWARE` were taken in the mask and never sent, so a program waiting on one waited forever. `S2EVENT_SOFTWARE` is now refused rather than accepted and never sent
- `S2_PacketFilter` filters. The hook was stored and never called, so a program that installed one believed it was filtering and was not
- A PCMCIA card is no longer configured and then switched back off. `CardMiscControl` writes the Gayle status register outright rather than setting bits, and the value passed one step after the configuration write cleared it, taking the socket out of I/O mode and re-enabling write protection. Every register read after that was bus noise. Emulation cannot show this: it ignores those two bits
- `anxnet.device` recognises the 3Com EtherLink III (3c589) in the PCMCIA slot of an A600 or A1200. It has never been run on the card it is written for: if it works, or does not, that is worth reporting
- The driver's watchdog resets the chip the unit actually has. It called the DP8390 routine for every card, so on an A2065 or an Ariadne a wedged transmitter was never freed
- The console serves HAM6, HAM8 and extra half-brite screens. They were the modes a picture is most likely to be on, and they were the ones it could not show
- The console follows a screen change instead of ending on it. Opening a preferences program used to close the session, because the screen it was serving went away
- The console gives the machine back three quarters of its time. A frame is produced a band at a time and the share is counted over the whole session rather than over one band, so a program underneath keeps running while somebody is watching it
- `httpd -C` serves a graphics card. An RTG screen under Picasso96 or CyberGraphX appears in the browser like a chipset one, at 8, 15, 16, 24 and 32 bits, and a mode change is carried through
- The console measures its own readback at the start of an RTG session and reports what each route managed, because a graphics card is far slower to read than to write and how much slower has never been published for any Amiga board
- The pointer sent to the Amiga lands where it is pointed on every screen mode. It was scaled from the display's mode bits, which say SUPERHIRES and LACE for a Productivity screen that is neither, so on those modes the two pointers diverged further the further right you pointed and moved in jumps. It now asks the display database, which is what Intuition itself does

## 0.23.0

- `httpd -C` serves this machine's display at `/console`. This is work in progress, and it serves the chipset's own planar screens only -- a screen on a graphics card is not shown. The browser shows the frontmost screen, so a Preferences editor that opens its own screen appears, and a change of resolution, depth or overscan is carried through. The mouse and keyboard work. A screen where nothing changes costs five bytes a frame; an idle 640x256 four-colour Workbench runs at about 33 frames a second on an A1200 and about four times that on an A3000. There is no password, and anyone who can reach the port has the screen, the keyboard, the mouse and a button that reboots the machine
- The console can save a PNG of the screen, and record what it receives to a file that carries the time each frame was taken and where the pointer was
- PCMCIA cards that this driver refused now attach. The socket was never put into I/O mode before the configuration register was written, so on a write-protected socket the write was swallowed; the chip's reset register was addressed in the wrong Gayle window; a card whose CIS carries no CISTPL_FUNCID was rejected outright; and the configuration register was written at the doubled address first. `cnet.device`, whose source is public domain, is what each of these was checked against
- `anxnet.device` no longer holds the PCMCIA slot on a machine where it found no card. Its card.resource handle was queued whether or not the slot could be owned and was never taken back out, so opening the driver once could lock `cnet.device` and every other PCMCIA driver out until the machine was rebooted
- PCMCIA cards that only answer 16-bit reads on their odd-numbered registers now work. Detection probes for it and switches, so there is no second binary and nothing for you to choose
- A card whose address PROM is blank now takes its station address from the CIS if the card carries one there, and otherwise derives a stable one from this machine rather than refusing. The derived address is locally administered, is the same on every boot, and `HARDWAREADDRESS` in the interface file still overrides it
- `CheckNetDevice` says what `anxnet.device` found: every card it looked at, the step each one reached, and why any was refused. It works when no card came up at all, which is when it is wanted, and it needs no special build
- The cross toolchain is published for macOS as well as Linux, so the tree can be built on either without a container. `tools/fetch-toolchain.sh` picks the one for your machine and checks it; `tools/build-toolchain.sh` reproduces it from source, pinned to exact commits rather than branch names
- A 64-bit divide by a value of 2^32 or more no longer takes the machine down. The three 64-bit shift helpers were each compiled into a call to themselves and recursed until the stack was gone; nothing in the shipped libraries divides by that much, so it was reachable rather than reached

## 0.22.1

- `ssh` completes a handshake in about 5 seconds on an A1200 instead of 75. The 0.22.0 client carried both forms of the X25519 field arithmetic and used neither: the run-time choice was compiled out of one file, so it ran the portable C. Nothing failed and no message said so
- `https:` is a third faster than 0.22.0 on a 68020 or better. The 32x32 -> 64 multiply that every RSA and EC operation is built from picks MULU.L at run time now; in 0.22.0 it could only be chosen when the build named a processor, which one binary for every 68k never does. A TLS 1.3 handshake against an RSA certificate takes 4.4 s against 5.5, and against an EC one 9.2 against 11.1
- The 64-bit divide and the five 32-bit multiply and divide helpers choose their instruction the same way, worth about a further 1.5% on an ssh handshake
- A client built for every CPU that cannot make that choice no longer links

## 0.22.0

- One `bsdsocket.library`, one `tls.library` and one `ssh` for every 68k. The installer no longer asks which processor this is and the archive has no drawer to pick wrong: each binary chooses the code for the machine it opens on. On an A1200 it is 0.4% faster than the 68000 build a cautious user was installing, and 0.8% behind the 68020 one
- Encrypted connections work on a 68000. The archive carried no `tls.library` for one at all, so `https:` answered "there is none"; a TLS 1.3 handshake there now takes 58 s against an RSA certificate and 98 s against an EC one, and a resumed connection under a second
- A 68000 and a 68060 get the hand-written ChaCha20, P-256, X25519 and multiply-accumulate they have never had. The assembly was one switch that only a 68020 or a 68040 could turn on, so both ends of the family ran portable C for all of it — and a 68060 that installed the 68020 drawer instead trapped every 32-bit multiply into emulation
- Encrypted transfers are faster on every machine: the GHASH step works a longword at a time rather than a byte. A handshake is 17% shorter on an A1200 and 12% on an A600
- `C:ssh` is one binary rather than three, and the archive is two drawers rather than four — `Libs/` for every machine and `Libs/minimal/` for a 1 MB one
- The minimal stack is what CI compiles and what the end-to-end installs. It shipped with the ARexx host and the `TCP:` handler in it while both were compiled out of the build being tested; it now leaves out all seven options and is 98 KB smaller than the full stack
- `anxnet.device`, one network driver for seven cards — X-Surf 100, Ariadne II, Hydra, the ASDG LAN Rover, the A2065, the Ariadne, and a PCMCIA network card in an A600 or A1200. It takes the multicast addresses the shipping drivers refuse, so IPv6 reaches past the router on cards where it never has. The archive carries it in `Devs/Networks/`; the installer does not install it yet
- `anxnet.device` reads faster than the driver it replaces on six of those seven, on both an A1200 and an A3000 — 4 to 15% depending on the card. Write is level or better except on the Hydra and the LAN Rover, 3% behind; the PCMCIA card is 5% behind `cnet.device` both ways
- `CARD=` in `DEVS:NetInterfaces/<name>` says which board the driver binds to, so one driver file serves every card without guessing. Naming a board the machine does not have refuses the interface and says so, instead of quietly binding to a different one
- A peer sending a flood of tiny TCP segments can no longer exhaust the packet pool and stall the whole stack. The receive window was budgeted in bytes but the pool is spent one buffer per segment whatever its size, so a stream of one-byte segments pinned more buffers than the pool holds while the window still read almost empty; the queue is now bounded in buffers as well
- A DHCP server that offers a finite lease with an infinite rebind time can no longer pin the client in RENEWING forever. It would sit renewing an address the server was free to hand to someone else, never rebinding and never expiring; an infinite rebind is now honoured only under a genuinely infinite lease
- Every host-side test and fuzzer builds and runs under AddressSanitizer and UndefinedBehaviorSanitizer in CI, 32-bit and 64-bit. Four latent defects it found are fixed; a sign-extended shift in the Ed25519 reduction and two test buffers a byte short of their own ceilings
- `netstat -r` and `ShowNetStatus ROUTES` show the IPv6 destination cache: every destination the stack has decided a next hop for, how recently each was used, and whether the table is full. The table that silently dropped every new destination when it filled was invisible to both commands

## 0.21.3

- An Ariadne reaches the network over IPv6. Its driver compares the packet type as a signed number, so every type with the top bit set — which IPv6 has and IPv4 does not — was framed as an old-style 802.3 packet with a length where the type belongs, and left the machine unanswerable. Those frames are now written unframed, and the driver passes them through verbatim
- The third machine reached over IPv6 no longer fails silently. The table of known destinations held four entries and never gave one up, and two were spent before any command ran, on the answers sent to the network's own routers. A guest that pinged twelve addresses put two on the wire, with nothing reported for the other ten
- `iperf -u` with a rate limit runs to completion on a fast machine. The sender waited for the socket to become writable, which a datagram socket always is, so it spun instead of pacing and the run gave up saying the clock had stopped. An A1200 was slow enough to stay inside the limit; an A3000 was not

## 0.21.2

- A lost outbound segment is recovered without waiting out a full second. A request that fits in one or two segments can never draw the three duplicate acknowledgements a fast retransmit needs, so every loss cost a 1 s timeout; a tail probe now recovers it in 200-899 ms. Over a link losing 10% of what this machine sends, a run of 90 fetches went from 11.7 s to 7.4 s, and the one-second timeouts from 34 to 7
- Reading over a link that loses packets no longer collapses. Half a percent of loss cost seven eighths of the read rate, because the acknowledgment threshold only ever climbed and a connection that lost a segment fell onto a 200 ms timer for the rest of its life. Measured on an emulated A1200 with an a2065: 554 KB/s before, 3796 after
- `netstat -s` reports the longest gap between two ticks, and what the tick task cost when it happened. Both numbers were only written when a tick had to be thrown away, so a machine that never threw one away printed `worst stall 0 ms` beside a timer wheel that was demonstrably late
- An X-Surf, X-Surf 100 or X-Surf 500 reaches the internet over IPv6. The driver refuses every multicast address this stack asks it to receive, testing the wrong bit for a group address, so the card never listened for its own solicited-node address and every answer from beyond the local network was dropped one hop away. It now asks for an address in the same hash bucket that the driver will accept
- `fetch`, `nc`, `telnet` and `whois` try every address a name has instead of only the first. A machine whose IPv6 goes nowhere took 191 seconds to fail on a name that had a working IPv4 address all along; it now connects in about 10. `-4` and `-6` still pin the family absolutely
- A transfer that hits a lost packet no longer collapses to a crawl. At the loss a real network shows, two tenths of one percent, one transfer in three fell to as little as 352 KB/s; the slowest of nine is now 1512, for no change in the average rate
- A program can put a deadline on a connection with `TCP_USER_TIMEOUT`, instead of waiting out a retransmit ladder that takes 127 seconds to give up. Measured from the last acknowledgement that moved the connection forward, so a slow transfer that is still making progress is never cut off
- `netstat` and `ShowNetStatus TCPSOCKETS` mark a connection whose peer has stopped acknowledging, with how long it has been stalled and how many times it has retransmitted. A machine with nothing wrong prints exactly what it printed before
- A SYN arriving on a connection that is already up no longer renegotiates it. Anyone who knew the four addresses and ports could drop the segment size to 536, turn SACK off, or stop the connection sending altogether, without guessing a sequence number
- `fetch` says what went wrong on an encrypted connection. An alert from the server, a record that would not decrypt and a transfer that stopped being answered all printed "the connection failed: the network connection failed"
- A one-shot resolver gets an answer for `<name>.local`, so `dig` and anything using a plain socket can resolve a machine, not only `dns-sd` and Avahi
- A machine answers queries for its own `<name>.local`. It announced the name when it booted and then answered nothing, for as long as this stack has had mDNS, so no machine was ever reachable by name

## 0.21.1

- `tftp` writes what it downloaded. Every file it fetched was written from the wrong address and was garbage
- `send()` with `MSG_OOB` put a segment on the wire with a checksum nothing accepts, so urgent data never arrived
- `accept()` on an idle listener that has been set non-blocking answers `EWOULDBLOCK` instead of `EINVAL`
- A name server that says a name does not exist is believed for as long as it asks, instead of being asked again on every lookup
- A DNS answer that is not about the name asked is refused, including the record after a `CNAME`
- A first `ARP` that goes unanswered is retried within a second, so one lost broadcast no longer fails a connection outright
- Data a peer says it already holds is not retransmitted, so recovering from loss on send takes one round trip instead of one per segment
- Encrypted connections offer encrypt-then-MAC (RFC 7366) and the extended master secret (RFC 7627); a cached session that predates this is discarded rather than resumed
- A certificate that marks an extension critical is refused unless this stack enforces that extension, and `nameConstraints` and extended key usage are enforced
- Every command is about 3 KB smaller: 90 KB off `C:` across the twenty-eight of them
- `NetTrace LOOPBACK` was accepted and ignored, capturing the wire instead
- The installer said "already exists (version 0)" when asked to replace an AmiNetXDuo it had found
- The guide said this needs a 68020, OS 3.0 and 4 MB. It needs any 68000, OS 2.04 and 1 MB
- `netstat -h` is documented

**`bsdsocket.library` and the commands must be installed together in this release**: the library's revision and the private status interface both moved, and a command from 0.21.0 will refuse to talk to this library rather than misread it.

- `NetShutdown` tells every program using the network to stop, the same `SIGBREAKF_CTRL_C` AmiTCP and Roadshow send, waits `TIMEOUT` seconds for them to close the library, and then shuts the stack down and gives its memory back. It used to take the interfaces down and leave `httpd`, `nc` and everything else running against a network that had gone, with the library resident until a reboot
- `NetShutdown` names the programs that did not let go, and returns `WARN` rather than `OK` when there are any
- `ShowNetStatus USERS` lists the programs that have the network open and how many sockets each holds
- The ARexx `KILL` command tells the programs using the network to stop and gives the stack back, the same as `NetShutdown`. It used to take the interfaces down and leave them running against a network that had gone
- `HARDWAREADDRESS` in `DEVS:NetInterfaces/<name>` sets the card's address, so two machines that shipped with the same one can both be on the network
- `DOWNGOESOFFLINE` in the interface file is acted on. The setting worked when a program asked for it and was dropped when the file did
- `REQUIRESINITDELAY=YES` waits a second between opening a card and using it, for a card that needs it. The original Ariadne is the one Roadshow names
- Every other Roadshow interface-file keyword this stack does not act on is reported by `CheckNetConfig`, one line each, with the reason. They used to be accepted and silently ignored, which reads the same as working
- `HARDWARETYPE`, `BROADCASTADDRESS` and `DESTINATIONADDRESS` no longer report as unknown keywords in a Roadshow configuration file

## 0.21.0

- The name servers a router advertises are listed by `ShowNetStatus` and handed to a program that asks, instead of only being used behind the scenes. The configuration had nowhere to keep an IPv6 address, so every report showed none while lookups went through one
- The search domains a router advertises are used, so a short name resolves on a network with no DHCP server
- A name server a router withdraws stops being used, instead of answering for the rest of the session

- `-4` and `-6` on every command that resolves a name: `ping`, `traceroute`, `host`, `fetch`, `telnet`, `tftp`, `whois` and `sntp`, beside `nc` and `iperf` which already had them. On `host` they choose which records to ask for; everywhere else they pin the family the connection goes over. Giving both is an argument error, and a name that has no address of the family asked for says so instead of saying it cannot be resolved

- The Shell in the browser shows the directory you are in, and gives a command 16 KB of stack instead of 4 KB, so something that reaches the network runs without typing `stack` first

- A name with both an IPv4 and an IPv6 address is reached over IPv6 on a machine that has a working IPv6 address. The lookup for the IPv6 address was refused inside the resolver before a question ever went out, so every name came back IPv4 however the network was set up
- `ShowNetStatus` prints a link-local address as `/64`, which is what it is, rather than `/10`
- `AddNetInterface QUIET` in `S:User-Startup` says why a boot came up with no network. It used to swallow the missing interface file, the stack that would not start and the interface that would not come online along with the running commentary
- `QUIET` prints errors in every command that takes it. `ConfigureNetInterface`, `RemoveNetInterface`, `NetShutdown`, `AddNetRoute`, `DeleteNetRoute`, `GetNetStatus`, `CheckNetConfig`, `hostname`, `arp` and `ShowNetServices` all used to silence their own failures with it
- `ShowNetStatus QUIET` is gone. It suppressed two error messages and printed the whole report regardless; `GetNetStatus` answers the same questions with a return code

- An interactive `ssh` session works from the Shell in the browser. `ssh host command` had always worked and `ssh -t` hung for ever: the terminal was asked to write nothing at all, and it held that request waiting for room it did not need
- The installer offers to serve a drawer and a Shell in a browser when the machine boots. It defaults to no
- The installer's yes/no answers were inverted: clicking "No" to answering `.local` turned it on
- `httpd -T` needs no file name. It finds the page itself and says which one it took; `PAGE=<file>` names another, and a `-T` that can find no page refuses to start rather than serving a terminal that is not there
- `httpd` serves its terminal page compressed to a browser that asks for it: 121 KB instead of 400 KB, and 1.1 seconds off an A1200 instead of 3.6
- Reopening the terminal costs 0.05 seconds instead of a fresh copy of the page: the browser still asks every time and is told nothing has changed
- `traceroute` stops when you press Ctrl-C, instead of abandoning the hop it was on and carrying on to the next one
- A program that opened `bsdsocket.library` and exited without closing it no longer writes into the memory its task occupied when a packet arrives afterwards
- `httpd`'s terminal is a real AmigaOS console rather than a pipe wearing its hat. `ssh` asked it to stop echoing for a password prompt and it could not, so the password was drawn on the screen as it was typed. It stops now, `Ed WINDOW=* <file>` and `More` work, and a program that asks how big its window is gets an answer
- The terminal can be got back. A browser that vanished with the network held it for ever and the machine had to be restarted; a session that stops answering is released for the next visitor, Reconnect takes one that is still answering, and a Shell that will not stop is let go of after five seconds

- A machine that nothing has named calls itself `amiga-490007`, after the last three octets of its card's hardware address, instead of `amiga`. Every unnamed machine used to claim `amiga.local`, so on a network with more than one of them each new arrival took a working machine's name away while its address carried on answering
- `hostname`, `ShowNetStatus`, `gethostname()`, the name given to the DHCP server and the `.local` name agree on a machine nothing has named. It used to call itself `localhost` to a program and `amiga.local` to the network

- A name looked up once could answer a different, shorter name afterwards. The cache compared only as far as the name being asked for, so a lookup of `bank.example.com.evil.net` would answer every later lookup of `bank.example.com` from it, for as long as that record lived
- A short name resolves. `ssh playhouse2` failed where `ssh playhouse2.local.tinic.net` worked: the domain the DHCP server hands out was thrown away whenever the configuration named one of its own, the newer option carrying a list of domains was never asked for, and the `SEARCH` line in `DEVS:Internet/name_resolution` was read, reported by `ShowNetStatus`, and never used for anything
- `ShowNetStatus` says which domains a short name will be tried under

- `ConfigureNetInterface eth0 MDNS=YES` starts answering to `<name>.local` on an interface that is already running, and `MDNS=NO` stops. An interface brought up after the machine started said it was answering and was not: the setting was recorded and the responder was never told, and an interface removed and added back inherited whatever the last one had

- `httpd`'s terminal is a real terminal. AmigaDOS ends a line with a single character where a terminal expects two, so every directory listing used to walk off the right of the screen a step at a time, and colour came out as the codes that were meant to produce it. It also has the editing a Shell should have: history on the cursor keys, a line you can move around in, and a window that resizes

- Ariadne and Ariadne II carry traffic. Both cards took an address and then no connection would open: we told the driver that copying each frame out had failed, for every TCP frame, while the frame sat complete in the card's buffer. Most drivers never ask, so it went unseen on every other card; Ariadne's asks and refused the frame. An Ariadne now reads faster than any other card we have measured
- A card that refuses a frame says why, naming what the driver reported

- `httpd -T <page.html>` serves an AmigaDOS Shell in a browser at `/shell`, over a WebSocket. It is 44 ms to the prompt and about 23 ms from pressing Enter to seeing the output on an A1200, which is not far off a Shell on the machine itself. **Anyone who can reach the port gets that Shell**; there is no password, as there is none on the drawer `httpd` already shares

- `ConfigureNetInterface` changes a running interface's address, netmask and gateway where it stands, instead of the interface having to be taken out and put back
- `ConfigureNetInterface CONFIGURE=DHCP` renews one interface's lease, and `RELEASE` gives it up, without restarting the network
- `hostname` reports the machine's name and which of the four places it came from, and sets it
- Reading the configuration lost 12,616 bytes every time, the whole hosts and services database, unless the caller happened to free it
- A command run against a half-finished install says so, instead of failing every call with an error that names nothing

- `if_freenameindex()` freed whatever happened to lie above its own return address instead of the pointer it was given, which lost a block of memory each call at best and corrupted the machine's memory list at worst. `if_nameindex()` wrote its error code through the same wrong place. Both had silently been compiled to take their arguments on the stack while every caller passes them in registers

- A program that sends to a closed port is told so. 0.17.0 said this and it was not true: the stack learned the ICMP error, but nothing in the library handed it to the socket that caused it, so a UDP send still waited out its timeout and a TCP connect reported "connection refused" whatever the router had actually said
- The commands stop losing 2568 bytes every time `host` runs. It was the only client command that never closed the library it opened

## 0.20.1

- `AddNetInterface` adds an interface to a network that is already running. It never did: against a running stack it opened the library, waited for any address the machine happened to have, and reported success without adding anything, so an interface taken out with `RemoveNetInterface` could not be put back until a reboot
- `AddNetInterface` says when it did not work. It now fails when the interface was refused, naming the device, the file or the slot, and warns when the interface attached but has no address; success means an interface that is addressed, or one configured to stay down
- An interface added back after a removal can transmit. Its reader threads were being given memory the library had already registered elsewhere, which ThreadX refused, leaving the interface attached and addressed with its link down
- A program can add an interface through the library, `NETCTRL_INTERFACE_ADD` alongside the existing remove
- An address change no longer signals a program that has exited. A program that asks for `SBTC_SIG_ADDRESS_CHANGE_MASK` and then quits without closing the library used to leave a base behind that the stack still signalled, writing into memory the machine had given to something else; it is now skipped, and named on the serial log
- The commands stop losing 2568 bytes of memory every time they run. Starting the network means keeping the library open, or the stack would go down again with the command; the library holds that reference itself now, so a command closes its own base like any other program. Ten `AddNetInterface` runs cost what one does
- The commands that read the network's state say "network not started" once rather than twice
- `ShowNetStatus` on a machine with no interfaces configured and no drivers installed said what to look at and then listed nothing, which is the machine that heading is for
- `AddNetInterface` says when `LIBS:bsdsocket.library` is missing rather than only that the network would not start
- `ShowNetServices` says when more services answered than it had room to show, and `fetch` on a 68000 says there is no `tls.library` for one rather than that none is installed
- `AddNetRoute` finishes two sentences that stopped mid-clause
- TCP acknowledges by how much data is outstanding rather than by counting segments, with the threshold taken from the receive buffer and ramped up from two full segments as a connection opens. On a 68020 with a PIO card that is 387 fewer acknowledgements for every megabyte read, each one a frame the processor built, the driver sent and the other end handled; reads there are 24% faster than 0.20.0 and now ahead of Roadshow. A small machine is unaffected either way, because free memory sizes the window there long before this does
- A receive window that had drained less than it had filled was advertised as though four gigabytes had come free, on every such read. That is most reads on a machine slower than the other end

## 0.20.0

- Bringing the network up takes 2.5 seconds where it took 8, measured to the point where both an IPv4 and a global IPv6 address are usable rather than to the point where the command returns. IPv6 is now configured before the wait for a lease rather than after it, so the DHCP exchange and the IPv6 work overlap instead of running one after the other, and a boot pays for the longer of the two
- A DHCP lease is taken as soon as the server acknowledges it, and the RFC 5227 probes for a duplicate run alongside it rather than in front of it. The same frames go out; an address in use elsewhere is now found seconds into use rather than ahead of it, and is still declined
- Duplicate address detection sends one solicitation per address instead of three, which is the default RFC 4862 itself gives
- The router solicitation goes out while the link-local address is still tentative, as RFC 4861 allows. Address autoconfiguration no longer waits for duplicate address detection to finish before it can start, and completes about two seconds earlier
- Timer expiration is processed where the tick is delivered. A pending timer used to hold the timer wheel still until a separate task ran, and every tick in between was counted as time but did nothing, so DHCP retransmission backoff, the T1 and T2 lease timers and the stack's own one-second work all ran late under load
- Waiting for an address waits on the notification the stack already had instead of looking fifty times a second. A wait for a DHCP server that never answers cost 1,500 passes over every interface, each one contending with the threads it was waiting for
- `RemoveNetInterface` takes a single interface out of the running network, closing its SANA-II device so the hardware is free and releasing its configuration slot so the same name can be added again. An interface still carrying TCP connections is refused unless `FORCE` is given
- The commands that list interfaces no longer read past the end of their own table when the library reports more interfaces than they have room for, which a half-installed pair of library and command could do
- TCP carries the RFC 1323 timestamps option. Round trip times are now measured from the timestamp the other end echoes rather than inferred from which segment an acknowledgement covers, so a retransmitted segment still yields a sample and the retransmission timeout follows the real path instead of drifting; PAWS rejects a segment whose timestamp has gone backwards. It costs the write direction about 5%, which buys the read direction nothing and loses it nothing, and reads are what a file transfer spends its time on
- TCP offers the RFC 1323 window scale option, so a receive window is no longer capped at the 65535 the field holds. On a local network this changes nothing measurable, because the window was never what limited a transfer there; it is the long or fast path, where a window that small cannot keep the wire busy, that this is for
- A connection that negotiates window scaling now also carries the timestamp and selective-acknowledgement options it agreed to. The scale option ended in a byte that reads as end-of-option-list, so anything written after it was invisible to the other end

## 0.19.1

- The stack's timer now wakes from the vertical blank, and on every second frame rather than every one, instead of issuing a timer.device request for each tick. The clock is still taken from the E-Clock so nothing about timing changes; what goes is the request round trip and half the wakeups, and other work on the machine while the stack is resident runs about 13% faster on a 68000 and 2.5% on a 68020
- Memory the stack allocates asks for Fast RAM before anything else. A packet pool or a thread stack placed in Chip is contended with the chipset, and that cost is paid by everything else on the machine rather than by the stack

## 0.19.0

- A received TCP or UDP checksum is verified as the frame is copied rather than by walking the packet a second time. The SANA-II copy already reads every longword, so it returns the sum it saw; fragments, IPv6 and anything that is not plain TCP or UDP still take the ordinary path. Listed under 0.18.0 but built out of that release
- Handing the stack between an application task and the network threads no longer wakes a scheduler task to do it. Every socket call crossed that boundary twice and paid two context switches each way for work the yielding task can do itself; a bulk transfer is about 2% shorter
- `WaitSelect()` with a timeout no longer starts a timer it does not use. A call that finds a socket already readable never blocks, and was still opening, arming and cancelling a timer.device request every time: loopback throughput rises about 4%
- `select()` clears only the descriptors the caller named rather than all 1024
- Every binary now says which processor it was built for, so `Version full file LIBS:bsdsocket.library` answers it. The archive ships one of each and nothing on the file said which

## 0.18.0

- An `https:` handshake no longer stalls the whole stack while it does public-key arithmetic. The AmigaOS ThreadX port only reschedules at a ThreadX call, and a scalar multiplication makes none, so the IP thread could not answer the network for tens of seconds at a time and the far end gave up and reset the connection. The arithmetic hands the machine back between iterations now
- Copying a received frame is faster on a 68000 when the source and destination disagree in their low address bit. A word or longword access to an odd address is an address error on that part, so the whole copy falls back to a byte loop -- which is eight of the sixteen alignment pairs, not a rare tail
- The 50 Hz timer task stops doing a 32-iteration software divide every tick. It kept its uptime in milliseconds, and converting an E-Clock reading needed a divisor too large for a 68000's `DIVU`, in the highest-priority task on the machine
- **mDNS is off unless an interface asks for it.** Answering `.local` is now `MDNS=YES` in that interface's file in `DEVS:NetInterfaces`, and an interface file that does not mention it gets no responder: on upgrade, a machine that answered `.local` stops until the keyword is added. The responder joins a multicast group on the interface, so every `.local` query any machine on that network sends became work for this Amiga whether or not it concerned this one, and on a 68000 that is felt by everything else. When no interface asks, it is not started at all. The installer asks, and `ShowNetStatus` says which interfaces are answering
- `fetch https://` says when a server gave up on a slow handshake rather than only that the connection closed. Some servers allow about 15 seconds for a handshake and a three-certificate chain costs this hardware more, which looked like a fault in the trust store or the configuration and is neither
- An ssh handshake is several times quicker. The curve25519 field arithmetic is hand-written now, one multiply and one square where the compiler emitted a call per limb: 1.65x on a 68020, 4.47x on a 68060 and 4.74x on a 68000, measured on a real handshake rather than a bench
- `ssh` is installed on a 68000. It was built for the 68020 only and the installer copied nothing below that, on the grounds that it would be slow; the archive carries one build per processor now and the installer picks the one this machine can run
- `https:` works on a 68000. A TLS 1.3 handshake against an RSA-2048 server took 232 seconds at 13 MHz and now takes 60, because the limb multiply-accumulate the handshake spends half its time in is hand-written for the parts with no 32x32 into 64 multiply, which is the 68000 and the 68060 both
- A 68060 TLS transfer costs a third less processor time, from the same multiply-accumulate: 7,473 samples down to 5,108 across two handshakes, with the function itself 4,853 down to 2,491
- A program that closes `bsdsocket.library` and then keeps using it no longer takes the machine down. Each opener gets its own library base, and freeing it meant a later call jumped into whatever had claimed that memory since; the base is kept now and answers such a call with zero. AveNTP does this and could not run at all
- `https:` reaches servers that require TLS 1.3. The record layer read the 1.3 inner content type, one byte, into a two-byte field: on a little-endian host that byte lands in the low half and is the content type, on a 68k it lands in the high half over whatever was in the low half, so every 1.3 handshake ended in an unexpected-message alert having decrypted the record correctly. RSA and ECDSA server certificates both verify
- A TLS transfer costs 40% less processor time. Six loops in the vendored bignum, multiply, square, add, subtract and the modular reduction, were doing by hand what `src/crypto68k` already had in 68020 assembly over the same limb type, and the GCM authenticator ran a byte at a time where a longword does; measured across two handshakes at one clock, 6,557 down to 3,902 samples
- A 68060 no longer traps on the 64-bit divisions in the crypto path. The helper that exists to supply that division was itself emitting `divu.l` in the 64/32 form, which a 68060 does not implement and 68060.library emulates one instruction at a time
- A 68020, 68030 or 68040 multiplies 32x32 into 64 bits with one instruction. It was four 16-bit multiplies on every target, which is what a 68000 needs, and what a 68060 needs because it dropped that form
- Everything the archive installs is stripped now. The three libraries in each drawer, `ssh` and the profiler in `Developer/` each carried a symbol table nothing on the Amiga reads: 13% of `ssh`, 11% of `bsdsocket.library`, 20% of `usergroup.library`, around 200 KB of files in all, and less than that off the download, which was already compressing them. The commands were stripped before this

## 0.17.4

- `ssh` no longer installs on a 68000, where it could only crash. It is built for the 68020 and the whole `C:` drawer was copied to every machine, so a 68000 owner was given it, ran it, and took an illegal instruction. The page that explains why a 68000 gets no encrypted connections now names it too
- `ssh` has a build for the 68060. Its inner loop is curve25519, which carries eight 64-bit `MULU.L` per field multiply and 21,482 field multiplies per handshake; the 68060 dropped that instruction and traps every one of them to 68060.library. The 68060 build has none
- File server reads are close to write speed now. The receiver announced re-opened window space a single segment at a time, so a bulk read was paced by ~1050 window-update round trips per megabyte; announcing at half the receive buffer instead takes a 68020 fitz read from 640 to a steady 1700+ KB/s, writes unchanged

## 0.17.3

- The three libraries are smaller. `bsdsocket.library` drops 10,104 bytes, from 349,244 to 339,144, by collecting the sections nothing reaches and giving internal linkage to the 33 symbols only one file uses

## 0.17.2

- A machine that installed 0.17.0 or 0.17.1 no longer stops part way through its Startup-Sequence. The line the installer writes into `S:User-Startup` runs `AddNetInterface`, which opens `bsdsocket.library`, which brings the stack up and waits for DHCP; the first lease arrived while the library still held the lock that the code answering it wanted, and neither side moved again. A static address was unaffected

## 0.17.1

- The archive is compressed. Every release before this one packed every file whole, so the download was about twice the size it needed to be: 0.17.0 is 86 files at a 100.0% ratio. Nothing else in it differs from 0.17.0

## 0.17.0

- A program that sends to a closed port is told so instead of waiting out its timeout. ICMP error messages never reached the sockets that caused them, so a UDP send to a port with nothing listening blocked until it gave up, and a TCP connection to an unreachable host did the same
- A name ending in `.local` is no longer sent to the name server the router handed out. It leaked on the IPv6 path always, and on every path in the smallest build, which published the names of machines on the local network to whoever runs that server. A reverse lookup of a self-assigned `169.254` address leaked the same way and timed out once per line in `ShowNetStatus` and `netstat`
- A reply to a name lookup is accepted only from the server it was asked of, and only if it carries the question it answers. Either one missing was enough for a forged reply that guessed a sixteen-bit number to be believed and cached
- A cached name is no longer held for sixty-eight years when a server sends a time-to-live with its top bit set
- The address a DHCP server hands out is announced on the network, so other machines reach it at once instead of after their own records expire. If another machine is already using it, that is now reported rather than silently worked around
- A program can ask to be signalled when the machine's address changes, a lease arriving, changing or being lost, rather than polling for it
- Closing a connection is quicker when the last acknowledgement is lost: the far end's repeated goodbye is now answered instead of ignored, where before it retransmitted until its own timer ran out
- A machine that is sent a stream of packets it must refuse no longer answers every one of them, which was a way to make it flood a third party, and answers none at all to a packet sent to a group address
- A transfer no longer stops for good when the far end runs out of room and the message saying it has room again is lost. The stack is meant to keep asking until an answer comes, and in the common case it was not asking at all
- A secure connection is no longer accepted for the wrong machine. The name in a certificate was being read from the wrong field, so a certificate issued for one set of addresses was accepted for another it happened to name
- Certificates signed with MD5 or SHA-1 are refused, as are RSA keys shorter than 1024 bits. This can stop a connection that works today, typically to an old device on the local network; certificates you have placed in DEVS:Internet/certificates yourself are unaffected
- Two certificate authorities that vouch for each other used to make the library loop without end while checking a chain. It now gives up and reports the chain as untrusted
- A server that breaks off a secure connection mid-transfer is reported as an error rather than a normal end of file, so a truncated download no longer looks like a complete one
- Session keys are wiped from memory when a connection closes, and remembered sessions expire after a day on machines with no working clock, where they previously never expired
- A large reply that arrives split into pieces is now put back together instead of vanishing. A machine that could not do this saw big replies simply never arrive, and the program waiting for one timed out with nothing to show for it
- An IPv6 address the router hands out can now be taken back. With one router setting, the address was kept for ever and nothing short of a reboot removed it, so a machine that moved networks kept an address belonging to the old one
- On a network that only speaks IPv6, the machine can now look up names. It previously got an address and could reach numbered addresses but could not resolve a single name
- A name that does not exist is reported as not existing straight away, instead of every name server on the list being asked in turn and the whole retry ladder run out first
- Names spelled with capital letters resolve. Some name servers answer in lower case and the reply was being rejected as if it were for a different name
- A name server answering about one name can no longer slip in an address for a different one, and a reverse lookup checks that the reply is about the address that was asked about
- A name whose address has changed is no longer remembered past the time the server asked for it, even while a program keeps looking it up
- Sharing a folder over the network refuses a request that describes its own length in two contradictory ways, which is how a machine in the middle is made to see a different request than the server does. Some older programs send both and will now be refused
- A file uploaded to the shared folder in pieces is now subject to the same size and time limits as any other, so a handful of very slow uploads can no longer occupy every connection
- Closing a program that was capturing network traffic no longer frees the capture buffer while it is still being read
- A connection request from a network the machine cannot reach, and a stream of packets it must refuse, are both answered at a bounded rate rather than one for one
- Asking to send more than fits in one packet on a raw socket now reports an error instead of reporting success and sending nothing
- A folder shared over WebDAV answers the properties a client actually asked for, instead of all of them every time, and says plainly when it does not keep one that was asked about
- Locking a shared folder now stops anyone else adding or removing files in it, which is what taking the lock was for
- `TCP:` no longer appears as a drive. It was claiming to be a validated disk with a million blocks free, so `Info` listed it and Workbench drew an icon for it. It is a stream, like `CON:` and `PIPE:`, and now says so; `Type TCP:host/port` and everything else that opens it are unchanged
- The commands are about half the size. `ping` was 33,020 bytes and is now 15,860; `host` was 15,728 and is now 9,436. Three things did it: the diagnostics they print are one line instead of a paragraph, they no longer carry a symbol table nothing reads, and six of them were pulling in a C++ memory allocator and the C library's file machinery through a single `atexit()` call none of them needed. Every failure still names its own cause, and the guide has the explanations that used to be printed

## 0.16.9

- `bsdsocket.library` is 16 KB smaller. It was writing diagnostic messages to the serial port on every build, and nothing on an ordinary machine is listening to that port. Reporting a fault now needs a build made for it, which the developer documentation explains
- The smallest 68000 build drops the ARexx host from the `AMITCP` port, taking another 8 KB and an 8 KB stack with it. `WaitForPort AMITCP` still works, so a startup script still waits correctly; what no longer answers is a script that sends commands to the port
- The same build also drops the `TCP:` device, for another 4 KB. Reaching the network as a file, as in `Type TCP:host/port`, needs one of the other builds; everything that opens a socket is unaffected. Altogether the smallest build is 24 KB smaller, 218 KB to 194 KB
- An IPv6 connection through a router with a narrower link than the local one now works. The stack listens to the router's report of how much it can carry and sizes its packets to it, having previously ignored the report and sent packets that could not get through. A report claiming an implausibly small size is refused rather than believed, and a report is only accepted from a machine actually being addressed, so a stranger cannot slow a connection down
- `MTU=` in `DEVS:NetInterfaces` had no effect and now does, downwards from whatever the driver reports
- Ctrl-C stops a name lookup, and a lookup that cannot be answered gives up when its timeout says to. A 30 second timeout was being applied to each attempt in turn rather than to the whole call, so a name server that never replies held the program for over two minutes with one server configured and closer to thirteen with five, and nothing could interrupt it
- Looking up a name while another program is looking one up no longer reports the name as not existing
- A lookup that failed because no server could be reached is now distinguishable from one that failed because the name does not exist
- An address a DHCP server hands out is checked for a machine already using it, and refused if there is one. Bringing the network up takes about three seconds longer as a result, which is the check itself waiting for an answer that should not come
- A server program can now hold the queue of waiting connections it asked for. `listen` accepted a backlog figure and kept one connection regardless, so a second caller arriving before the first was accepted was turned away
- A UDP socket that has named its peer accepts datagrams from that peer only. It was accepting anything sent to its port, from anyone
- `IP_TTL` and `IP_TOS` now reach the wire on TCP and UDP rather than being stored and ignored, and four more options stop reporting a value they never applied
- Multicast options set with a two-byte value are read correctly. A `short` was read as a single byte, so `IP_MULTICAST_TTL` came out as zero and the datagram never left the machine
- Asking for a socket option that belongs to a different kind of socket is refused rather than answered with an invented value
- A connection request sent to a broadcast or multicast address is discarded instead of answered
- An IPv6 router that advertises a prefix as usable but not local now results in a working address, every interface asks for a router rather than only the first, and the stack stops asking on the schedule the standard sets instead of giving up after three tries
- `Info TCP:` no longer prints a name read out of low memory, which appeared as garbage characters

## 0.16.8

- Reading is faster on a 68030, and how much depends on the machine. On an emulated A3000 a 4 MB transfer went from 796 to 1714 KB/s; a 68020 is unchanged and a 68000 is a couple of percent slower, because on those the machine itself is the limit and not the network. Three changes together: the stack now tells the far end which segments arrived after a gap, tells it when a segment arrived twice so it can undo a needless retransmission, and measures the retransmission timeout instead of assuming one second
- A certificate chain is refused unless every issuer in it is marked as a certificate authority. Without that check, anyone holding an ordinary certificate from a trusted root could sign one for any name and it would be accepted
- Three faults found by fuzzing, each reading one byte past the end of a message: an ASN.1 tag, a ServerHello, and a CertificateRequest. All three were fixed on 31 July and had not reached a released build until now
- A second TLS connection opened while the first is busy no longer risks reading the first one's data. Two files this project keeps its own copy of had missed the fix
- `ping fileserver` now tries `fileserver.your.domain` when the short name is not found. The domain a DHCP server supplies was asked for and then discarded, so a machine addressed by DHCP had no default domain at all
- `ShowNetStatus` says where the host name came from, the interface file, DHCP, `ENV:HOSTNAME` or nowhere. A stale `ENV:HOSTNAME` that outranks a newer setting is now visible instead of puzzling
- An interface's `ID=` is used as the host name when nothing else sets one
- `fetch` no longer writes the server's real response into the file as though it were the body when the server sends an interim reply first, and follows a redirect to a relative address instead of trying to resolve it as a host name. It also sends the port in the `Host:` line, so a server on a non-standard port gets the right site
- A `group` file with Mac line endings no longer corrupts memory as it is read
- `IPV6_MULTICAST_HOPS` of 0 keeps the datagram on this machine instead of putting it on the wire, and a raw IPv6 socket can no longer set the checksum offset and get the V6ONLY flag instead
- The user guide is in the archive. `Docs/` has been shipping with nothing in it but the ReadMe since the guide moved in July, and the installer's own final page tells the reader to look there
- The smallest 68000 build is compiled on every CI run. It ships, and until now it was first compiled during the release job

## 0.16.7

- Reading is back to the speed it was at 0.16.4. A change in 0.16.6 stopped the stack sending the duplicate acknowledgment that tells the far end a segment is missing, so every lost segment waited for a timeout instead of being resent immediately. Reads on a 68020 with a real card fell from 395 to 242 KB/s and on a 68000 from 125 to 102; writes were unaffected. The receive window that release also widened went back to what it was, having been measured as worth nothing once the acknowledgments work
- `httpd` serves a drawer over read-write WebDAV, so a drawer on this machine can be written to as well as read from Windows, macOS and Linux, files and drawers can be created, renamed, copied and deleted from the far end's own file manager. Deleting or copying a large tree no longer stops the server answering anyone else while it runs
- A file whose name is longer than the filesystem accepts is refused instead of being silently shortened. On a floppy that cuts at 30 characters, two names differing only after the thirtieth were the same file, and writing the second replaced the first

## 0.16.6, withdrawn

This release was taken down. The read speed below was measured on a test rig that reorders packets, where the change responsible was rewarding the loss recovery it had switched off; on real hardware reads got slower, not faster. 0.16.7 puts it back. The entries are kept as a record of what was claimed.

- Reading is about twice as fast. A 4 MB file off a file server on a 14 MHz 68020 went from 979 to 1953 KB/s. The receive window was exactly 32768 bytes, which cannot hold a 32 KB block of application data plus the header in front of it, so every block arrived in two instalments and each instalment cost a full round-trip wait. It is now 33 whole Ethernet segments. A program holding five or more sockets at once was never affected and does not change
- Out-of-sequence data is acknowledged after it is queued rather than before, so a segment that closes a gap is no longer reported as though the gap were still open. The far end was retransmitting data that had already arrived

## 0.16.5

- A `send()` that takes only part of what it was offered now reports the part it took. A program that resent the remainder was sending some of it twice, which showed on large transfers and not on small ones
- The Developer drawer's `Profile` names functions inside `bsdsocket.library`, so a profile of an ordinary program shows where the stack spent its time rather than one bar for the whole library. A library it cannot read is still named, as before
- `httpd` serves a drawer over HTTP and read-only WebDAV, so this machine can be mounted as a drive from Windows, macOS and Linux with nothing installed at the far end, Finder's Connect to Server, Explorer's Map network drive and the Linux file manager all speak it. `httpd Work:Public 8080`. It answers several clients at once, and it refuses any address that leaves the drawer, including the AmigaOS form `/RAM:` that a check for `..` does not see

## 0.16.4

- TCP transfers are faster. A megabyte over the wire on a 14 MHz 68020 went from 234 to 283 KB/s and over loopback from 610 to 708 KB/s, by taking two costs out of the scheduling underneath the stack rather than out of the protocol: a thread handing work to another thread no longer wakes a third one to do it, and the lock taken around every critical section is no longer a function call. The same work is removed on every processor, but 68020 is where it has been measured. Neither change alters what the stack sends
- A stream read that the already-received data covers no longer takes the lock the stack uses to enter the network kernel. It reached no network state to need it, and a program that reads in small pieces paid for one on every call

## 0.16.3

- DHCP asks for an address under the same client identifier Roadshow uses, so a machine keeps the address and the router reservation it had before the stack was changed. Without it the router treated the same card as a different machine and handed out a different address, which broke every reservation and every note of "the Amiga is at". The request also asks for the domain name and the static route list on a DHCP interface configured in `DEVS:NetInterfaces`, which only an interface configured by hand used to get
- The internet checksum is a quarter faster, and every packet pays it in both directions: 201 to 150 nanoseconds a byte on a 14 MHz 68020, and 24% off it on a 68000. It was the most expensive thing the stack did per byte
- The copy every received frame is handed through is 8 to 13% faster, at all four alignments a card can present it at, and the packet handling built on that copy moves with it

## 0.16.2
- The installer's "no network card driver" message no longer appears before the page it tells the reader to use. It came up first, ended the installation, and advised choosing "Intermediate User", on a page that had not been shown yet and could not be reached
- Keeping an existing interface configuration says that it is being kept as-is and not checked, so a card or driver that has changed since it was written is not silently assumed to still be there
- The installer asks which build to install instead of only detecting one. The processor it finds is still the default and a novice install is unchanged, but a disk being prepared on one machine for another can now be given the right library. The choice names what the smallest build leaves out
- `ShowNetStatus` reports which stack is running and which build of it, and `GetNetStatus VERSION` prints the same for a script. Both report the LIBRARY's version rather than their own: `C:` and `LIBS:` are updated separately, so a machine can have new commands over an older library and the one in memory is the one worth knowing about. Neither starts the network to find out
- Every file says which release it is from. `Version full file C:ping` reads `ping 0.16.2 (1.8.2026) AmiNetXDuo <commit>`, and `bsdsocket.library` answers at all, it carried no version string before, so there was no way to tell an installed copy apart. One number for the whole set instead of a private one per command, the date from the build rather than from whoever last edited the file, and the commit so two builds of the same release can be told apart. The name is in there because Roadshow ships commands called `AddNetInterface`, `ping`, `arp` and `netstat` too
- `STATE=down` on the only interface no longer stops the network library opening. It could not be undone from the machine it happened on: nothing could open the library, so there was no `Online` to bring the interface up with and no `ShowNetStatus` to see it, editing the interface file was the only way out
- `AddNetInterface` on an interface configured down says so, instead of advising a check of the cable
- `NetStackQuery()` and `NetStackControl()` are published, at -0x366 and -0x36c, so a third-party `netstat` or `ifconfig` can be written. They are what `ShowNetStatus`, `netstat` and `arp` are built on and nothing else. `aminetxduo/netstatus.h` joins the Developer drawer, and a caller checks `lib_Revision` against `AMI_NETSTATUS_MIN_REVISION` before calling. Published means fixed: `NetStatusHeader` and every `NETCTRL_*` request structure are part of the interface from here on
- Correction to 0.16.0: that release listed "Closing a TLS connection while another program is using one no longer risks reaching through the closed one". The change is real and stays, but it hardens something a program could not actually reach, both writers of the connection registry already hold `Forbid()` across the whole update, and every lookup is a task asking for its own connection. It should not have been listed as a fault anyone could meet

## 0.16.1

- `AddNetInterface` that cannot bring an interface up gives the machine its memory back. A failure after the card had opened, a PCMCIA card in the slot that will not initialise, a cable that is not there, no DHCP answer, left the network running with nobody using it, and the memory it holds was gone until the machine was switched off. Measured at 580,704 bytes on a machine with 8 MB free, and about 400 KB on a 1 MB one, which is most of what such a machine has
- `AddNetInterface` no longer says an interface came up when it did not. After one failure of the kind above, every later run reported success against the network the failed one had left behind, so a machine with nothing on the wire looked configured
- The network can be started again after a failed attempt. Once one had failed, the count of who was using the stack could never reach zero, so it could not be taken down and could not be restarted; a reboot was the only way out
- A card that is fitted and will not answer is no longer reported as a missing driver. `AddNetInterface` said "There is no cnet.device on this machine" at a machine whose cnet.device had just opened, because it looked for the driver file in four directories instead of asking the card. It now asks, and says that the driver and the unit number are not what to look at
- `AddNetInterface` gives back the library it opened when it finds another TCP/IP stack installed

## 0.16.0

- Two `BeginInterfaceConfig()` calls for different interfaces at the same time no longer risk one of them never being answered, which left the program that made it waiting on its message forever
- Starting a packet capture on a machine where the network had not yet read the clock no longer stops multitasking for the length of a device open, once for every frame captured
- Opening `usergroup.library` while another program is reading `DEVS:passwd` no longer stops multitasking for the length of that disk access
- `recvmsg()` and `sendmsg()` accept a control buffer declared with `CMSG_BUFFER()`. The macro did not give the buffer the alignment it exists to give it, and the library then refused about half of them, `MSG_CTRUNC` with no ancillary data on receive, `EINVAL` on send, depending on where the linker had put it
- `gethostbyname_r()` and `gethostbyaddr_r()` accept a buffer that does not start on a longword boundary. On a 68000 the first write into it was an address error
- `bpf_ioctl()` answers `EINVAL` for a buffer at an odd address rather than taking an address error on a 68000
- New `docs/ALIGNMENT.md`: every unaligned-access site and every thread and process stack in the tree, with the measurements
- Two programs joining a multicast group at the same moment no longer take the same tracking row. The one that lost never left its group when it closed, and the one that won dropped a group it did not join
- `TCP:` can be started again after `Status TCP: DIE`. Once it had been taken down, every program that opened the library afterwards got one with no `TCP:` device until the library was unloaded
- Two programs asking for the time at the same moment no longer collide over one timer request, which could take the clock back to zero and make anything measuring elapsed time see about 49 days
- Two programs configuring different interfaces at the same moment no longer swap each other's requests; the second is told the allocator is busy
- Closing a TLS connection while another program is using one no longer risks reaching through the closed one
- Closing a raw socket after the network has already gone down no longer leaves raw sockets unable to receive for the rest of the session
- A program that calls `WaitSelect()` with a timeout gets its signal bit back when it closes the library. Every open and close of `bsdsocket.library` used to cost the program one of the 32 signal bits it will ever have, so a program that opened and closed the network around each job stopped being able to allocate one after 32 of them
- Closing the network no longer costs a signal bit on the calling task when a socket call had to be abandoned partway through
- Expunging the library gives `timer.device` its open back, as does expunging `tls.library`
- A SANA-II device that will not give back a queued write no longer has the memory it is about to write into freed underneath it, which is what already happened for a queued read
- The raw-framing probe is off unless it is asked for, in a build that does not go through CMake as well as one that does. On a device that ignores `AbortIO()`, Commodore's `a2065.device` among them, it never returns
- Fixed three ways a hostile or broken server could read past the end of a buffer during a TLS handshake, and two more in the code underneath it. A certificate two bytes long, a 38-byte ServerHello and a zero-length CertificateRequest each walked off the end of the record buffer; a signature length was checked against the wrong bound; and every RSA modulus tripped a signed shift. On a machine with no memory protection a read past a buffer is not a crash, it is whatever happened to be next
- `ping`, `ShowNetStatus` and `AddNetRoute` give back the memory they read `DEVS:Internet` into. Each run lost about 12 KB until the next reboot, which on a 1 MB machine is roughly seventy runs
- `connect()` from a socket bound to one of the machine's addresses now leaves from that address instead of being refused
- New `Developer` drawer in the archive: the headers and linkable glue for everything this stack offers that the NDK does not declare, so a program built against it can call `if_nametoindex()`, `if_indextoname()`, `if_nameindex()` and `if_freenameindex()`, and name the IPv6 constants, without writing the vector offsets out by hand
- Expunging the library gives all its memory back. An open, close, expunge and reopen cycle used to lose 12,612 bytes of the machine's free memory every time, so repeatedly starting and stopping the network eventually ran it out
- A browsed service whose address did not arrive with it is now asked for, so a row that said "no address" gives one. Only the rows that need it wait, and the whole listing spends at most two seconds on it
- `ShowNetServices ALL` lists every instance of every type answering, rather than only the types. It costs one more listening window, not one per type
- A socket bound to one of the machine's addresses now sends from it. UDP and raw datagrams leave with the bound address as their source, and so does a TCP connection: on a machine with two interfaces, a `connect()` from an address on one of them leaves from that address rather than from whichever one the routing table preferred
- A destination the bound address cannot reach is refused with `ENETUNREACH`, on `connect()` as well as on a datagram. Such a datagram used to be handed to the stack and dropped inside it with the send already reported as successful
- `sendto()` and `sendmsg()` on a raw socket honour an IPv6 zone, `fe80::1%2` leaves by interface 2, as a UDP socket already did
- IPv4 multicast works: `IP_ADD_MEMBERSHIP`, `IP_DROP_MEMBERSHIP`, `IP_MULTICAST_IF`, `IP_MULTICAST_TTL` and `IP_MULTICAST_LOOP`, so a program that discovers things on the local network, SSDP, UPnP, a ported mDNS, can open the socket it expects instead of getting "Protocol not available"
- `bind()` to a multicast group address is accepted, which is how a program listening for a group is written
- The `68000-minimal` drawer leaves multicast out along with the other optional features, which is 3,888 bytes
- IPv6 multicast works too: `IPV6_JOIN_GROUP`, `IPV6_LEAVE_GROUP`, `IPV6_MULTICAST_IF`, `IPV6_MULTICAST_HOPS` and `IPV6_MULTICAST_LOOP`, with `struct ipv6_mreq` and the option numbers in the new `aminetxduo/in6.h`. A joined group is delivered to the socket that joined it and dropped when it closes. No Multicast Listener Report is sent, there is no MLD in this stack, so a group works on the local segment, which covers the link-local groups mDNS, LLMNR and SSDP use, and a switch that prunes by MLD snooping will not forward a wider one
- `bind()` to an IPv6 group address is accepted, as it already was for IPv4
- A socket bound to a multicast group can send to it. The bound group was treated as the address to send from, which no interface has, so every send from such a socket failed with `EADDRNOTAVAIL`, and binding the group then sending to it is how an SSDP client is written
- `recvmsg()` can now report which interface and local address a datagram arrived on, and its hop limit: `IPV6_RECVPKTINFO`, `IPV6_RECVHOPLIMIT` and, for IPv4, `IP_PKTINFO` and `IP_RECVDSTADDR`. A server on a machine with more than one address could not previously tell which of them a query was sent to, so it could only answer from whichever the routing table preferred
- `sendmsg()` can name the source address and outgoing interface for one datagram, and `setsockopt(IPV6_PKTINFO)` sets a standing one, so a server can answer on the interface a query came in on. An interface or address the machine does not have is refused rather than quietly replaced
- Raw ICMPv6 sockets take an `ICMP6_FILTER`, so a program watching for one kind of ICMPv6 message is no longer handed every neighbour solicitation on the network as well
- `sendmsg()` can set the hop limit of one datagram with an `IPV6_HOPLIMIT` object, which is what a traceroute over UDP is made of
- `IP_TTL` and `IPV6_UNICAST_HOPS` reach the wire on a UDP socket. They were stored and read back and never applied, so every UDP datagram left with the stack default whatever the program asked for
- `sendmsg()` on a raw socket takes the same source address and interface a UDP one does
- The loopback interface has a name and a number, `lo0`, from `if_nametoindex()`, `if_indextoname()` and `if_nameindex()`. A datagram over `::1` or `127.0.0.1` reports it like any other arrival instead of reporting nothing, and a send can name it
- New header `aminetxduo/cmsg.h` with the structures and `CMSG_*` macros the above needs. The NDK's own `CMSG_NXTHDR` cannot be compiled, it uses an `ALIGN()` no NDK header defines, and its `CMSG_FIRSTHDR` returns a pointer where it should return `NULL`; both are replaced, and `CMSG_LEN` and `CMSG_SPACE` added
- `ssh` asks for 8 KB of stack instead of 256 KB, and gives it back. Its deepest measured use is 5,008 bytes; the old figure was a guess made for a program this never built. And every invocation used to lose the whole 256 KB of the machine's free memory until the next reboot
- `ssh` closes `bsdsocket.library` when it finishes, and stops the console reader it started. Neither happened before: both are registered with `atexit()`, and on this compiler's startup code `exit()` ends the program without running anything registered that way. So every `ssh` left the network library with one more user than it had, which is enough to stop it ever being unloaded, and an interactive session left a reader process running and two of the program's 32 signal bits gone until the machine is switched off. An `ssh` that connects and finishes now costs the machine nothing at all, measured; it used to cost 4,224 bytes

## 0.15.1

- New `Developer` drawer in the archive: the headers and compiler glue for what bsdsocket.library has that the NDK does not declare. `if_nametoindex()`, `if_indextoname()`, `if_nameindex()` and `if_freenameindex()`; and the AF_INET6 names, `IPPROTO_IPV6`, `PF_INET6`, `INET6_ADDRSTRLEN`, `IPV6_V6ONLY`, `IPV6_UNICAST_HOPS`, `IPV6_TCLASS`, `IN6ADDR_ANY_INIT`, `IN6ADDR_LOOPBACK_INIT`, the `IN6_IS_ADDR_*` macros, `struct sockaddr_storage` and `AI_ADDRCONFIG`. Put its `include` on the compiler's include path, `#include <proto/aminetxduo.h>`, and open `bsdsocket.library` as usual; there is no second library and no link library. `Developer/examples/` has two working programs and `Developer/ReadMe` has the rest, including the warning that this NDK's `struct sockaddr_in6` keeps its family byte at a different offset from `struct sockaddr_in`, so the two cannot be cast through `struct sockaddr *`
- Two programs adding an interface at the same moment can no longer be given the same one: the slot was picked and then the device opened, which takes long enough for the second to pick it again
- `STATE=down` in `DEVS:NetInterfaces` is honoured. It was read from the file and then ignored, so an interface configured down came up anyway; `Online` brings it up as usual
- `GetRouteInfo()` reports the interface each route belongs to. Static routes and the default gateway reported none at all, and the rest counted from 0 where the convention is to count from 1, so a program matching a route to an interface was off by one
- `ShowNetServices` no longer says the list is what answered just now. It is what this machine has heard recently, and something listed may since have gone

## 0.15.0

- New command `ShowNetServices`: what else on the local network is offering something. With nothing after it, the kinds of service answering; naming one, `ShowNetServices _http._tcp`, lists the machines behind it with their addresses, ports and, with `TXT`, their advertised settings. Printers, NAS boxes and media players turn up without being configured anywhere. The list is what answered in a few seconds and says so, since nothing on a `.local` network can say when the answers have stopped
- The AMITCP ARexx host answers `QUERY SERVICES <type|ALL> [<seconds>]` with the same list, one service per line, so a script can loop over what is on the network
- A UDP datagram too large for the interface it would leave by is now refused with `EMSGSIZE` and not sent, as documented. Such a datagram used to be assembled and then discarded inside the stack with the send already reported as successful, or to exhaust the packet buffers first and come back as `ENOBUFS`. The limit is the interface's own: 1472 bytes over a 1500-byte Ethernet, 65507 over loopback
- `accept()` reports `EFAULT` when given an address to fill in without the length that says how much room it has, instead of quietly not filling it in
- `accept()` on a datagram socket reports `EOPNOTSUPP` rather than `EINVAL`, which now means only what it should: a stream socket that never called `listen()`
- `WaitSelect()` accepts an `nfds` larger than the descriptor table and truncates it, as documented. A program that lowered `SBTC_DTABLESIZE` and kept passing `FD_SETSIZE` used to get `EINVAL` every time
- `GetSocketEvents()` sets `errno` when it reports `FD_ERROR`, as documented, and leaves the socket's error code in place for `getsockopt(SO_ERROR)` to read and clear
- `socket()` reports `EPROTONOSUPPORT` for a socket type it does not implement, which is the code its documentation lists
- `AddInterfaceTagList()` leaves an interface bare again, as its documentation says: addressing it is `ConfigureInterfaceTagList()`'s job. This reverses part of 0.14.1, which had made a re-added interface keep its old address and so stopped `BeginInterfaceConfig()` ever running DHCP
- `AddDomainNameServer()` now nests, as its documentation says: two programs can share a name server and the first one to exit no longer stops the other one resolving. `ObtainDomainNameServerList()` reports the real count, and still marks entries that came from `DEVS:Internet/name_resolution` as statically configured
- The default domain is now used: a host name with no domain in it that fails to resolve is tried again with the default domain appended, so `ping fileserver` reaches `fileserver.lan`. It can be up to 255 characters, as documented
- `inet_pton()` accepts only dotted decimal, as documented. It used to share `inet_addr()`'s parser and read `0177.0.0.1` as 127.0.0.1, which is a trap for a program that uses it to tell an address from a name. `inet_addr()` still takes the octal, hex and short forms it always has
- Fixed a read from address zero when an interface was queried while being removed, which produced a garbage interface name on a plain 68000 and an Enforcer hit on a machine with an MMU
- Fixed a query reading an interface's device after it had been freed, in the same window
- Setting an interface address without also setting its netmask no longer reverts a DHCP lease that arrived while the call was running
- `IFQ_State` reports whether the stack will transmit, not whether the cable is in, so an interface configured up with the cable out reads `SM_Up` as its documentation defines it. `IFF_UP` follows the same state and the two no longer disagree
- `ObtainInterfaceList()` returns an empty list when the network is not running, instead of `NULL`, which its documentation reserves for being out of memory
- `AddInterfaceTagList()` and `ConfigureInterfaceTagList()` accept tags they do not act on rather than refusing the whole call, so a caller passing the Roadshow tags now gets its interface
- `SM_Down` now stops the interface transmitting without closing the device, which is what its documentation describes; taking the device offline is `SM_Offline`
- `route delete default` reports `ESRCH` unless the address given is the gateway actually installed, instead of removing whatever gateway was there
- `IFC_Metric` accepts a metric of 0, the value it reads back
- `shutdown()` on a socket that was never connected reports `ENOTCONN`
- `gethostname()` truncates into a short buffer and succeeds, as documented, rather than failing with the buffer untouched. With no name configured it answers `localhost`, from the autodoc, instead of an invented `amiga`
- A BPF channel now belongs to the library base that opened it: it is closed when that base closes, so a program that exits without closing one no longer strands it for the life of the stack, and one program can no longer read, reconfigure or close another's channel
- `SBTC_HAVE_LOCAL_DATABASE_API` answers `TRUE`, which it always should have, all nine of the network, protocol and service database calls are implemented
- Added a `Libs/68000-minimal` drawer: the same library with every optional feature compiled out, for the smallest machines
- Upgrading the commands without the library, or without rebooting so the new library is the one in memory, now says so. The reporting commands used to describe that half-installed pair as something else, the stack refusing to report on itself, or a library built without service discovery

## 0.14.3

- Fixed closing the last `bsdsocket.library` handle never returning, so a program that opens the library, uses it and exits no longer hangs
- `AddNetInterface` now says when the network could not start for want of memory, instead of sending you to check the cable

## 0.14.2

- `netstat -h` now reports what the network owns, allocations, sockets and packet buffers, each with a high-water mark, so a suspected leak can be confirmed or refuted without a debugger
- It still answers on a machine that has stopped responding, so the numbers can be read from one that is stuck
- `ShowNetStatus MEMORY` reports the fewest packet buffers ever free

## 0.14.1

- Fixed a scheduler-state window that corrupted ThreadX suspension lists and produced Enforcer hits under load
- Fixed `ping` failing with error 9 in non-Release builds, which also affected `bind` and `connect`
- Re-adding an interface now keeps its netmask and restores the default route
- An interface whose device does not open no longer leaves another interface using its address

## 0.14.0

- System clock now derives from the E-Clock, so time stays true when ticks are not delivered
- Timer catch-up defers ticks instead of discarding them, so timers run late rather than never
- Fixed a spurious 100-minute stall report roughly every 280 seconds
- Fixed uptime and tick rate reporting wrong values after 100 minutes
- Added `netstat -h`, reporting scheduler and baton counters without taking the baton
- Added ARexx commands for interface control and status
- Bounded the timer task to 16 ms of each 20 ms period
- `bsd_WaitSelect` stack use cut from 864 to 116 bytes
