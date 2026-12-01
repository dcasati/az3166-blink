# Experimental NuttX on AZ3166

This opt-in userland experiment lives on `experiment/nuttx-az3166-userland`.
The earlier scanning-only profile was developed on
`experiment/nuttx-az3166-wifi`. Neither profile changes the normal PlatformIO
firmware or constitutes a new stable release.

## Installed: SSH public-key login, transmit-credit wedge reset

ST-Link suffix `163219` now runs the **735316-byte image**, SHA-256
`69f6a47f9911f98d68465814f3031ad8cbd9e08281b843f9b233ccd74cf6b63b`
(fixture `files/nuttx-ssh5-device-163219`; sectors 3-9 only, full
internal/external readback verified every user file and protected region
unchanged). About 1.9 KiB of the application slot remains. Changes since
the image below:

- Dropbear accepts **ECDSA (nistp256) public keys** from
  `/home/.ssh/authorized_keys` as well as passwords. Ed25519 is not built
  (it cost about 7.5 KB of flash, which the slot does not have). See *SSH*.
  Boot tightens `/home` to 0755 and `/home/.ssh` to 0700 when group/other
  write is set, because Dropbear refuses keys in a writable directory.
- New credit-stall detector. Observed live: the radio stopped returning
  transmit credit, four frames sat queued and every send ended in
  `No credit to send frame` without reaching SDIO, while occasional
  function 1 register reads still succeeded. The per-function trackers
  therefore never saw 16 consecutive failures and the board stayed offline.
  Now each credit-starved send attempt with queued frames counts as a
  failure and each successful send clears it; 16 attempts spanning 30 s
  (`CONFIG_IEEE80211_BROADCOM_SDIO_WEDGE_RESET`) log `bcmf: no transmit
  credit from radio` and reset the board. Host-tested; it has not yet fired
  on hardware.

Revert: program `e1176d78…` (`files/nuttx-ssh4-device-163219/firmware.bin`,
same features without the credit detector) or `7fc94d9e…`
(`files/nuttx-ssh3-device-163219/firmware.bin`, no public keys) through a
fixture, and `rm /home/.ssh/authorized_keys`.

## Previous installation: SSH from afterboot, per-function wedge reset

ST-Link suffix `163219` ran the **731764-byte image**, SHA-256
`7fc94d9e8a985875d633d395945b264e76cbbc465e896727eed87fd093797b59`
(sectors 3-9 only; full internal/external readback verified every user
file and protected region unchanged). Changes since the image below:

- Dropbear host key and accounts moved to persistent `/home/.ssh`; the
  server stack went from 64 KiB to 16 KiB and its buffers shrank (see *SSH*
  below). `/home/operator/.afterboot` ends with `dropbear &`; the previous
  file is kept as `.afterboot.pre-ssh`.
- `sshpasswd` reports a password mismatch and the library's complexity
  policy explicitly, instead of a bare "Invalid argument".
- The SDIO wedge reset tracks each SDIO function separately, so a radio
  whose data function is dead while register access still works now
  triggers the reset (see *SDIO radio-wedge reset* below).
- `CONFIG_STACK_COLORATION=y`, so `ps` shows real per-task stack use.

To revert, program the previous image `a5cef4da…`
(`files/nuttx-pm-device-163219/firmware.bin`) through a fixture, then
`mv /home/operator/.afterboot.pre-ssh /home/operator/.afterboot` and, if
wanted, `rm -r /home/.ssh`.

## Previous installation: sensor readings in WebPanel, MQTT telemetry client

ST-Link suffix `163219` ran the **730844-byte image**, SHA-256
`a5cef4da1d7971360126b7f30820240af01c8e14c5e22832cdef28b1e70795b2`
(previous image plus these changes; sectors 3-9 only; full
internal/external readback verified every user file and protected region
unchanged). 6436 bytes of application slot remain.

Radio power saving is off. The driver already set 802.11 `PM_OFF` and
host bus sleep (`CONFIG_IEEE80211_BROADCOM_LOWPOWER`) is disabled; patch
`0008` additionally disables the firmware's MPC (minimum power
consumption) mode and reads both back at Wi-Fi bring-up, logging
`bcmf: power save off (pm=0 mpc=0)` (or a `NOT off` warning; Wi-Fi still
starts). This removes a suspected wedge trigger; it does not prove the
SDIO radio wedge is fixed. The 30 s wedge reset remains the backstop. It adds a 7x13
*medium* OLED font (4 rows x 18 characters) and `envdisplay`, see
the OLED layout below. It also includes the
flat `mqttsensors -f flat` format, `CONFIG_NSH_MAXARGUMENTS` raised
from the default 7 to 24 (see below), and faster `wledbtn` responses:
WLED changes are sent with `"tt":0` (no fade), button B needs one request
when the state is under 10 s old, buttons are polled every 10 ms, a failed
first connect is retried after 100 ms, and `CONFIG_ARP_SEND_MAXTRIES=15`
waits up to 300 ms for ARP (was 100 ms).

- **WebPanel:** the Home page has a *Sensors* card showing the last reading
  of HTS221 (temperature/humidity), LPS22HB (pressure/temperature), LSM6DSL
  (acceleration/rotation) and LIS2MDL (magnetic field). It is served by the
  read-only `GET /cgi-bin/sensors` (JSON). The Network tab, Quick Actions
  and the DHCP-renew CGI were removed; unknown CGIs are refused.
  The read-only network info card remains on Home.
- **`mqttsensors`** publishes the same JSON as QoS 0 MQTT 3.1.1 messages
  (pinned MQTT-C with a bounded-send/monotonic-time patch):

  ```
  mqttsensors -h <broker-ipv4> [-p 1883] [-t az3166/telemetry] [-i 30]
              [-n count] [-c client-id] [-u user [-P pass]]
              [-f nested|flat] [-d device] [-l location]
  ```

  The default client ID is `az3166-<MCU uid>`, and the default `-n` is 0
  (run forever). On connect or CONNACK failures it retries with backoff
  (5 s doubling to 60 s). For telemetry at boot, add a line such as
  `mqttsensors -h 192.0.2.10 -i 30 &` to `~/.afterboot`.
- **Flat format (`-f flat`)** emits one object per message:

  ```
  {"device":"MasterSuite","model":"az3166","location":"MasterSuite",
   "temperature":22.92,"humidity":37.28,"pressure":874.98,
   "accel":{"x":0.001,"y":-0.018,"z":0.972},
   "gyro":{"x":2.86,"y":-5.10,"z":-0.84},
   "mag":{"x":-0.048,"y":-0.086,"z":-0.827}}
  ```

  Units: temperature °C (HTS221), humidity %RH, pressure hPa (LPS22HB),
  accel g, gyro dps, mag gauss. Rounding is half away from zero to 2
  decimals (3 for accel and mag). A field whose sensor read fails is `null`.
  `-d` and `-l` are only accepted with `-f flat`. They must be 1-32
  characters of `A-Z a-z 0-9 space _ . -`, so no JSON escaping is needed.
  The device defaults to the client ID, and the location defaults to the
  device. Boot example for `~/.afterboot`:
  `mqttsensors -h 192.0.2.10 -t sensors -f flat -d MasterSuite -l MasterSuite -i 30 &`
- **NSH argument limit:** with the Kconfig default `CONFIG_NSH_MAXARGUMENTS=7`,
  NSH printed `too many arguments` for longer command lines but still ran the
  command with its argument list cut short. The limit is now 24. NSH keeps
  its argv array on the stack, so this costs about 70 bytes of stack per
  parsed command.
- Fixed a TCP connect class bug in `mqttsensors` and `telnet`. In this
  NuttX configuration (no TCP write buffers), `poll()` reports POLLOUT while
  a nonblocking connect is still in SYN_SENT. Both clients now also require
  `getpeername()` to succeed before treating the socket as connected.

Limits: MQTT is plaintext without TLS, and `-P` given in `.afterboot` is
stored in plaintext on the board. Use it only on a trusted LAN. The first
LPS22HB reading after boot can be low (about 760 hPa) while the sensor
warms up; later readings match `board sensors`.

Verified on hardware: the board published three messages, received by a
mosquitto subscriber, with `-n 3` exiting cleanly. With this image, the full
17-word flat command (`-f flat -d -l -i 5 -n 2`), run from the WebPanel
terminal, delivered exactly two flat messages and exited with status 0,
without the argument-limit error. The browser check showed
the Sensors card with live values and no Network tab or Quick Actions.
WebPanel and `wledbtn` autostarted from `.afterboot` after reset.
**macOS broker note:** with the application firewall in stealth mode, the
LAN connection to a Homebrew `mosquitto` was silently dropped, even though
`socketfilterfw --getappblocked` reported it as permitted; a Python listener
on the same port worked. Add the broker explicitly
(`sudo /usr/libexec/ApplicationFirewall/socketfilterfw --add $(readlink -f $(which mosquitto))`
then `--unblockapp` with the same path), or run the broker on another host.

## Previous installation: large OLED font, buttons A/B, WLED control, 43362 SR-probe fix

ST-Link suffix `163219` ran the **719292-byte image**, SHA-256
`ec01061a01c7ca11491ccda9c7c685252fa12e6c83fa3a1e274908a17aa25d67`
(wedge-reset image below plus these changes; sectors 3-9 only, full
internal/external readback and every user file verified preserved).

- `board screen big <0..3> "<text>"`: 2x-scaled font, 4 rows of up to 10
  printable characters. Large row 0 overlaps the IP line.
- `board screen medium <0..3> "<text>"`: upstream X11 misc-fixed 7x13
  font, 4 rows of up to 18 printable characters. Medium and large rows
  use the same 16-pixel bands (row N = OLED pages 2N, 2N+1), so they
  replace each other; small row N is page N.
- OLED layout: medium row 0 `IP 172.16.5.131` (kernel IP worker), medium
  row 1 temperature/humidity (`envdisplay`), row 2 free (or humidity with
  `envdisplay -l`), large row 3 `wledbtn` status.
- `envdisplay [-l] [seconds]` (2..3600, default 30): reads the HTS221 and
  shows e.g. `22.6C 37.0%RH` on medium row 1. With `-l` it uses the large
  font instead: `22.6C` on row 1 and `37.0%RH` on row 2 (`sensor`/`error`
  on failure). Run only one instance; two would overwrite each other. Busy peripheral lock (shared with
  `mqttsensors`/WebPanel) is retried for up to 1 s; a failed read shows
  `sensor error`; status changes are logged once, not every interval.
  Start it from `.afterboot` with `envdisplay &`.
- `board buttons`: prints `A=pressed|released B=...` (PA4/PA10, active low,
  read without waiting for the peripheral lock).
- `wledbtn [ipv4[:port]]` (default `172.16.5.173`): polls the buttons every
  10 ms with 2-sample debounce. A posts `{"on":"t","tt":0}` to WLED
  `/json/state`; B steps brightness 32/64/128/192/255 (wrapping) with
  `"tt":0`, turning the strip on. B reuses the state from the previous
  response if it is under 10 s old, otherwise it reads the state first.
  `"tt":0` overrides WLED's configured transition for these changes only.
  Each action logs its HTTP time, e.g. `wledbtn: toggle -> on=1 bri=128
  (45 ms)`. With sampled CPU load, `ps` attributes about 30% to `wledbtn`
  because it wakes on timer ticks; each wake is two GPIO reads.
  Status shows on large OLED row 3. Plain HTTP, no
  authentication: trusted LAN only. Start it from `.afterboot` with
  `wledbtn &`.
- Patch 0007 skips the BCM43362 save/restore capability read
  (`CHIPCOMMON_SR_CONTROL1`), as Linux brcmfmac does; that CMD53 read caused
  the boot-time `sdio_io_rw_extended: error 1`. Three boots after
  installation showed no boot-time error. One isolated runtime `error 1` was
  later seen; it is not claimed fixed, and the wedge reset below still
  applies.

Physical presses on the board produced the expected toggle/brightness
actions against WLED 16.0.1. The pull-down simulation through the debugger
could not override the board's external pull-ups.

## Previous installation: SDIO radio-wedge reset

ST-Link suffix `163219` ran the **716556-byte wedge-reset image**,
SHA-256 `0e6873b4df392172f7768baf42951714395f6894f2fe4487826ae933d680a68c`.
It is the afterboot/WebPanel image below plus patch
`0006-bcmf-sdio-wedge-reset.patch`.

The recurring `sdio_io_rw_extended: timeout` storm is a radio-side wedge.
Register captures show hardware data timeouts with no data received on
both F2 frame reads and F1 backplane reads. The radio stops answering, and
the driver had no way to recover in place. The trigger inside the radio is
still unknown. An earlier one-off CRC error recovered on its own and is a
separate problem.

`CONFIG_IEEE80211_BROADCOM_SDIO_WEDGE_RESET=30` arms a detector in the
common SDIO transfer path once the radio thread is running. After at least
16 consecutive failed transfers, with no success for 30 seconds, it does
two things:

- Logs `bcmf: radio stopped answering SDIO (...); resetting board`.
- Calls `board_reset(0)`. Boot then power-cycles the radio through its
  reset pin.

A successful transfer clears the count for **its own SDIO function only**.
Function 1 (register) and function 2 (data) are tracked separately. A
live-memory capture showed the radio in a partial wedge: F2 data transfers
timed out with "No credit to send frame" while F1 register accesses still
succeeded. With the original single shared counter, each F1 success reset
it, so the reset never fired and the board stayed off the network until a
manual reset. The per-function fix is covered by a host test (F1 keeps
succeeding, F2 fails, reset fires). A natural partial wedge on hardware has
not recurred since. Setting the option to 0 disables the detector.

Hardware qualification:

- Fresh full backups were taken, then only sectors 3-9 were programmed.
- A full readback confirmed the boot sectors, Wi-Fi settings and options
  are unchanged.
- External flash is byte-identical, and all 9 LittleFS entries are
  unchanged.
- A flood of 3922 pings at 1200 bytes produced no SDIO errors, so the
  natural wedge did not recur during the test.
- The reset path was then tested by holding the radio reset pin (PA9) low
  with a debugger register write. The detector fired about 35 seconds
  later, after 119 failures. The board rebooted, and saved Wi-Fi and DHCP
  reconnected automatically with pings succeeding.

Limits:

- A wedge is detected only when transfers are attempted.
- A permanently failed radio causes a reboot about every 30 seconds after
  Wi-Fi starts.
- One boot reported `wifi_boot` error 113 (association). `wifi_boot start`
  connected; the cause was not investigated.

Evidence is in private fixture `files/nuttx-sdio-wedge-device-163219`.

## Previous installation: .afterboot, WebPanel, acquired IP on OLED and persistent home

ST-Link suffix `163219` previously ran the **716388-byte afterboot/WebPanel image**,
SHA-256 `23a5bd208a6d54eb2c71f96b2eac3e9161da4a2270de21abf75412c0898ab917`.
The final browser page and actual NSH command passed at
`http://172.16.5.131/`. HTTP and WebSocket services are left running, the
browser terminal child exited, and the retained serial session remains open
with logging off. This is an experimental, unauthenticated trusted-LAN system,
not a stable release or a claim of radio reliability.

### Persistent user startup script

`/home/operator/.afterboot` is installed as an **empty persistent file**.
Edit it with `vi /home/operator/.afterboot`; its contents run as native NSH
commands once per boot, in a separate background task with
`/home/operator` as the working directory. This is NSH syntax, not Bash.
Foreground commands execute sequentially; append `&` to long-running services:

```text
webpanel --trusted-lan &
crontab /home/operator/jobs.cron
cron start
```

The cron source file must also exist in persistent home. Installed cron tables
are RAM-only, so the hook reinstalls them after each reset. Cron waits for a
valid UTC clock; arrange time synchronization or set the clock with `date`
before expecting jobs to execute.

A nonempty hook waits for the first Wi-Fi attempt, with at most 60 one-second
polls, then executes even if networking failed. Radio setup failure does not
disable local startup when persistent home mounted successfully. Opening a
new terminal or manually restarting Wi-Fi does not rerun it. Empty files do
nothing; deleting the file disables startup and logs a skip. Boot never
creates, truncates or rewrites the file. Nonregular files, inspection errors,
launch/wait failures and unsuccessful NSH exits are reported explicitly.
Editing this file authorizes commands at the existing flat-build NSH authority;
it is not a privilege-separation boundary.

Qualification exposed an upstream NSH EOF bug: successful scripts returned
failure at normal EOF. The narrow apps patch distinguishes EOF from fatal
read errors, including partial-line errors, without hiding command failures.
Actual-source sanitized regressions fail on the old source and pass with the
fix. **53 host tests pass; 18 historical simulator cases are skipped.**
On this board, a temporary owned hook ran once, started WebPanel, installed a
home-relative cron file and executed an actual job after UTC was set. A real
browser NSH session did not change the four-byte boot execution counter.
Full reset/readbacks verify exact script/cron retention and preserve every
original file, radio/frontend asset, protected internal/external byte and option.
Only the recorded test cron was removed; the hook was restored empty.
Final empty-hook boot, stopped cron and manually started WebPanel HTTP 200 pass.
Installed build and private qualification evidence:
`files/nuttx-afterboot-verified-workspace/` and
`files/nuttx-afterboot-verified-device-163219/`.

The image retains the earlier embedded-radio DMA repair's driver changes.
Actual asset provisioning exposed a transmit DMA assertion: ARP/IP replies
reuse RX buffers and bypass the earlier TX-allocation alignment fix.
Patch `0004` realigns the complete reply before queueing, checks rounded DMA
capacity, and retains the controller's preflight assertion. The native sanitized
regression fails against the installed old driver and passes for both bus builds
with the fix. Patch `0005` releases rejected transmit frames rather than leaking
the shared RX/TX pool; its production-caller regression also fails without it.
Fresh application-only programming and full final readbacks
preserve boot, legacy settings, current Wi-Fi, options and every original user
file. Router pings and repeated host-to-board ICMP replies pass without panic.
Earlier WebPanel installed-image and final full-preservation evidence:
`files/nuttx-webpanel-index-device-163219/`.
The recoverable embedded-radio fallback remains in
`files/nuttx-dma-final-device-163219/`.
Earlier repair and staging evidence: `files/nuttx-dma-repair-device-163219/` and
`files/nuttx-webpanel-dma-device-163219/`.

The earlier **713496-byte storage/IP image** established the foundation below.
Fresh private full backups preserved the current populated Wi-Fi journal.
Application-only programming and full post-boot internal/external readbacks
verify unchanged bootloader, legacy settings, Wi-Fi journal, protection options
and every external byte outside `0x168000..0x1FFFFF`. The entire storage
reservation was verified blank before the first ownership claim/format.

The native persistent mount and user-file write/close/read passed; the same
file survived a hardware reset. An OLED row-1 command also succeeded. Live
RAM inspection verified the actual production IP worker committed an OLED
write for `172.16.5.131`; physical screen appearance was not independently
observed. Existing attached `screen` remains open with forward logging off.
Private evidence is in `files/nuttx-storage-ip-device-163219/`.

### Installed WebPanel: private ROMFS/BINFS mounts, filesystem radio

The user approved moving the unchanged radio firmware into persistent storage.
The opt-in `--webpanel` profile passes ARM configuration/source/ELF/image gates.
The current installed image leaves **20892 application bytes**, uses **59464 static
SRAM bytes**, and leaves **201144 heap bytes before runtime allocations**.
The radio firmware array is absent; module-specific embedded NVRAM remains.
No boot/settings partition expansion or command removal was needed.

The compressed frontend occupies a **96256-byte read-only ROMFS** in application
flash. Private top-level ROMFS and BINFS mounts are combined at
`/webpanel-root`; `/home` remains independently mounted. NuttX cannot nest these
mounts under `/data`, and UnionFS cannot safely treat `/home/.webpanel-www` as
a subdirectory mount. The corrected layout avoids consuming the persistent
home mount. The root-index configuration now names the single file
`index.html`, fixing the initial root HTTP 403.

Radio and all three external frontend copies were provisioned and verified.
The external frontend copies remain intact but are not used for serving;
the embedded ROMFS contains the same verified frontend bytes.
Initial streaming HTTP transfers failed with `-101`/`-110`. The exact TCP
source converts failed ARP resolution to `-101`; the installed ARP retry
settings use five 20-ms waits. A later hardware watchpoint captured the NOR
readiness timeout that latched storage unhealthy. Native curl propagates
response-body file-write errors as generic request failures, so that captured
`-110` was not a TCP-connect timeout. No firewall/security setting was changed.
The NOR timeout's underlying scheduling/physical cause remains unestablished.

The successful workaround downloads **8-KiB chunks into RAM**, waits for each
HTTP request to finish, then appends that chunk to the owned persistent target.
All 210412 radio bytes were copied this way without changing the application.
An actual reset and read-only LittleFS inspection verify the exact file length
and SHA-256 below. Full before/after readbacks preserve all internal flash,
external ownership/outside-partition bytes and every other current user entry.
Saved Wi-Fi/DHCP and two router pings pass after reset. The RAM staging file
and temporary slice server were removed; serial logging is off.
No filesystem was reformatted. This qualifies the buffered copy, not a repair
of streaming NOR writes.

The profile uses `/home/.radio/bcm43362.bin` (210412 bytes, SHA-256
`4db59f8f3a9cf56449a8498b4a3cb0bc4d4efdb122a093ee92a18af11c3f3659`).
Boot checks its exact length and SHA-256 before registration; the native loader
also verifies the bytes streamed before releasing the radio core. Short reads
are coalesced into DMA-safe, 16-byte-aligned buffers. Missing/corrupt firmware
fails explicitly. **Wi-Fi in this profile depends on this file and LittleFS.**
The recoverable default repair embeds the firmware and has no such dependency.

Verified external assets total **305849 bytes**. The unchanged xterm JavaScript
is gzip-compressed to 67421 bytes, using native thttpd filename-based encoding;
host decompression reproduces the upstream bytes exactly. This leaves
**312647 raw filesystem bytes before metadata and existing user files**.
The final read-only filesystem inspection reports 85 allocated blocks out of
151, leaving **270336 unallocated raw block bytes**, not guaranteed usable
upload capacity. Retained frontend copies belong under `/home/.webpanel-www`,
never in a freshly reformatted filesystem.

Manual startup after a reset is
`webpanel --trusted-lan &`: HTTP port 80 and WebSocket port 8080. It exposes an
**unauthenticated NSH shell**, without TLS; do not expose it to the Internet.
Literal-IP page-origin checks are browser request protections, not authentication.
The exact CGI whitelist excludes arbitrary BINFS command execution.
File/DHCP handlers cap themselves at two active calls; uploads accept a
32-KiB multipart request (browser file limit 30 KiB), validate bounded filenames,
stage/sync/close before publishing and refuse to overwrite existing files.
The file manager operates under `/home/operator` and safely renders filenames.
Run supports simple `.nsh` filenames, not Python.

One terminal session is permitted. Partial writes/EAGAIN retain pending input;
overflow or failed output disconnects explicitly. Closing its PTY lets the owned
NSH child exit cooperatively; a long-running command holds the slot until exit.
Hung/forcibly terminated tasks or a server exit can require reset before reuse.
The broken upstream CGI timer-kill branch remains disabled; upload reads have
a cooperative deadline, but no system-wide CGI deadline is claimed.

Earlier WebPanel qualification passed **50 host tests; 18 earlier simulator
cases were skipped.** Actual native
SHA/file-loader faults, malformed/binary multipart data, interrupted/partial
writes, ENOSPC cleanup, conflicts, origins, JSON escaping, PTY buffering/owned
close, private mount ownership/cleanup and frontend syntax are covered.
Actual browser checks pass root/CSS/gzip loading, JSON CGI, the executable
whitelist, small upload, conflict refusal, 30720-byte binary upload, browser
oversize refusal, uploaded NSH execution, second-session refusal and reconnect.
Real reset/offline SHA checks retain both scripts and every byte of the binary
upload; only those three recorded test-owned files were then removed. Complete
final readbacks verify the application, boot/legacy/current Wi-Fi/options,
external protected bytes, every original file and all assets, with an exact
namespace check and no leftover test files.

An invalid 32769-byte raw upload was rejected with a native 413 log; the client
saw a TCP reset rather than an HTTP response. No global CGI deadline is claimed.
Intermittent post-reset `sdio_io_rw_extended: timeout` and exhausted transmit
credits also interrupted HTTP during final checks. Router pings and the final
real browser/NSH session subsequently passed, but **these radio timeouts are
not fixed and their cause remains unestablished**. A saved-profile
`wifi_boot: connected` status alone does not establish current packet delivery.

Earlier WebPanel installed build: `files/nuttx-webpanel-index-workspace/`.
Its runtime, reset-retention, cleanup and full-preservation evidence:
`files/nuttx-webpanel-index-device-163219/`.
Earlier installed-image workspaces and private recoverable backups remain
unchanged. No publication or OLED font scaling was performed.

The current image displays `IP <wlan0 IPv4 address>` on medium OLED row 0
within approximately two seconds of address assignment, whether from boot
DHCP, manual DHCP or a static address. Address changes update that row;
address removal displays `IP disconnected`. It does not clear other rows or
continually overwrite manual screen text when the address stays unchanged.
The existing low-priority work queue does the update, using a nonblocking
network lock and releasing it before OLED I/O. Display failures are reported
and retried without failing Wi-Fi startup.

This candidate also replaces the RAM `/home` with LittleFS on a bounded
external-NOR reservation, `0x168000..0x1FFFFF`. Its first 4 KiB hold a fixed
ownership header, leaving 604 KiB raw filesystem space before metadata.
`/home/operator` is the writable user directory; `/data` and `/tmp` remain
RAM-only. First initialization requires the entire reservation to be blank.
Foreign/torn ownership and a damaged nonblank filesystem fail explicitly,
without automatic erasure or a misleading RAM fallback. Closed/synced files
survive reboot in the closed-file hardware-reset test described above.
This reservation is incompatible with the historical Arduino recovery
fallback allocation; do not assume both firmware profiles can own it.

The ARM image builds and passes the existing strict ELF/application-boundary
checks: **713496 bytes**, SHA-256
`fbe6551b368ff5e2f144a8218e9d759f1985e3845e625238d0d58887b8fcf51b`.
It leaves 23784 application bytes, uses 53888 static SRAM bytes, and leaves
206720 heap bytes before runtime allocations. Full LTO retains the requested
features; the flash constructor table is explicitly read-only rather than
weakening section validation. Installed ELF/BIN and archived input identities
remain in the session's immutable `files/nuttx-storage-workspace/`; current
sources now also include the separately built WebPanel profile.

Thirty-seven host tests pass. New sanitizer tests exercise the actual OLED
worker's acquisition/change/disconnect behavior, nonblocking lock and display
failures, native QSPI command/address/page restrictions and timeouts, NOR
ownership/faults/interrupted claims, and actual LittleFS write/remount/read.
The 18 simulator tests require their separate earlier fixtures and were
skipped in this run. The subsequent physical installation/retention checks
are described above; arbitrary brownout integrity is not qualified.

## Previous installation: Telnet and saved Wi-Fi boot connection

The new networking image adds a hostname-capable IPv4 Telnet client and starts
a background Wi-Fi worker after successful radio-driver registration:
load the saved profile, bring `wlan0` up, associate, wait for a valid BSSID,
then request DHCP. NSH does not wait for this worker. Credentials are wiped
from its profile buffer after association and on every failure; no SSID or
passphrase is logged.

```text
wifi_save "YOUR_SSID"
wifi_boot start
wifi_boot status
ifconfig
telnet bbs.retrocampus.com 23
```

These commands/boot behavior are installed on ST-Link suffix `163219`. Enter the Wi-Fi
passphrase locally at the hidden save prompt. Saving does not change the
connection; the worker runs once at boot or on `wifi_boot start`. Wait for
completion before issuing manual radio/association/DHCP commands. A failed
worker reports its stage/error without erasing storage or retrying indefinitely.
There are 20 association polls with one-second sleeps, plus underlying ioctl
durations. DHCP uses three receive retries with 3000-ms timeouts; there is
**no ongoing DHCP lease-renewal daemon**. No SSH server starts automatically.

For RetroCampus, choose menu option **4**, plain ASCII with echo at 80x24,
rather than the PETSCII port 6510. Its HTTPS page requires JavaScript,
WebSockets and C64 rendering; a conventional text HTML browser is not an
equivalent client. Telnet is **plaintext**, including anything typed remotely.
Ctrl+] or Ctrl+C disconnects and restores the local terminal. Normal cleanup
closes the socket and releases the invocation guard; forced SIGKILL can leave
resources/terminal settings unrestored and requires reset before reuse.
Only one client invocation and one Wi-Fi worker run at a time. Telnet connection
attempts/sends have ten-second deadlines; DNS/driver operations have their own
limits. Untrusted Telnet subnegotiation is capped at 512 bytes and its option
queue at 64 entries; protocol errors close the session.

**Wi-Fi storage is initialized and ready for a local save.** Previously,
sector 11 contained unrecognized old data; `wifi_save` error 74 was `EBADMSG`,
an ownership refusal before any write, not a wrong passphrase. After explicit
approval and fresh private full backups, **only**
`0x080E0000..0x080FFFFF` (128 KiB) was erased and verified entirely blank.
No credentials have been entered by the assistant. Until a profile is saved
locally, automatic boot connection reports "no saved Wi-Fi profile" rather
than inventing one. Save once, then subsequent boots load/associate/request DHCP.

All **33 host tests pass**, including the real frontend/library with ASan/UBSan
and loopback TCP/PTY tests for hostname resolution, terminal negotiation,
CRLF/IAC handling, disconnect/cancellation and oversized protocol refusal.
Production Wi-Fi workflow/adapter tests cover stage ordering, credential wiping,
foreign/empty storage, task-start failure, duplicate starts, association timeout,
DHCP/missing-address failures and restart after normal completion.
The 18 existing NuttX simulator tests are separate earlier qualification;
the new frontend has not been simulator-qualified. Physical checks verify its
installed help and the automatic worker's explicit empty-profile failure,
not actual saved-profile association/DHCP or board-to-BBS traffic.

The ARM image is **718808 bytes** at `0x0800C000`, SHA-256
`04ebd4ea8f2c56b066550ee6c291a38f60944cb93884a99177210c429a6435e1`.
It leaves 18472 application bytes; static SRAM is 54152 bytes, initial stack
1024 bytes and pre-runtime heap 206456 bytes. Manifest/build evidence lives in
the session's `files/nuttx-network-workspace/`, separate from installed-image
backups. **This image is installed and preservation-verified.** Fresh full
backups matched the prior installed diagnostic image. Application sectors 3-9
and the separately approved sector 11 are the only changed regions. Full
post-boot internal/external readbacks verify the image, erased application tail,
blank sector 11, unchanged boot/sector 10/all other internal bytes, unchanged
external flash and options `0x0FFFAAED`. Final internal SHA-256:
`20d456e7d4202c9f3a177d0e39d3c400837016592eca21136680dd18f8796144`.
Private installation evidence is in `files/nuttx-network-device-163219/`.

Paced serial checks passed for shell echo, `wifi_boot status` and `telnet -h`.
Earlier burst checks timed out after a dropped character in the echo marker,
although the status command itself ran. This is not a claimed serial RX repair.
The existing attached screen remains open and forward logging is off before
user-local provisioning. Actual saved-profile cold boot, DHCP and board-to-BBS
operation remain unqualified.

## Previous installation: diagnostic commands, HTTP client and peripherals

The prior combined image was installed on ST-Link suffix `163219`. It includes
`dmesg`, `reboot`, `top`, the native NuttX `curl` application and the LED/OLED/
sensor commands below, alongside the existing Toybox and userland features.

```text
dmesg
top
reboot
curl -h
curl -o /home/operator/page.html http://<host>/
```

`dmesg` reads a nonblocking 4096-byte RAM log at `/dev/kmsg`; ordinary serial
logging is retained as a second channel. Logs are bounded and reset with the
board. `dmesg -c` reads and clears the log. `reboot` uses the upstream STM32
board reset implementation; it clears RAM files and runtime Wi-Fi state,
not the saved Wi-Fi journal. `top` displays task/CPU/memory statistics;
press `q` to return to NSH. Its `-n` option limits displayed tasks, not update
iterations. CPU load uses coarse system-clock sampling, which can misattribute
timer-synchronized work.

This `curl` is the small NuttX HTTP client, **not full upstream curl**. It
supports HTTP requests, headers, bodies, multipart uploads and output files,
but **not HTTPS**, HTML rendering or interactive browsing. Enabling its
webclient backend also makes NSH `wget` available. No bundled Lynx/Links/w3m
or other TUI web browser was found in the pinned apps; none is installed.
HTTP transfers require separately configured working networking and are not
qualified by a successful help command.

Twenty-seven host tests and eighteen actual pinned NuttX simulator tests pass.
The new simulator cases check retained/nonblocking `dmesg`, the real `top`
task table and `q` exit, and `curl` help/explicit HTTPS rejection. The linked
ARM image contains the actual diagnostic, reset, RAM-log and client functions.

The prior image was **711420 bytes** at `0x0800C000`, SHA-256
`26a91fa1086b93ba3becbdcfc3ecaa94a883d8373182b783f008ab3310ccd2ba`.
It leaves 25860 application bytes, with 54120 bytes of static SRAM, a
1024-byte initial stack and 206488 heap bytes before runtime allocations.
Fresh complete backups matched the previously installed Toybox image.
Application-only programming and full post-boot internal/external readbacks
preserve boot, sectors 10/11, all outside-erase bytes, external flash and options
`0x0FFFAAED`. Final internal SHA-256:
`76f047b242effe50e5b36953a0b99a35bf117f12d35bf46233d571ba74c06415`.

Physical serial checks passed for the initial shell echo, retained startup
`dmesg`, `/home/operator`, actual `toybox uname` and `curl -h`. Input then
stalled before the `top` command was echoed. The final clean boot banner was
captured, but its echo did not return. **Physical `top`/NSH `reboot`, peripheral
operation and HTTP transfers remain unqualified**; the recurring serial RX
problem is not repaired. The attached screen remains intact and logging is
off. No credentials were captured/provisioned or journal writes performed.
Private backups, manifest and preservation/serial evidence are in the session's
`files/nuttx-peripherals-device-163219/`. The current build manifest lives in
`files/nuttx-peripherals-workspace/`; the original peripheral-only candidate is
retained separately there as `peripheral-only.bin`/`peripheral-only-manifest.json`.

## LEDs, OLED and sensors

After the Toybox installation, the requested separate implementation agent
added a fixed-resource `board` application. It is now included in the installed
combined image above; physical operation is still unqualified.

```text
board led red on
board led red off
board screen clear
board screen text 0 "NuttX ready"
board sensors hts221
board sensors lps22hb
board sensors lsm6dsl
board sensors lis2mdl
```

LED names are `wifi`, `azure`, `user`, `red`, `green` and `blue`. Screen text
uses rows `0..7`, at most 21 printable ASCII characters per row; writing a
shorter string clears the remainder of that row. Startup requests LEDs off
and OLED blank, without an autonomous demo task.

The implementation uses a serialized fixed-resource `BOARDIOC_USER+2`, retaining
Wi-Fi storage operations `+0/+1`. LEDs use the SDK's active-high pin assignments:
Wi-Fi PB2, Azure PA15, user PC13, RGB PB4/PB3/PC7. Shared I2C1 uses PB8/PB9 at
100 kHz with an explicit 100-ms transaction deadline. Access errors are reported,
not converted into fabricated readings. Forced termination leaves peripheral
access fail-closed until reset.

Source-verified identities are HTS221 at `0x5f`/ID `0xbc` for temperature and
humidity, LPS22HB at `0x5c`/ID `0xb1` for pressure and temperature, LSM6DSL at
`0x6a`/ID `0x6a` for acceleration/angular velocity, and LIS2MDL at `0x1e`/ID
`0x40` for magnetic field. The stale SDK LPS22HB `0xbd` macro is not accepted.
OLED address `0x3c` and initialization follow the SDK's VGM128064, labeled
`ssd1106`, with its SSD1306-compatible sequence; actual silicon identification
has not been verified. Microphone capture is unsupported.

Twenty-seven host tests pass, including sanitized command, transport/ownership,
rendering, conversion, identity rejection, timeout, malformed-input and cleanup
coverage. The fifteen earlier simulator integrations are separate Toybox/shell
qualification, not new physical peripheral tests. The actual command and STM32
I2C implementation link in the ARM build; all earlier requested options and
Toybox settings remain unchanged.

The original peripheral-only candidate was **698140 bytes**, SHA-256
`94a4ae3624e89afc584d7ade1aef68af8169980f4ffa8b85cf010872f6d8c366`,
at `0x0800C000..0x080B671C` exclusive. It leaves 39140 application bytes;
static SRAM is 49944 bytes, initial stack 1024 bytes and pre-runtime heap
210664 bytes. Its independently verified manifest and test/build logs live in
the session's `files/nuttx-peripherals-workspace/`, separate from the original
installed Toybox artifacts. That candidate was not flashed; the combined image
above supersedes it. No physical readings/calibration, microphone support or
serial-input repair is claimed.

## Toybox 0.8.14

The profile adds the real pinned NuttX Toybox port alongside NSH, not as its
replacement. Invoke `toybox COMMAND ARGUMENTS`, for example:

```text
toybox help
toybox help cp
toybox ls /home/operator
toybox cp note.txt copied.txt
toybox sort input.txt -o ordered.txt
toybox uniq ordered.txt
toybox wc -l ordered.txt
toybox xxd ordered.txt
```

The 27 selected applets are `basename cat chmod cksum cmp cp dirname echo
false head help ls mkdir mv pwd rm rmdir sleep sort sync tail touch true
uname uniq wc xxd`. Existing NSH commands, networking, editor, cron, SSH,
completion, home and explicit Wi-Fi persistence commands remain enabled.
Toybox is not GNU coreutils, Bash, or a Linux process environment.
Filesystem metadata and permissions still have NuttX/TMPFS limitations.

Bare `toybox` opens the port's small whitespace-tokenizing prompt; `exit`
returns to NSH. It is not toysh, does not support quoting/redirection/completion,
and does not bridge to other NuttX applications. Prefer NSH for interactive
editing, quoted filenames, scripts and redirection.
Oversized prompt input and excess arguments are rejected, not silently executed
as truncated commands; diagnostics are flushed before the next prompt.

Flat NuttX shares Toybox's globals. A nonblocking guard permits one invocation
at a time and explicitly rejects concurrent ones. Normal success/error exits
return through the port's rebound trap and release the guard. **Ctrl+C or
SIGKILL during Toybox requires a board reset before Toybox can run again**:
the guard deliberately remains closed rather than reuse interrupted shared
state. NSH remains available. Do not background an interactive Toybox prompt.

The build enables Toybox cleanup, frees its option vector, avoids allocating
a new 4-KiB stdout buffer per command, and fixes two `ls` node-cleanup paths.
TMPFS now reports object-based inode identities so `cp` can distinguish files
while retaining same-file/truncation protection. These identities are scoped
to this bounded single-heap profile, not a general filesystem ABI guarantee.
Toybox output is unbuffered. Applet configuration and source hashes are
verified; application objects are cleaned to prevent stale generated-header
configurations from reaching the final image.

Twenty-four host regressions and fifteen actual pinned NuttX simulator
integration tests pass. The latter include real copying/renaming, same-file
protection, sorting/counting/hex output, error statuses, concurrency rejection,
forced-termination behavior, prompt bounds, 240 repeated commands without
unbounded heap growth, and the prior completion/signal cases.

The first installed Toybox image, now superseded by the combined image above,
was **692276 bytes**, SHA-256
`c4f013f673c48aa04ad88c0824da6cd5716c1488575eecb4e1d38548716825cb`,
leaving 45004 application bytes and 210744 heap bytes before runtime
allocations. Static SRAM extent is 49864 bytes and the idle stack is 1024 bytes.
**Installed on ST-Link suffix `163219`.** Fresh full private backups matched the
prior SDIO-fixed firmware. Application-only programming and full post-boot
internal/external readbacks preserve vendor boot, sectors 10 and 11, all bytes
outside application erase sectors, complete external flash and options
`0x0FFFAAED`. The final internal SHA-256 is
`27de5ecf9295e73f721dda13ed09ce24b7b02fbb2964a86380e437819afb3b61`.
The running-target SWD connection initially failed before reading/writing flash;
the successful backup/installation used an under-reset connection.

A fresh NuttX boot and the first serial NSH echo roundtrip passed. Serial input
then stopped responding again, including after disabling screen flow control
and pacing command injection. This recurring pre-existing symptom still needs
a physical USB reconnect to test the ST-Link bridge. **No actual on-board
Toybox command, home/completion check, or journal write is claimed as passed.**
The existing screen remains intact, forward logging is off, and no credentials
were captured or provisioned. Reset clears the previous RAM-only Wi-Fi setup.
The installed image's backup, gate, manifest and preservation evidence remain
private in the session's `files/nuttx-toybox-device-163219/`.
The source archive's license and upstream notices are retained in the verified
workspace; no third-party source is substituted with a host executable.

## Userland additions included in the Toybox image

The user reported working Wi-Fi setup and ping on the earlier SDIO-fixed image.
That is user-observed IP connectivity, not an SSH-login result. The following
additions are now included in the installed combined image; their physical
qualification is limited by the serial-input blocker described above.

**Filesystem completion:** Tab now completes the last file/directory argument,
including absolute paths, relative paths after `cd`, and quoted/escaped spaces.
Directories receive a trailing `/`; `cd` completion filters out files.
Ambiguous names extend their shared prefix and list up to 16 possibilities.
The common prefix considers every match, including undisplayed ones. Existing
command-name completion remains available. Completion does not execute variable
or command substitutions and skips names containing terminal control characters.
This is a small NSH extension, not full Bash context-aware completion.

**Writable home:** boot mounts another TMPFS at `/home`, creates
`/home/operator`, and sets the compiled default working/home directory there.
`/data` and `/tmp` are unchanged. All three filesystems, including home files,
remain RAM-only and are lost on reset. NSH tasks use at least 4096-byte stacks
in this profile to accommodate filesystem completion.

To use these additions:

```text
pwd
echo hello > /home/operator/note.txt
cat /home/operator/no<TAB>
cd /home/oper<TAB>
```

`<TAB>` means press the Tab key, not type those characters.

**Persistent Wi-Fi:** one WPA2-PSK/CCMP profile can be explicitly saved and
loaded using onboard internal flash, without adding storage hardware:

```text
wifi_save "YOUR_SSID"
```

Enter the passphrase at its hidden prompt, never in arguments/history. This
stores a profile but does not change or verify the current connection. Existing
RAM-only credentials are not extracted: enter them once again when saving.
In the earlier diagnostic image, after a reset restore the saved profile
explicitly; the installed networking image now does this automatically:

```text
ifup wlan0
wifi_load
renew wlan0
ifconfig
```

The earlier image had no automatic association, DHCP or SSH startup; the
installed networking image adds background association and boot DHCP. Restore
errors are reported, and a bad network cannot block boot or serial access.
The profile stores only SSID and passphrase, not leases, static IP configuration,
SSH accounts/keys, clock, files or cron jobs. `wifi_join` still works without
writing storage.

### Wi-Fi storage ownership and failure limits

The journal owns only internal sector 11, `0x080E0000..0x080FFFFF` (128 KiB).
The linker/image limit stays below `0x080C0000`; vendor boot, legacy settings
in sector 10, options and all external flash remain outside the journal.
This is separate from the vendor external-flash configuration format.

The first save requires the **entire sector to be erased/blank**. Foreign or
unrecognized data causes an error, never an erase or migration. No journal read,
claim or write happens at boot; the networking image reads only at boot.
An application update must preserve sectors
10 and 11; switching to another firmware/OTA layout may destroy these settings.

Records are 128 bytes: eight-byte format/version magic, SSID/passphrase lengths,
bounded payload, CRC-32 at offset 120 and a zero commit word at offset 124.
The ownership header additionally identifies the base, size and record size.
Writes are read-verified before the final commit, then verified again. A mutex
serializes access. The board adapter bounds every access to this sector, checks
the configured geometry, re-locks flash after programming and restores/resets its
data cache, including on error.

There are **1023 profile slots**, minus interrupted appends. Saving unchanged
credentials consumes no slot. Old records are never erased or reused; an
interrupted update leaves the last committed profile usable. Full storage
returns an error instead of erasing the only good profile. A corrupted committed
record fails closed instead of silently reverting to older credentials.
Interruption of the very first ownership-header write can leave storage needing
manual backup/recovery. There is no formatting, reclamation or secure-delete
command; such maintenance requires separately approved, exact-sector recovery.

**The passphrase is plaintext in flash.** Superseded profiles remain physically
present. CRC detects corruption, not malicious modification. This flat/no-MMU
developer image does not isolate mutually untrusted tasks or defend secrets
against physical/debugger access. TMPFS modes are not a security sandbox.

### Verification

Twenty host tests pass, including ASan/UBSan tests of the real completion,
journal, board adapter and provisioning commands. Journal coverage includes
257 byte-prefix interruption cuts, foreign data, maximum/invalid lengths,
corruption, capacity exhaustion, read failures, short writes and false-success
write/readback failures. Adapter tests check bounds, geometry, dispatch, cache
restoration and flash re-locking, including failures.

Eight tests pass against the actual pinned NuttX ARM64 simulator: five exercise
real NSH file/directory completion, writable TMPFS home, relative/absolute paths,
spaces, literal shell metacharacters and preserved command completion; three
retain the earlier signal checks.
The prompt matcher distinguishes a completion redraw from a completed command.
These are simulator/host results, not physical flash programming or cold-boot
Wi-Fi restoration tests.

Before adding Toybox, the userland-only ARM image was **666768 bytes** at
`0x0800C000`, SHA-256
`6b6cc62f7ea97ddb87195f9c358d54bacdcc10d0adc7140bebb7f106dfbe597f`.
It leaves 70512 application bytes, uses 40464 bytes of static SRAM, reserves a
1024-byte initial idle stack and leaves 220144 bytes before runtime allocations.
The build manifest retains source/config/ELF/BIN identities and region checks.
**Not installed:** flashing/resetting requires a separate request and fresh
private backups. Physical journal programming, restart retention and restored
association/DHCP remain untested. No USB/serial access or credentials capture
was performed for these additions.

## SDIO transmit-alignment correction: installed, readback verified

The user-reported `renew wlan0` crash asserts at
`stm32_sdio_m3m4_v1.c:2872`, the transmit DMA preflight check. The installed
ELF resolves the supplied call chain through `bcmf_sdio_thread`,
`bcmf_sdpcm_sendframe`, `bcmf_transfer_bytes`, and `sdio_io_rw_extended` to
`stm32_dmasendsetup`. This is a driver failure, not a DHCP-server rejection.

The pinned Broadcom frame layout deliberately aligns `data + 4` for receive
DMA, which reads the first word separately. Transmit previously used `data`
itself. On STM32F4 the configured four-word DMA bursts require 16-byte alignment
when crossing a 1 KiB boundary. A 384-byte transfer beginning at the reported
stack's `0x20003acc` crosses that boundary without the required alignment.

Patch `0003-bcmf-sdio-tx-alignment.patch` starts outgoing SDIO frames after
the reserved first word, reserves the additional buffer space, and writes the
SDPCM wire header at the selected frame base. It covers both control and data
transmits, leaves the receive offset unchanged, and preserves GSPI behavior.
DMA preflight and assertions remain enabled; disabling them would hide the
invalid transfer instead of fixing it.

The ASan/UBSan regression compiles the prepared driver's actual frame types,
allocation and queue functions. It checks all eight pool positions, all accepted
control/data lengths, header placement, payload preservation and rounded-transfer
bounds, for SDIO and GSPI. It fails on the original SDIO allocation and passes
with the patch. Run it against the prepared pinned source alongside host tests:

```text
NUTTX_SOURCE_TESTS=/absolute/path/to/nuttx python3 -m unittest discover -s experiments/nuttx -p 'test_*.py' -v
```

**Verified build:** the corrected raw image is 662,784 bytes at `0x0800C000`,
SHA-256 `0364330aebbb6a5858beb3de0ae98607f2925f99e7facacfed7f8139f82b5ae1`.
It leaves 74,496 bytes in the application slot, uses 40,432 bytes of static
SRAM, and leaves 220,176 bytes before runtime allocations. The extra frame
storage costs 128 static bytes across the eight-frame pool. Requested options,
source identities, DMA preflight/capability checks and debug assertions are
retained and verified. Seventeen host regressions pass; the three separately
qualified simulator signal tests are skipped unless their simulator is selected.

**Installed after explicit approval** on ST-Link suffix `163219`. Fresh complete
private backups matched the previous signal-fixed image. Full post-boot readbacks
verify the new application and erased tail, unchanged vendor boot/settings and
all bytes outside application sectors 3-9, unchanged external flash, and options
`0x0FFFAAED`. The final internal SHA-256 is
`08eee46b19f261e9204d848e60d709296a0b078cd3c5a35e756230179e18b38e`.
Evidence and complete backups are private in `files/nuttx-sdio-device-163219/`.

Initial physical NSH commands, wrapped-sleep Ctrl+C, WLAN UP and scanning passed.
**The `renew wlan0` retest is inconclusive:** serial input/output stopped
responding during the test without a captured assertion, and the existing screen
session subsequently exited. Direct-console attempts also failed to obtain
command responses. A read-only CPU sample resolved to the idle task, not an
assertion; that does not prove DHCP worked or rule out another driver issue.
After final preservation verification, a fresh NuttX boot banner and prompt were
observed over serial. The port is released, capture is stopped and the board is
left freshly reset, with RAM-only setup cleared. Reconnect USB/reopen serial
before retrying `ifup wlan0`, private association and `renew wlan0`.
No credentials, association, DHCP lease, IP traffic or SSH login were provisioned
or qualified by this trial. The alignment regression was also rerun using the
profile's actual two-byte network guard setting.

## Historical signal-fix installation and physical tests

The current source enables default signal termination (`SIG_DEFAULT` and
`SIG_SIGKILL_ACTION`) and serial Ctrl+C (`TTY_SIGINT`, character `0x03`).
The earlier installed image below lacks these settings. Stop-family signal
actions and Ctrl+Z remain disabled: this is not Unix shell job control.

The new ARM image is **662,768 bytes**, SHA-256
`4da1404538944c369ad4bbccd5bfa9742b1bc125d5fc5c67978fbe62caa8530b`,
leaving 74,512 bytes in the application slot. Static SRAM and pre-runtime heap
figures are unchanged. After explicit flashing approval, this image was installed
on ST-Link suffix `163219` at `0x0800C000`, erasing only application sectors 3-9.
Fresh complete internal/external backups matched the previous qualified image.
Complete post-boot readbacks verified the new image, unchanged vendor boot,
settings and external flash, and options `0x0FFFAAED`. The final internal SHA-256
is `7c4f4dba15e507c242161a7e1f7021b2dc1fb3bcf2671b43b704a0b86f78948d`.
Private backups and evidence are in `files/nuttx-signals-device-163219/`.

**Verified:** sixteen existing host regressions pass, including secret-input
Ctrl+C cancellation, buffer clearing and terminal restoration. Three additional
tests run the pinned NuttX ARM64 simulator through its actual serial driver and
NSH: SIGKILL removes a background task that keeps waiting after an ignored signal;
serial Ctrl+C terminates a foreground application without killing the interactive
shell; and `sh -c "sleep 60"` can be interrupted. All three fail with the original
disabled signal settings and pass with the fix.

**Verified on the physical board:** serial Ctrl+C interrupts the wrapped sleep;
Dropbear starts and listens on port 2222; `kill -9` removes background Dropbear;
and Ctrl+C removes a clean-boot, listening foreground Dropbear while the
interactive shell survives. Restarting Dropbear immediately after SIGKILL failed
with listen error 98 (address in use); reset is required in that tested case.
Task termination does not guarantee application/socket cleanup. The final clean
reset leaves no Dropbear running, WLAN UP but unassociated, and a responsive
shell with Ctrl+C rechecked. Reset cleared all RAM-only setup and test files.
The existing screen session was reused; forward-only logging is now off.
SSH authentication and actual network connectivity remain unverified.

To check the installed image:

```text
ps
kill -9 PID
sh -c "sleep 60"
```

Replace `PID` with the actual Dropbear task ID from `ps`. Press Ctrl+C during
the wrapped sleep to return to the prompt. NSH assigns the controlling terminal
to foreground applications, not ordinary foreground internal commands: use
`sh -c "COMMAND"` for those. At the prompt use Ctrl+U to clear the input line;
this change does not add Bash-style prompt Ctrl+C cancellation. Hidden password
prompts continue to handle Ctrl+C themselves and restore terminal settings.
Forced termination skips application cleanup; it is not a Wi-Fi-driver recovery
mechanism.

To reproduce the integration checks, use separate clean checkouts of the NuttX
and apps commits in `sources.json`, in sibling `nuttx` and `apps` directories.
On the ARM64 Linux build container, copy `tests/signals/` to
`apps/az3166signal/`, configure `sim:nsh`, remove the generated `apps/Kconfig`,
and run `make TOPDIR=/absolute/path/to/nuttx preconfig` in `apps`.
Copy `tests/signals/defconfig` to `nuttx/.config`. The updated fixture also tests
filesystem completion: apply `patches/apps/0001-readline-paths.patch` to the
pinned apps checkout and copy `readline/az3166_paths.h` to
`apps/system/readline/az3166_paths.h`. Then run
`make olddefconfig && make -j2` in `nuttx`. Finally run:

```text
NUTTX_SIGNAL_SIM=/absolute/path/to/nuttx/nuttx python3 test_signals.py -v
```

The integration tests are skipped during ordinary host discovery unless that
environment variable is set. Never substitute the live board for this fixture.
No SSH startup defect has been reproduced; port 2222, private account creation,
Wi-Fi association and DHCP remain prerequisites, not fixes supplied by signals.

## Historical enhanced-userland installation (before the signal fix)

The shell is **NSH, not GNU Bash, ash or a POSIX-compatible shell**.
The compiled profile enables command-name tab completion, cursor/Emacs
editing, four history entries, quoting, variables, command substitution,
redirection, scripts, conditionals and while/until loops. It includes the small
`vi` editor and the usual NSH file commands (`ls`, `cat`, `cp`, `mv`, `rm`,
`mkdir`, `pwd`, `source`, and `sh`).

`/data` and `/tmp` are TMPFS mounts: files, jobs, passwords and SSH identity
are **RAM-only and lost on reset**. No SD card or external-flash writes are
required. Persistent onboard SPI storage remains separate, unimplemented work;
the existing external flash contains vendor and application data, not a free
blank disk.

**Verified build/host results:** the enhanced raw image is 661,608 bytes
at `0x0800C000`, SHA-256
`3feb3c3d336844619665ca1f6e83979d3b3a6fa8dbdf1cf9d0750570d4dc78ee`.
It leaves 75,672 bytes in the preserved application slot. ELF sections use
40,304 bytes of static SRAM including alignment, followed by the 1,024-byte
idle stack. There are 220,304 bytes before runtime allocations; this is not
measured free memory after Wi-Fi/SSH startup.

Sixteen host tests pass, including ASan/UBSan cron parsing/matching, invalid
crontab preservation, task-start failure, and synthetic-PTY non-echo input,
overflow/cancel/hangup clearing and terminal restoration. The actual ARM
firmware compiles and links with all requested options retained and no weak
`urandom` fallback. The build uses `-Os` and the architecture's setjmp support.
No simultaneous Wi-Fi/SSH/editor/cron runtime capacity is claimed.

**Verified on hardware after explicit flashing approval:** the selected board
(ST-Link suffix `163219`) boots the enhanced image, responds over the existing
115200-baud screen session, completes internal/builtin commands with Tab,
reads 32 bytes from the hardware RNG, creates/reads RAM files in both mounts,
sets UTC, installs/lists a crontab, executes its actual NSH command and stops
the scheduler. Wi-Fi brings `wlan0` UP and scans seven access points, including
after the final preservation-check reset.

Full post-boot internal readback matches the installed application and erased
tail, with vendor boot and settings unchanged. All 2 MiB of external flash
match the fresh preflight backup, and options remain `0x0FFFAAED`.
Private evidence and the original RTEMS restoration image are in the session's
`files/nuttx-userland-device-163219/`. The final shell is responsive and WLAN
is UP, but not associated. Serial capture was stopped before handoff; the
existing attached screen session was neither replaced nor taken over.

**Not verified on hardware:** interactive vi/editing/history, association,
DHCP, DNS, NTP synchronization, IP traffic or SSH login. No Wi-Fi credentials,
SSH account or persistent filesystem was provisioned. The final reset cleared
the temporary verification files/jobs/clock; set up your own after boot.

The first hardware cron test caught a stale NSH API assumption: direct
`nsh_system()` treats the argument as a script and exits its caller. The fixed
image uses NuttX's existing synchronous `system()` wrapper, which spawns
`nsh -c COMMAND` and waits, leaving the scheduler alive. Host regressions now
cover daemon execution and launch/wait fault handling as well as installation.

## Wi-Fi and encrypted remote setup

These are setup instructions, not evidence that association or IP connectivity
already works. Use a private authorized
2.4 GHz WPA2-PSK/CCMP network. Issue commands separately:

```text
ifup wlan0
wifi_join "YOUR_SSID"
renew wlan0
ifconfig
ntpcstart
ntpcstatus
date -u
sshpasswd operator
dropbear &
```

`wifi_join` asks for an 8-63-character PSK without echo; `sshpasswd` asks
for a password and confirmation without echo. Do not put passwords in command
arguments, scripts or history. Informational wireless tracing remains disabled.
An association request or successful daemon start is not proof of association,
a DHCP lease, NTP synchronization or a usable SSH session. Verify the address
and UTC clock before relying on networking or jobs.

From a trusted client, after confirming the assigned address:

```text
ssh -p 2222 operator@DEVICE_IP
```

The pinned Dropbear port provides encrypted **NSH** sessions, password
authentication, ECDSA P-256 host keys and Curve25519 key exchange. AES-128-CTR
with SHA-256 HMAC and ChaCha20-Poly1305 are included. Compression, SCP,
public-key login and forwarding are disabled. It serves sessions serially,
with a 16,384-byte server stack and an 8,192-byte NSH session stack. Patch
`apps/0005` shrinks the receive window to 8 KiB and the maximum packet payload
to 4 KiB. Measured with stack coloration after key exchange and password login,
the server used 5,816 bytes of its stack and the session NSH 2,016. With the
other autostarted services running, about 80 KB of heap stayed free during a
session, and free memory did not change across repeated logins. Only
interactive (`ssh -t`) sessions work; `ssh host command` gets `exec request
failed`.

There is no default account/password. Create one with `sshpasswd USER`,
or log in with a key. Only ECDSA nistp256 keys are accepted
(`ssh-keygen -t ecdsa -b 256`); `ssh-ed25519` and RSA lines are ignored.
Any username works with a listed key, because accounts are synthetic.
A key line is exactly 160 characters without a comment, which is the NSH
line limit, so write it in two parts (or upload it with the WebPanel and
`cp` it):

```
echo -n "ecdsa-sha2-nistp256 AAAA...first part" > /home/.ssh/authorized_keys
echo "...rest of the key" >> /home/.ssh/authorized_keys
```

Dropbear refuses the file if `/home/.ssh` is group/other writable (checked
on hardware with mode 0777); boot restores 0700. Password login stays
enabled.
The NuttX password library requires at least 8 characters including an
uppercase letter, a lowercase letter, a digit and one of
`!@#$%^&*()_+-=[]{}|;:,.<>?`. Start the server with `dropbear &`, or add
that line to `/home/operator/.afterboot`. The host key
(`/home/.ssh/dropbear_ecdsa_host_key`) and accounts (`/home/.ssh/passwd`)
are on persistent LittleFS, so the host identity survives resets and
reflashes. `/home/.ssh` is created at boot with mode 0700; modes are not an
access boundary in this flat build.
Hardware `/dev/urandom` supplies SSH randomness and seeds password-salt
generation. A hardware RNG failure must be diagnosed, not bypassed with a
predictable seed. All authenticated accounts have device-owner authority in
this flat build: usernames are not an isolation boundary. Keep this experimental
service on a trusted LAN, not exposed to the Internet. If the host identity
ever changes (for example, if `/home/.ssh` is deleted), verify it through a
trusted route rather than disabling client host-key checking.

## Bounded cron jobs

Create `/data/jobs` using `vi`, with five UTC time fields followed by an NSH
command. For example:

```text
* * * * * echo tick >> /data/cron.log
*/5 * * * * sh /data/maintenance.nsh
```

Then install and manage the table:

```text
crontab /data/jobs
crontab -l
cron start
cron status
cron stop
crontab -r
```

The scheduler accepts minute/hour/day-of-month/month/weekday, wildcards,
comma lists, ranges and wildcard/range steps. Sunday is 0 or 7. Restricted
day-of-month and weekday use the usual OR rule. Blank/comment lines are allowed.
Limits: eight jobs, 159-byte commands, 383-byte lines, 4,096-byte table.
Installation validates before replacing `/data/crontab`; invalid, oversized
or NUL-containing input preserves the previous table.

Jobs run serially through NSH with no catch-up queue or overlapping scheduled
invocations. Each command uses a temporary 8,192-byte NSH task and the daemon
waits for its completion. A launch/wait failure stops scheduling and marks it
faulted until reset, rather than risk overlapping a child of unknown status.
A long command delays later jobs; stop waits for the current
command. Use foreground commands and absolute paths: an explicit `&` inside a
job requests NSH background execution outside the scheduler's non-overlap
policy. No `@reboot`, environment assignments, `%` stdin processing or
`crontab -e`. Cron does not auto-start, and all jobs disappear after reset.

An unset pre-2020 clock suspends scheduling. Duplicate minutes and backward
clock jumps do not rerun jobs. `ntpcstart` uses the configured NTP servers;
`date -u` checks the result. Offline, `date -u -s "MMM DD HH:MM:SS YYYY"`
sets a supplied current UTC time. This profile does not qualify RTC retention.
Monitor `/data/cron.log` during a trial and remove or truncate it: TMPFS logs
are bounded by available RAM, not automatically rotated.

## Historical scanning-only hardware results and limits

**Verified on one physical AZ3166:** NuttX 13.1.0 boots through the retained
MiCOKit vendor bootloader, provides NSH over the ST-Link USB console at 115200,
loads the onboard BCM43362 firmware, brings `wlan0` UP, and scans nearby
2.4 GHz access points (6-8 across the tests). This is actual radio scanning,
not just registration of a network interface. A per-MCU locally administered
MAC replaces the RF
configuration's placeholder MAC.

The original scanning-only 554,772-byte image has SHA-256
`b816889eec6e24d52a5c7fa07d9527234b1335ffd996c019f79caea2a27ddb00`.
It passed complete internal/external preservation readbacks, then a fresh boot
and three successive scans returning 7, 6 and 7 access points. NSH remained
responsive and the interface was left UP at the end of that trial.
Four host image-boundary tests passed for that profile.
The image and complete recovery backups are retained privately, not released.

**Not verified:** association, WPA2 authentication, DHCP, DNS or IP traffic.
This board had no usable project Wi-Fi credentials; no credentials from other
boards were copied. Those tests need an explicitly authorized test network.
Network names, credentials, device dumps and full serial logs stay outside git.

**Bring-up workaround:** the board polls the driver's interrupt callback every
20 ms using HPWORK, explicitly priority 224 above the radio daemon at 192.
In-band SDIO interrupts stormed; the separate PC0 interrupt
did not deliver the initial firmware credits in this test. Software-triggered
interrupts demonstrated the missing wakeup, and polling allowed autonomous
startup and scanning. This is not hardware-interrupt qualification, a power or
throughput benchmark, or production-ready Wi-Fi support.

The bring-up log includes a recoverable `sdio_io_rw_extended: error 1` before
`ifup wlan0...OK`. It is not being treated as an error-free driver qualification.

Start networking once after a board reset. An `ifdown` followed by `ifup` failed
in testing with SDIO/control-response timeouts; reset the board before retrying.
Repeated interface restart remains an open driver/port issue.

Neither NuttX profile includes sensor, display, MQTT, web administration, OTA,
automatic rollback, credential persistence or unattended-connectivity guarantees.
It is a flat embedded RTOS build, not Linux or a desktop Unix.

## Wiring and boot adaptations

| Function | Configuration |
|---|---|
| MCU configuration | STM32F412ZG selector, 1 MiB internal flash, 256 KiB SRAM |
| Clock | 26 MHz HSE, PLL M=13/N=192/P=4/Q=8, CPU 96 MHz |
| USB console | USART6 TX PA11, RX PA12, 115200 8N1 |
| SDIO | CLK PC12, CMD PD2, D0 PC8, D1 PC9, D2 PC10, D3 PB5 |
| SDIO clocks | 400 kHz identification, 12 MHz transfer |
| Radio reset | PA9, active low |
| Radio sleep-clock control | PA8 low, matching the SDK's internal-clock mode |
| Application | Raw BIN at `0x0800C000`, maximum `0xB4000` bytes |
| Preserved flash | Vendor boot below `0x0800C000`; settings at `0x080C0000` |
| RAM | Starts at `0x20000200`, preserving the first 512 bytes |

The overlay uses NuttX's existing F412ZG architecture definition. Debugger
identification verified the F412 family and flash capacity, not the physical
package suffix.

Use the SDK's `PeripheralNames.h` for the USB console: generic `SERIAL_TX/RX`
in `PinNames.h` identify the expansion UART instead. Older MiCO board comments
also name different USART6 pins. PA11/PA12 were verified on hardware.

The vendor bootloader leaves Cortex-M `SLEEPDEEP` set. Early board setup clears
it and `SLEEPONEXIT`; otherwise NuttX's first idle WFI enters STOP and loses the
PLL clock. VTOR was verified at `0x0800C000`.

The first upstream patch corrects the F412ZG's highest USART
instance from 4 to 6. NuttX's serial driver treats that value as an instance
limit, not a population count, and otherwise silently compiles out USART6.
The second patch exposes the F412 hardware RNG capability and its AHB2 clock
enable bit without advertising absent crypto/hash peripherals. ST's
[exact F412 device header](https://github.com/STMicroelectronics/cmsis-device-f4/blob/master/Include/stm32f412zx.h)
and [F412 RNG example](https://github.com/STMicroelectronics/STM32CubeF4/tree/master/Projects/STM32F412G-Discovery/Examples/RNG/RNG_MultiRNG)
establish the register, clock bit and IRQ. NuttX already maps its base at
`0x50060800` and IRQ 80. The PLL Q output is 48 MHz; hardware response remains
unqualified.

The build checks the pinned commits, applies these patches idempotently, rejects
other tracked source changes, and checks that requested features remain enabled.

## Isolated build

Requirements: Git, Docker, and the project's existing
`framework-arduinostm32mxchip` SDK directory. Keep the workspace outside this
repository. No compiler or Python installation is added to the host.

From the repository root, choose absolute workspace and SDK paths:

```sh
export NUTTX_WORKSPACE="$HOME/az3166-nuttx-work"
export AZ3166_SDK_ROOT="/absolute/path/to/framework-arduinostm32mxchip"
mkdir -p "$NUTTX_WORKSPACE"
git clone https://github.com/apache/nuttx.git "$NUTTX_WORKSPACE/nuttx"
git -C "$NUTTX_WORKSPACE/nuttx" checkout --detach 2b5c0de5e933281c209f954a63b99cf10c132346
git clone https://github.com/apache/nuttx-apps.git "$NUTTX_WORKSPACE/apps"
git -C "$NUTTX_WORKSPACE/apps" checkout --detach 3c772ea35b9245972e18999828f7b533e6fc57cc
docker build -t az3166-nuttx:13.1.0 experiments/nuttx
docker run --rm --cpus=2 --memory=2g \
  -v "$PWD:/repo:ro" \
  -v "$NUTTX_WORKSPACE:/work" \
  -v "$AZ3166_SDK_ROOT:/sdk:ro" \
  az3166-nuttx:13.1.0 \
  python /repo/experiments/nuttx/build.py --workspace /work --sdk-root /sdk --jobs 2
```

Outputs are `nuttx/nuttx.bin`, `nuttx/nuttx`, and `build-manifest.json` in the
workspace. The manifest records source commits, patch/input/configuration hashes,
compiler, raw image/ELF hashes, vectors, allocated sections, static RAM and
preallocation heap. A failed build removes the previous manifest; never install
an old BIN merely because it still exists. Source revisions and the base image
are pinned; apt packages
and build timestamps mean this is not a bit-for-bit reproducible toolchain.
The helper builds and validates only: it never opens USB or programs a device.

Dropbear's archive is checksum-pinned in `sources.json`. Source preparation
validates archive paths/bounds, applies the released compatibility patches with
zero fuzz plus two exact-context overlays, and verifies prepared-file hashes on
reuse. It avoids the upstream unchecked download/silent-patch recipes.

Host tests (requires a working C compiler with ASan/UBSan):

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover \
  -s experiments/nuttx -p 'test_*.py' -v
```

## Installation and recovery boundaries

Do not use the normal `pio run --target upload` for this image. Do not install
it through this project's recovery-aware OTA or on a protected recovery board:
NuttX does not implement that boot ABI, watchdog or confirmation contract.

Before any experiment, identify the exact ST-Link/MCU, inspect options and the
vendor boot/update state, and make private full internal and external backups.
The tested board retained its vendor bootloader and options `0x0FFFAAED`;
no mass erase, boot replacement, protection change or external-flash write was
performed.

Program **only the validated raw BIN at `0x0800C000`**, using an explicitly
selected ST-Link. Do not flash the ELF: its load segment can include ELF-header
padding below the application even though the raw image starts correctly.
Round the image end up to a physical erase boundary, ensure that stays below
the settings sector, then verify the exact programmed bytes and all flash
outside those erase sectors against the same board's backup.

The original scanning image needed sectors 3-8, ending at `0x080A0000`.
The enhanced image would need sectors 3-9, ending at `0x080C0000`. For that
future trial, restoration must use that same board's fresh original
internal-backup offsets `0xC000..0xBFFFF`, not another board's dump or the
earlier smaller erase range. Program that bounded raw restoration range at
`0x0800C000` and compare the complete internal readback to the fresh backup.
Recalculate the boundary for another image. Keep the
vendor bootloader, settings and option bytes unchanged.

Initial NSH radio test, issuing one command at a time:

```text
uname -a
free
ifup wlan0
ifconfig
wapi scan wlan0
```

The installed image connects only using an existing saved profile; without one,
use the explicit radio commands above. `wapi help` lists the pinned version's
WPA/ESSID commands. Do not enable wireless informational tracing while supplying
credentials: upstream packet hexdumps can disclose them. Such tracing also
disturbed USB input timing during bring-up.

## Saved fallback options

| Option | Saved entry point | Status |
|---|---|---|
| Zephyr | [AZ3166 board documentation](https://docs.zephyrproject.org/latest/boards/mxchip/az3166_iotdevkit/doc/index.html), target `az3166_iotdevkit` | Exact board support exists, but its board documentation lists onboard Wi-Fi as unsupported. Not built or flashed here; not a ready Wi-Fi fallback. |
| FUZIX | [EtchedPixels/FUZIX](https://github.com/EtchedPixels/FUZIX) | Traditional small Unix-like alternative retained for investigation. No working AZ3166/BCM43362 port was established or tested here. Not built or flashed. |

Neither alternative is installed automatically. Preserve this board's backups
and reassess console, flash layout and Wi-Fi independently before switching.

## Source and licensing provenance

- Kernel/apps: Apache NuttX 13.1.0, exact revisions in `sources.json`.
- SSH: checksum-pinned upstream Dropbear source plus the pinned NuttX/apps
  port and released compatibility patches. Upstream MIT/BSD-style notices
  and bundled library licenses remain in the prepared private source tree.
- Link layout: adapted from NuttX's Nucleo-F412ZG linker, Apache-2.0.
- Radio firmware: the pinned NuttX Photon BCM43362 source array.
- Radio calibration: the AZ3166 SDK's `wifi_nvram_image.h`, raw SHA-256
  `0a0a81e68900a845658d785929172dd1df4ea136cd63ceb4881c81b6c698eddb`.
  The generator retains the NuttX and MXCHIP notices; another board's RF
  calibration must not be substituted.

Generated firmware/calibration source and binaries remain in the private build
workspace, not this repository. No vendor SDK archive is linked into NuttX.
