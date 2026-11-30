#!/usr/bin/env python3
"""Build and measure the isolated RTEMS/LibBSD baseline; never program hardware."""
import argparse
import hashlib
import json
from pathlib import Path
import shutil
import struct
import subprocess
import tarfile


ROOT = Path(__file__).resolve().parent
FLASH_BASE = 0x0800C000
FLASH_END = 0x080C0000
RAM_BASE = 0x20000200
RAM_END = 0x20040000


def validate_image(image):
    if not 512 <= len(image) <= FLASH_END - FLASH_BASE:
        raise ValueError("Raw image exceeds the owned application slot or is truncated")
    stack, reset = struct.unpack_from("<II", image)
    if not RAM_BASE < stack <= RAM_END or stack % 8:
        raise ValueError("Initial stack is outside usable RAM or misaligned")
    if not reset & 1 or not FLASH_BASE <= (reset & ~1) < FLASH_BASE + len(image):
        raise ValueError("Reset vector is not Thumb code inside this image")
    return {
        "bytes": len(image),
        "address": hex(FLASH_BASE),
        "sha256": hashlib.sha256(image).hexdigest(),
        "stack": hex(stack),
        "reset": hex(reset),
    }


def verify_sources(work, pins, overlays=None):
    work = work.resolve()
    overlays = {} if overlays is None else overlays
    for entry in pins["archives"]:
        archive = work / "downloads" / entry["name"]
        if hashlib.sha512(archive.read_bytes()).hexdigest() != entry["sha512"]:
            raise ValueError(f"Source archive checksum mismatch: {archive.name}")
        with tarfile.open(archive) as source:
            for member in source:
                if member.isfile():
                    path = work / member.name
                    if not path.resolve().is_relative_to(work):
                        raise ValueError("Source archive path escapes workspace")
                    expected = source.extractfile(member).read()
                    actual = path.read_bytes()
                    if actual != expected and actual != overlays.get(member.name, expected):
                        raise ValueError(f"Unexpected source modification: {member.name}")


def run(command, cwd):
    subprocess.run(command, cwd=cwd, check=True)


def small_memory_sources(work, pins):
    changes = {"rtems-libbsd-fb14-6.3/freebsd/sys/vm/uma_core.c": (
        (b"#define\tbucketdisable 0", b"#define\tbucketdisable 1"),
        (b"static void\nzone_alloc_sysctl(",
         b"#ifndef __rtems__\nstatic void\nzone_alloc_sysctl("),
        (b"\nstruct uma_zone_count {", b"\n#endif /* __rtems__ */\n\nstruct uma_zone_count {"),
        (b"\tzone_foreach_unlocked(zone_alloc_sysctl, NULL);\n#ifndef __rtems__",
         b"#ifndef __rtems__\n\tzone_foreach_unlocked(zone_alloc_sysctl, NULL);"),
    ), "rtems-libbsd-fb14-6.3/freebsd/sys/kern/kern_devctl.c": (
        (b"#define DEVCTL_DEFAULT_QUEUE_LEN 1000",
         b"#define DEVCTL_DEFAULT_QUEUE_LEN 0"),
    ), "rtems-6.3/cpukit/libmisc/shell/pwcache.c": (
        (b"#define\tNCACHE\t64", b"#define\tNCACHE\t2"),
    ), "rtems-6.3/cpukit/libmisc/shell/shell.c": (
        (b"#define RTEMS_SHELL_CMD_COUNT         (32)",
         b"#define RTEMS_SHELL_CMD_COUNT         (4)"),
    )}
    originals = {}
    overlays = {}
    for entry in pins["archives"]:
        selected = {name: edits for name, edits in changes.items()
                    if name.split("/")[0] + ".tar.xz" == entry["name"]}
        if not selected:
            continue
        archive = work / "downloads" / entry["name"]
        if hashlib.sha512(archive.read_bytes()).hexdigest() != entry["sha512"]:
            raise ValueError(f"Source archive checksum mismatch: {archive.name}")
        with tarfile.open(archive) as source:
            for name, edits in selected.items():
                member = source.extractfile(name)
                if member is None:
                    raise ValueError(f"Missing pinned source: {name}")
                original = member.read()
                small = original
                for old, new in edits:
                    if small.count(old) != 1:
                        raise ValueError(f"Pinned low-memory policy changed: {name}")
                    small = small.replace(old, new, 1)
                originals[name] = original
                overlays[name] = small
    if originals.keys() != changes.keys():
        raise ValueError("Missing pinned low-memory source archive")
    return originals, overlays


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=2)
    parser.add_argument("--network", choices=("serial", "ipv4"), default="serial")
    parser.add_argument("--diagnostic", action="store_true",
                        help="Link against synthetic memory limits; never generate a flashable BIN")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    work = args.workspace.resolve()
    if ROOT.is_relative_to(work) or work.is_relative_to(ROOT.parents[1]):
        parser.error("Use a dedicated workspace outside the repository")
    pins = json.loads((ROOT / "sources.json").read_text())
    overlays = {
        "rtems-libbsd-fb14-6.3/rtemsbsd/include/rtems/bsd/local/opt_inet.h":
            (ROOT / "opt_inet.h").read_bytes(),
    }
    originals, small_memory = small_memory_sources(work, pins)
    overlays.update(small_memory)
    verify_sources(work, pins, overlays)
    if args.network != "serial":
        for name, original in originals.items():
            (work / name).write_bytes(original)
            del overlays[name]
    for name, data in overlays.items():
        (work / name).write_bytes(data)
    kernel = work / "rtems-6.3"
    libbsd = work / "rtems-libbsd-fb14-6.3"
    prefix = work / "toolchain"
    shutil.copyfile(ROOT / "bsp.ini", kernel / "config.ini")
    run(["python", "waf", "configure", f"--prefix={prefix}",
         f"--rtems-tools={prefix}"], kernel)
    run(["python", "waf", f"-j{args.jobs}"], kernel)
    run(["python", "waf", "install"], kernel)
    shutil.copyfile(ROOT / "ipv4.ini", libbsd / "buildset/az3166-ipv4.ini")
    shutil.copyfile(ROOT / "serial.ini", libbsd / "buildset/az3166-serial.ini")
    run(["python", "waf", "configure", f"--prefix={prefix}",
         f"--rtems-tools={prefix}", "--rtems-bsps=arm/stm32f4",
         f"--buildset=buildset/az3166-{args.network}.ini", "--optimization=s"], libbsd)
    run(["python", "waf", f"-j{args.jobs}"], libbsd)
    run(["python", "waf", "install"], libbsd)

    libraries = list((prefix / "arm-rtems6/stm32f4").rglob("libbsd.a"))
    if len(libraries) != 1:
        raise ValueError(f"Expected exactly one installed LibBSD archive, found {libraries}")
    bsp = prefix / "arm-rtems6/stm32f4"
    output = work / ("diagnostic" if args.diagnostic else "image")
    output.mkdir(exist_ok=True)
    linker = output / "linkcmds.az3166"
    script = (ROOT / "linkcmds.az3166").read_text()
    if args.diagnostic:
        script = script.replace("LENGTH = 0x3fe00", "LENGTH = 0x1000000")
        script = script.replace("LENGTH = 0xb4000", "LENGTH = 0x1000000")
    linker.write_text(script)
    compiler = prefix / "bin/arm-rtems6-gcc"
    executable = output / "rtems-libbsd.elf"
    run([str(compiler), "-mcpu=cortex-m4", "-mthumb", "-mfloat-abi=soft",
         "-Os", "-g", "-Wall", "-Wextra", "-ffunction-sections", "-fdata-sections",
         f"-DAZ3166_WITH_IPV4={int(args.network == 'ipv4')}",
         f"-B{bsp}/lib/", "-qrtems", "-qnolinkcmds",
         f"-I{bsp}/lib/include", f"-L{libraries[0].parent}",
         "-T", str(linker), str(ROOT / "board.c"), str(ROOT / "init.c"),
         "-Wl,--gc-sections", f"-Wl,-Map={output / 'rtems-libbsd.map'}",
         "-Wl,--start-group", "-lbsd", "-lm", "-lz", "-Wl,--end-group",
         "-o", str(executable)], output)
    sections = subprocess.check_output(
        [str(prefix / "bin/arm-rtems6-size"), "-A", "-d", str(executable)],
        text=True,
    )
    (output / "sections.txt").write_text(sections)
    manifest = {
        "sources": pins,
        "diagnostic": args.diagnostic,
        "network": args.network,
        "umaBucketCache": args.network != "serial",
        "umaPerZoneSysctls": args.network != "serial",
        "devctlQueue": args.network != "serial",
        "shellNameCacheEntries": 2 if args.network == "serial" else 64,
        "shellHistoryLines": 4 if args.network == "serial" else 32,
        "sourceOverlays": {name: hashlib.sha256(data).hexdigest()
                           for name, data in overlays.items()},
        "wifi_driver_available": False,
        "hardware_tested": False,
        "compiler": subprocess.check_output(
            [str(compiler), "--version"], text=True).splitlines()[0],
        "sections": sections,
    }
    symbols = subprocess.check_output(
        [str(prefix / "bin/arm-rtems6-nm"), "-g", str(executable)], text=True)
    stage = [line.split()[0] for line in symbols.splitlines()
             if line.split() and line.split()[-1] == "az3166_trial_stage"]
    if len(stage) != 1:
        raise ValueError("Missing or ambiguous serial-trial progress symbol")
    manifest["trialStageAddress"] = hex(int(stage[0], 16))
    if not args.diagnostic:
        binary = output / "rtems-libbsd.bin"
        run([str(prefix / "bin/arm-rtems6-objcopy"), "-O", "binary",
             str(executable), str(binary)], output)
        manifest["image"] = validate_image(binary.read_bytes())
    (output / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
