# AZ3166 RTEMS + LibBSD experiment

Experimental RTEMS 6.3 / FreeBSD-14 LibBSD serial trial on
`experiment/rtems-az3166-libbsd`. This is RTEMS with FreeBSD components, not a
FreeBSD operating system. The selected board runs this serial-only image;
the previously qualified NuttX application is preserved as a private fallback.

## Scope and boundaries

The target is the unmodified MXChip AZ3166: STM32F412, 1 MiB internal flash,
256 KiB SRAM, onboard BCM43362 SDIO Wi-Fi, and no added storage.

The application linker reserves `0x0800C000..0x080BFFFF` (737,280 bytes), leaving
vendor boot and legacy settings untouched. SRAM starts at `0x20000200`, retaining
the first 512 bytes. The console overlay selects USART6 PA11/PA12, and clears
the inherited deep-sleep/sleep-on-exit state. CPU/BSP/compiler use the same
Cortex-M4 Thumb soft-float ABI. Configured clocks are 96 MHz CPU, 24 MHz APB1,
48 MHz APB2, with a 26 MHz HSE. Boot and USART6 operation are hardware-tested.

`build.py` has no debugger, USB, serial, or firmware-programming operation.
It checks release archive hashes and extracted regular source-file contents,
builds the kernel and a reduced LibBSD archive, and links a bounded serial-shell
application. The default `--network serial` omits IP protocols. The optional
`--network ipv4` adds the IPv4/loopback probe. An optional `--diagnostic` build uses
synthetic large memory regions strictly for size measurement, and emits no BIN.
Never install its ELF.

Only exact pinned originals or the explicitly derived source overlays are
accepted. The INET header follows upstream's INET6 module-guard pattern.
The serial-only low-memory overlays disable UMA bucket caching and optional
per-zone sysctl exports, select the supported zero-length devctl queue, reduce
UID/GID lookup caches from 64 to 2 entries each, and retain 4 history lines
instead of 32. Original allocator behavior, counters, locking checks and actual
LibBSD initialization remain. IPv4 builds restore the original low-memory
overlay sources; the INET module guard remains.

The image checks reject oversized/truncated raw images and invalid initial
stack/reset vectors. Linker bounds are a separate check. Neither check proves
runtime memory sufficiency, successful boot, or network operation.

## Wi-Fi and shell limitations

The released LibBSD `libbsd.py` module/source inventory does not contain a
BCM43362 SDIO radio driver or STM32F4 SDIO host integration. Its
`dev_nic_broadcomm` module selects the PCI `bge` Ethernet driver, not this radio.
Its optional WLAN modules cover other devices; enabling `net80211` is not a
BCM43362 port. A new host/controller and FullMAC/radio integration is required
before claiming onboard Wi-Fi.

The application explicitly labels its network scope and the RTEMS shell as
**not GNU Bash**. The serial build has **no IP networking**, even though actual
LibBSD kernel initialization is included. No association, DHCP, IP traffic,
or Bash execution has been demonstrated. This experiment does not write
credentials or use external flash.

The upstream LibBSD initializer's 1 MiB block cache is not used. This probe
sets the shared page/mbuf domain limit to 72 KiB and BIO space to 1 KiB in serial mode.
The IPv4 probe uses 64 KiB domains and 16 KiB BIO space. BSD task stacks are
4 KiB in serial mode and 8 KiB for IPv4. The serial Init task runs the public
RTEMS shell main-loop API directly, avoiding another task/stack allocation.
Its stack is 6 KiB; the interrupt stack is 2 KiB. Serial limits are 14 tasks,
40 semaphores and 4 timers. These limits are specific to the tested no-IP trial,
not qualified for additional drivers, services, or networking.

The RTEMS shell does not implement Bash-style `>` redirection. Files are
RAM-backed and disappear on reset. Use `help`, `ls`, `pwd`, `mkdir`, `cat`,
`echo`, `sleep`, `malloc`, and `stackuse`; no persistent storage is provided.

## Reproducing the build

Use a dedicated workspace outside the repository. Download each archive named
in `sources.json` to its `downloads/` directory, verify the pinned SHA-512, and
extract it directly into that workspace. Keep toolchains, downloads, generated
images, maps, and logs out of git.

Build the prerequisite image:

```sh
docker build -t az3166-rtems:6.3 experiments/rtems
```

With the repository mounted read-only at `/repo` and workspace at `/work`, build
the Cortex-M4-only toolchain inside that image:

```sh
cp /repo/experiments/rtems/toolchain.bset \
  /work/rtems-source-builder-6.3/rtems/config/az3166-toolchain.bset
python /work/rtems-source-builder-6.3/source-builder/sb-set-builder \
  --prefix=/work/toolchain --jobs=2 \
  --builddir=/tmp/rtems-build --tmppath=/tmp/rtems-tmp \
  --log=/work/toolchain-build.log az3166-toolchain
```

Then, in the same image/mount layout:

```sh
python /repo/experiments/rtems/build.py --workspace /work --jobs 2
```

Use `docker run --cpus=2 --memory=2g` for resource limits. The build helper rejects
a workspace inside the repository. It emits `image/manifest.json` only after
successful linking and image checks. A diagnostic run writes a separate
`diagnostic/manifest.json`. Build failures remain errors, not usable firmware.
Keep compiler scratch directories on the container's native Linux filesystem:
the first attempt failed changing permissions on read-only MPC source files
through the macOS bind mount. Its failure log was retained; the retry uses
native temporary directories rather than weakening file permissions.
Use the original recipe search defaults: overriding `--configdir` prevented
the nested GMP recipe from being resolved. Copying only the custom buildset
into the existing configuration directory avoids that failed approach.

Focused host checks:

```sh
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest discover \
  -s experiments/rtems -p 'test_*.py'
```

## Trial status

The source archives, prerequisite Docker image, proper ARM RTEMS GCC 13.3.0
toolchain, RTEMS BSP and LibBSD archive builds pass. Four focused source/image
checks plus two focused low-memory overlay checks pass. The first IPv4 application link exceeded the preserved flash slot
by 125,984 bytes; it also exposed the TCP host cache's hidden dependency on
`dev_net`, corrected in the buildset. That failed link is not usable firmware.
The serial-only application is 498,816 bytes at `0x0800C000`, SHA-256
`9c888dd8fbd0dedb83ab2cceeef941c8852754a5d88b0f6afaccb015945f980c`.
It has been flashed and tested on the separately selected experimental board.
No experiment has been committed or published.

The user subsequently approved a **serial-only** flash trial using `screen`,
explicitly proceeding without the Wi-Fi goal. Installation still requires a
fitting image, exact-device selection, fresh private backups, application-only
programming, and readback preservation checks. The selected existing screen
session already owns the 115200-baud USB console; do not open a competing monitor.
A serial shell does not satisfy the earlier onboard-Wi-Fi goal.

Early fitting images failed during actual initialization: UMA bucket/page
starvation, optional per-zone sysctl allocation exhausting the native heap,
devctl's minimum 100-event preallocation (about 100 KiB), and kernel/shell task
allocation failures. Private debugger measurements identified these consumers;
the profile above fixes their footprint without suppressing errors or stubbing
LibBSD initialization.

Verified on the final image: LibBSD initialization and the interactive shell,
serial echo, RAM directory creation/listing, reading the shell-created issue
file, `pwd`, long directory listing, timed sleep and shell return.
Diagnostics reported zero failed native allocations,
4,256-4,272 free heap bytes (2,568 minimum observed), shell/Init stack
high-water use 3,708 of 6,128 usable bytes, and interrupt-stack use 420 of 2,032.
Remaining memory is small: this is a minimal experiment, not general application
capacity or real-time deadline qualification.

Full post-boot internal 1 MiB and external 2 MiB readbacks preserve the exact
application, vendor boot, legacy settings, all flash outside application erase
sectors and options `0x0FFFAAED`. A final reset returned to the working shell
and executed another serial marker. Private evidence and fallback backups are
in the session's `rtems-device-163219-serial-trial/` directory.

The existing screen session remains running at 115200 baud:

```sh
screen -r 86602
```
