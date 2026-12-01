#!/usr/bin/env python3
"""Build the isolated experiment; never connect to or program hardware."""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import stat
import struct
import subprocess
import tarfile
import urllib.request
import zipfile


ROOT = Path(__file__).resolve().parent
NVRAM_SHA256 = "0a0a81e68900a845658d785929172dd1df4ea136cd63ceb4881c81b6c698eddb"


def replace_once(data, old, new):
    if data.count(old) != 1:
        raise ValueError("Compatibility pattern is absent or ambiguous")
    return data.replace(old, new, 1)


def platform_declarations(source):
    path = source / "src/dbutil.c"
    old = b'#include "atomicio.h"\n\n#define MAX_FMT 100'
    new = (b'#include "atomicio.h"\n\n#ifdef DROPBEAR_NUTTX\n'
           b'int execv(const char *path, char * const argv[]);\n#endif\n\n'
           b'#define MAX_FMT 100')
    path.write_bytes(replace_once(path.read_bytes(), old, new))
    path = source / "src/signkey.h"
    prototype = (b"char * sign_key_fingerprint(const unsigned char* keyblob, "
                 b"unsigned int keybloblen);")
    path.write_bytes(replace_once(path.read_bytes(), prototype + b"\n#endif",
                                  b"#endif\n" + prototype))


def unused_cipher_parameters(source):
    path = source / "src/common-algo.c"
    data = replace_once(
        path.read_bytes(),
        b"unsigned long len, void* UNUSED(cipher_state)) {",
        b"unsigned long len, void* cipher_state) {\n\tUNUSED(cipher_state);\n",
    )
    old = (b"static int void_start(int UNUSED(cipher), const unsigned char* UNUSED(IV), \n"
           b"\t\t\tconst unsigned char* UNUSED(key), \n"
           b"\t\t\tint UNUSED(keylen), int UNUSED(num_rounds), void* UNUSED(cipher_state)) {")
    new = (b"static int void_start(int cipher, const unsigned char* IV,\n"
           b"\t\t\tconst unsigned char* key,\n"
           b"\t\t\tint keylen, int num_rounds, void* cipher_state) {\n"
           b"\tUNUSED(cipher);\n\tUNUSED(IV);\n\tUNUSED(key);\n"
           b"\tUNUSED(keylen);\n\tUNUSED(num_rounds);\n\tUNUSED(cipher_state);\n")
    path.write_bytes(replace_once(data, old, new))


def prepare_dropbear(work, pin):
    parent = work / "apps/netutils/dropbear"
    archive = parent / f"{pin['commit']}.zip"
    if not archive.exists():
        cached = work / "dropbear-source.zip"
        if cached.exists():
            shutil.copyfile(cached, archive)
        else:
            url = f"https://github.com/mkj/dropbear/archive/{pin['commit']}.zip"
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(8 * 1024 * 1024 + 1)
            if len(data) > 8 * 1024 * 1024:
                raise ValueError("Oversized SSH source download")
            archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin["archive_sha256"]:
        raise ValueError("SSH source archive checksum mismatch")
    source = parent / "dropbear"
    marker = source / ".az3166-prepared.json"
    patches = sorted((parent / "patch").glob("*.patch"))
    patch_hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in patches}
    if source.exists():
        if not marker.exists():
            raise ValueError("Unverified SSH source directory; use a fresh workspace")
        saved = json.loads(marker.read_text())
        if (saved["archive"] != pin["archive_sha256"] or
                saved["patches"] != patch_hashes or saved.get("overlays") != 2):
            raise ValueError("SSH prepared-source identity changed")
        for name, digest in saved["files"].items():
            if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"SSH source changed: {name}")
    else:
        with zipfile.ZipFile(archive) as package:
            members = package.infolist()
            if len(members) > 5000 or sum(p.file_size for p in members) > 64 * 1024 * 1024:
                raise ValueError("Oversized SSH source archive")
            prefix = f"dropbear-{pin['commit']}/"
            for item in members:
                if not item.filename.startswith(prefix):
                    raise ValueError("Unexpected SSH archive root")
                relative = Path(item.filename[len(prefix):])
                mode = item.external_attr >> 16
                if relative.is_absolute() or ".." in relative.parts or stat.S_ISLNK(mode):
                    raise ValueError("Unsafe SSH source archive member")
            source.mkdir()
            for item in members:
                relative = Path(item.filename[len(prefix):])
                path = source / relative
                if item.is_dir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    path.write_bytes(package.read(item))
                    path.chmod(0o755 if (item.external_attr >> 16) & 0o111 else 0o644)
        for patch in patches:
            if patch.name == "0001-guard-platform-declarations.patch":
                # The released hunk context does not apply with zero fuzz.
                platform_declarations(source)
                continue
            if patch.name == "0004-use-nuttx-unused-macro.patch":
                unused_cipher_parameters(source)
                data = patch.read_bytes()
                before, separator, remaining = data.partition(b"--- a/src/common-algo.c\n")
                discarded, following, after = remaining.partition(b"--- a/src/common-channel.c\n")
                if not separator or not following:
                    raise ValueError("SSH unused-parameter patch structure changed")
                patch = parent / ".az3166-unused.patch"
                patch.write_bytes(before + following + after)
            command = ["patch", "--batch", "--forward", "-l", "-F", "0",
                       "-p1", "-i", str(patch)]
            subprocess.run(command + ["--dry-run"], cwd=source, check=True)
            subprocess.run(command, cwd=source, check=True)
        with (source / "src/default_options.h").open("rb") as original:
            with (source / "src/default_options_guard.h").open("wb") as output:
                subprocess.run(["sh", str(source / "src/ifndef_wrapper.sh")],
                               stdin=original, stdout=output, cwd=source, check=True)
        saved = {"archive": pin["archive_sha256"], "patches": patch_hashes, "overlays": 2,
                 "files": {str(p.relative_to(source)): hashlib.sha256(p.read_bytes()).hexdigest()
                           for p in source.rglob("*") if p.is_file()}}
        marker.write_text(json.dumps(saved, indent=2) + "\n")
    source.touch()


def toybox_overlays(source):
    path = source / "toybox_entry.c"
    data = replace_once(path.read_bytes(), b'#include "toys.h"\n',
                        b'#include "toys.h"\n#include "az3166_runtime.h"\n')
    data = replace_once(data, b"int main(int argc, FAR char *argv[])",
                        b"static int run_task(int argc, char *argv[])")
    data = replace_once(
        data,
        b"      toys.argv = argv;\n      toys.optc = argc;\n"
        b"      toybox_dispatcher();\n      return toys.exitval;",
        b"      if (argc - 1 > MAX_LINE_ARGS)\n"
        b'        { fprintf(stderr, "toybox: too many arguments\\n"); return 1; }\n'
        b"      return dispatch(argc - 1, argv + 1);",
    )
    data = replace_once(
        data, b"  exitval = toys.exitval;\n",
        b"  exitval = toys.exitval;\n"
        b"  free(az3166_toybox_optargs);\n  az3166_toybox_optargs = NULL;\n",
    )
    data = replace_once(
        data, b"  if (argc == 0) return 0;\n",
        b"  if (argc <= 0) return argc == 0 ? 0 : 1;\n",
    )
    data = replace_once(
        data, b"  argv[argc] = NULL;\n",
        b'  if (tok) { fprintf(stderr, "toybox: too many arguments\\n"); return -1; }\n'
        b"  argv[argc] = NULL;\n",
    )
    data = replace_once(
        data, b'      line[strcspn(line, "\\r\\n")] = \'\\0\';',
        b'      if (!strchr(line, \'\\n\') && !feof(stdin))\n'
        b"        {\n          int ch;\n"
        b"          while ((ch = getchar()) != '\\n' && ch != EOF) { }\n"
        b'          fprintf(stderr, "toybox: line too long\\n");\n'
        b"          continue;\n        }\n"
        b'      line[strcspn(line, "\\r\\n")] = \'\\0\';',
    )
    data = replace_once(data, b'      printf("toybox> ");',
                        b'      fflush(stderr);\n      printf("toybox> ");')
    path.write_bytes(data)
    shutil.copyfile(ROOT / "toybox/runtime.h", source / "az3166_runtime.h")
    path = source / "lib/args.c"
    path.write_bytes(replace_once(
        path.read_bytes(), b"  toys.optargs = xzalloc(sizeof(char *)*saveflags);",
        b"  extern void *az3166_toybox_optargs;\n"
        b"  toys.optargs = az3166_toybox_optargs = xzalloc(sizeof(char *)*saveflags);",
    ))
    path = source / "main.c"
    data = replace_once(
        path.read_bytes(), b"    char *buf = 0;\n    int btype = _IOFBF;\n",
        b"",
    )
    path.write_bytes(replace_once(
        data,
        b"    if (which->flags & TOYFLAG_LINEBUF) btype = _IOLBF;\n"
        b"    else if (which->flags & TOYFLAG_NOBUF) btype = _IONBF;\n"
        b"    else buf = xmalloc(4096);\n    setvbuf(stdout, buf, btype, buf ? 4096 : 0);",
        b"    if (setvbuf(stdout, NULL, _IONBF, 0))\n"
        b'      perror_exit("setvbuf");',
    ))
    path = source / "toys/posix/ls.c"
    data = replace_once(
        path.read_bytes(),
        b"      listfiles(open(dt->name, O_RDONLY|O_DIRECTORY), TT.singledir = dt);\n",
        b"      listfiles(open(dt->name, O_RDONLY|O_DIRECTORY), TT.singledir = dt);\n"
        b"      if (CFG_TOYBOX_FREE) free(dt);\n",
    )
    path.write_bytes(replace_once(
        data, b"    if (toys.optflags == (FLAG_1|FLAG_f)) return;",
        b"    if (toys.optflags == (FLAG_1|FLAG_f)) {\n"
        b"      if (CFG_TOYBOX_FREE) llist_traverse(indir->child, free);\n"
        b"      indir->child = NULL;\n      return;\n    }",
    ))


def prepare_toybox(work, pin):
    parent = work / "apps/system/toybox"
    archive = parent / f"{pin['version']}.tar.gz"
    if not archive.exists():
        cached = work / "toybox-source.tar.gz"
        if cached.exists():
            shutil.copyfile(cached, archive)
        else:
            url = f"https://codeload.github.com/landley/toybox/tar.gz/{pin['commit']}"
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(8 * 1024 * 1024 + 1)
            if len(data) > 8 * 1024 * 1024:
                raise ValueError("Oversized Toybox source archive")
            archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin["archive_sha256"]:
        raise ValueError("Toybox source archive checksum mismatch")
    source = parent / "toybox"
    marker = source / ".az3166-prepared.json"
    patches = sorted((parent / "patch").glob("*.patch"))
    patch_hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in patches}
    runtime_hash = hashlib.sha256((ROOT / "toybox/runtime.h").read_bytes()).hexdigest()
    if source.exists():
        if not marker.exists():
            raise ValueError("Unverified Toybox source directory; use a fresh workspace")
        saved = json.loads(marker.read_text())
        if (saved["archive"] != pin["archive_sha256"] or
                saved["patches"] != patch_hashes or saved.get("overlays") != 4 or
                saved.get("runtime_sha256") != runtime_hash):
            raise ValueError("Toybox prepared-source identity changed")
        for name, digest in saved["files"].items():
            if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"Toybox source changed: {name}")
    else:
        with tarfile.open(archive, "r:gz") as package:
            members = package.getmembers()
            if len(members) > 5000 or sum(p.size for p in members) > 64 * 1024 * 1024:
                raise ValueError("Oversized Toybox source tree")
            prefix = f"toybox-{pin['commit']}"
            expanded = 0
            for item in members:
                name = Path(item.name)
                if (name.is_absolute() or ".." in name.parts or
                        not name.parts or name.parts[0] != prefix or
                        not (item.isdir() or item.isfile() or item.issym())):
                    raise ValueError("Unsafe Toybox source archive member")
                if item.issym():
                    if Path(item.linkname).name != item.linkname or item.linkname in ("", ".", ".."):
                        raise ValueError("Unsafe Toybox source link")
                    target = package.getmember(str(name.parent / item.linkname))
                    if not target.isfile():
                        raise ValueError("Toybox source link must name a regular sibling")
                    expanded += target.size
                else:
                    expanded += item.size
            if expanded > 64 * 1024 * 1024:
                raise ValueError("Oversized expanded Toybox source tree")
            source.mkdir()
            for item in members:
                relative = Path(*Path(item.name).parts[1:])
                path = source / relative
                if item.isdir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with package.extractfile(item) as stream:
                        path.write_bytes(stream.read())
                    path.chmod(0o755 if item.mode & 0o111 else 0o644)
        for patch in patches:
            if patch.name == "0014-make.sh-drop-toys-pending-banner.patch":
                path = source / "scripts/make.sh"
                block = (b'if [ "${TOYFILES/pending//}" != "$TOYFILES" ]\n'
                         b'then\n  echo -e "\\n\\033[1;31mwarning: using unfinished code '
                         b'from toys/pending\\033[0m"\nfi\n\n')
                path.write_bytes(replace_once(path.read_bytes(), block, b""))
                continue
            command = ["patch", "--batch", "--forward", "-F", "0", "-p1",
                       "-i", str(patch)]
            subprocess.run(command + ["--dry-run"], cwd=source, check=True)
            subprocess.run(command, cwd=source, check=True)
        toybox_overlays(source)
        saved = {"archive": pin["archive_sha256"], "patches": patch_hashes, "overlays": 4,
                 "runtime_sha256": runtime_hash,
                 "files": {str(p.relative_to(source)): hashlib.sha256(p.read_bytes()).hexdigest()
                           for p in source.rglob("*") if p.is_file()}}
        marker.write_text(json.dumps(saved, indent=2) + "\n")
    source.touch()


def prepare_littlefs(work, pin):
    parent = work / "nuttx/fs/littlefs"
    archive = parent / f"{pin['version']}.tar.gz"
    if not archive.exists():
        cached = work / "littlefs-source.tar.gz"
        if cached.exists():
            shutil.copyfile(cached, archive)
        else:
            url = f"https://codeload.github.com/littlefs-project/littlefs/tar.gz/{pin['commit']}"
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(8 * 1024 * 1024 + 1)
            if len(data) > 8 * 1024 * 1024:
                raise ValueError("Oversized LittleFS archive")
            archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin["archive_sha256"]:
        raise ValueError("LittleFS archive checksum mismatch")
    source = parent / "littlefs"
    marker = source / ".az3166-prepared.json"
    patches = [parent / name for name in
               ("lfs_util.patch", "lfs_getpath.patch", "lfs_getsetattr.patch")]
    hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in patches}
    if source.exists():
        if not marker.exists():
            raise ValueError("Unverified LittleFS source; use a fresh workspace")
        saved = json.loads(marker.read_text())
        if saved["archive"] != pin["archive_sha256"] or saved["patches"] != hashes:
            raise ValueError("LittleFS prepared-source identity changed")
        for name, digest in saved["files"].items():
            if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"LittleFS source changed: {name}")
    else:
        with tarfile.open(archive, "r:gz") as package:
            members = package.getmembers()
            if len(members) > 1000 or sum(p.size for p in members) > 16 * 1024 * 1024:
                raise ValueError("Oversized LittleFS source tree")
            prefix = f"littlefs-{pin['commit']}"
            for item in members:
                parts = Path(item.name).parts
                if (not parts or parts[0] != prefix or
                        Path(item.name).is_absolute() or ".." in parts or
                        not (item.isfile() or item.isdir())):
                    raise ValueError("Unsafe LittleFS archive member")
            source.mkdir()
            for item in members:
                relative = Path(*Path(item.name).parts[1:])
                path = source / relative
                if item.isdir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with package.extractfile(item) as stream:
                        path.write_bytes(stream.read())
                    path.chmod(0o755 if item.mode & 0o111 else 0o644)
        for patch in patches:
            subprocess.run(["git", "apply", "--check", str(patch)],
                           cwd=parent.parent, check=True)
            subprocess.run(["git", "apply", str(patch)],
                           cwd=parent.parent, check=True)
        saved = {"archive": pin["archive_sha256"], "patches": hashes,
                 "files": {str(p.relative_to(source)):
                           hashlib.sha256(p.read_bytes()).hexdigest()
                           for p in source.rglob("*") if p.is_file()}}
        marker.write_text(json.dumps(saved, indent=2) + "\n")
    (parent / ".littlefsunpack").touch()


def prepare_mqttc(work, pin):
    parent = work / "apps/netutils/mqttc"
    archive = parent / f"{pin['version']}.tar.gz"
    if not archive.exists():
        cached = work / "mqttc-source.tar.gz"
        if cached.exists():
            shutil.copyfile(cached, archive)
        else:
            url = f"https://codeload.github.com/LiamBindle/MQTT-C/tar.gz/refs/tags/{pin['version']}"
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(4 * 1024 * 1024 + 1)
            if len(data) > 4 * 1024 * 1024:
                raise ValueError("Oversized MQTT-C archive")
            archive.write_bytes(data)
    if hashlib.sha256(archive.read_bytes()).hexdigest() != pin["archive_sha256"]:
        raise ValueError("MQTT-C archive checksum mismatch")
    source = parent / "MQTT-C"
    marker = source / ".az3166-prepared.json"
    patches = [parent / "0001_add_connection_status.patch",
               ROOT / "patches/mqttc/0002-bounded-send-monotonic-time.patch"]
    hashes = {p.name: hashlib.sha256(p.read_bytes()).hexdigest() for p in patches}
    if source.exists():
        if not marker.exists():
            raise ValueError("Unverified MQTT-C source; use a fresh workspace")
        saved = json.loads(marker.read_text())
        if saved["archive"] != pin["archive_sha256"] or saved["patches"] != hashes:
            raise ValueError("MQTT-C prepared-source identity changed")
        for name, digest in saved["files"].items():
            if hashlib.sha256((source / name).read_bytes()).hexdigest() != digest:
                raise ValueError(f"MQTT-C source changed: {name}")
    else:
        with tarfile.open(archive, "r:gz") as package:
            members = package.getmembers()
            if len(members) > 500 or sum(p.size for p in members) > 8 * 1024 * 1024:
                raise ValueError("Oversized MQTT-C source tree")
            prefix = f"MQTT-C-{pin['version']}"
            for item in members:
                parts = Path(item.name).parts
                if (not parts or parts[0] != prefix or
                        Path(item.name).is_absolute() or ".." in parts or
                        not (item.isfile() or item.isdir())):
                    raise ValueError("Unsafe MQTT-C archive member")
            source.mkdir()
            for item in members:
                path = source / Path(*Path(item.name).parts[1:])
                if item.isdir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with package.extractfile(item) as stream:
                        path.write_bytes(stream.read())
                    path.chmod(0o644)
        for patch in patches:
            command = ["git", "apply", "-p1", "--directory=netutils/mqttc/MQTT-C",
                       str(patch)]
            subprocess.run(command[:2] + ["--check"] + command[2:],
                           cwd=work / "apps", check=True)
            subprocess.run(command, cwd=work / "apps", check=True)
        saved = {"archive": pin["archive_sha256"], "patches": hashes,
                 "files": {str(p.relative_to(source)):
                           hashlib.sha256(p.read_bytes()).hexdigest()
                           for p in source.rglob("*")
                           if p.is_file() and p != marker}}
        marker.write_text(json.dumps(saved, indent=2) + "\n")
    # Newer than the tarball: the upstream Makefile must not re-extract.
    source.touch()


def prepare(work, sdk, webpanel=False):
    pins = json.loads((ROOT / "sources.json").read_text())
    for name in ("nuttx", "apps"):
        actual = subprocess.check_output(
            ["git", "-C", str(work / name), "rev-parse", "HEAD"], text=True
        ).strip()
        if actual != pins[name]["commit"]:
            raise ValueError(f"{name}: source commit differs from sources.json")
    from webpanel_build import restore, restore_radio
    restore(work / "apps")
    restore_radio(work / "nuttx")

    patches = sorted((ROOT / "patches").glob("*.patch"))
    kernel = work / "nuttx"
    for patch in patches:
        reverse = subprocess.run(
            ["git", "apply", "--reverse", "--check", str(patch)], cwd=kernel,
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        if reverse.returncode != 0:
            subprocess.run(["git", "apply", "--check", str(patch)], cwd=kernel, check=True)
            subprocess.run(["git", "apply", str(patch)], cwd=kernel, check=True)
    app_patches = sorted((ROOT / "patches/apps").glob("*.patch"))
    for patch in app_patches:
        reverse = subprocess.run(
            ["git", "apply", "--reverse", "--check", str(patch)], cwd=work / "apps",
            stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        if reverse.returncode != 0:
            subprocess.run(["git", "apply", "--check", str(patch)],
                           cwd=work / "apps", check=True)
            subprocess.run(["git", "apply", str(patch)], cwd=work / "apps", check=True)
    shutil.copyfile(ROOT / "readline/az3166_paths.h",
                    work / "apps/system/readline/az3166_paths.h")
    expected = ("1\t1\tarch/arm/include/stm32f4/chip.h\n"
                "1\t0\tarch/arm/src/stm32f4/Kconfig\n"
                "3\t0\tarch/arm/src/stm32f4/hardware/stm32f40xxx_rcc.h\n"
                "12\t0\tdrivers/wireless/ieee80211/bcm43xxx/Kconfig\n"
                "42\t0\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_driver.c\n"
                "1\t1\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_interface.h\n"
                "1\t0\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_netdev.c\n"
                "137\t4\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_sdio.c\n"
                "21\t0\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_sdio.h\n"
                "39\t1\tdrivers/wireless/ieee80211/bcm43xxx/bcmf_sdpcm.c\n"
                "3\t0\tfs/tmpfs/fs_tmpfs.c")
    for name in ("nuttx", "apps"):
        diff = subprocess.check_output(
            ["git", "diff", "HEAD", "--numstat"], cwd=work / name, text=True
        ).strip()
        if diff != (expected if name == "nuttx" else
                    "1\t0\tnetutils/dropbear/Makefile\n"
                    "14\t1\tnetutils/dropbear/port/localoptions.h\n"
                    "1\t1\tnetutils/dropbear/port/nuttx_auth.c\n"
                    "8\t1\tnetutils/telnetc/telnetc.c\n"
                    "15\t0\tnshlib/nsh_script.c\n"
                    "7\t0\tsystem/readline/readline_common.c\n"
                    "8\t0\tsystem/readline/readline_fd.c\n"
                    "1\t0\tsystem/toybox/Makefile"):
            raise ValueError(f"{name}: unexpected tracked source changes")
    pins["patches"] = [{"name": patch.name,
                       "sha256": hashlib.sha256(patch.read_bytes()).hexdigest()}
                      for patch in patches + app_patches]

    header = sdk / "system/az3166-driver/TARGET_AZ3166/wifi_nvram_image.h"
    raw = header.read_bytes()
    if hashlib.sha256(raw).hexdigest() != NVRAM_SHA256:
        raise ValueError("Unexpected module NVRAM input; do not substitute another board's RF settings")
    text = raw.decode().replace("\r\n", "\n")
    nvram = re.search(r"static const char wifi_nvram_image\[\]\s*=\s*(.*?);", text, re.S)
    mac = re.search(r'^#define NVRAM_GENERATED_MAC_ADDRESS\s+(".*")$', text, re.M)
    if nvram is None or mac is None:
        raise ValueError("Module NVRAM format changed")

    board = work / "board"
    shutil.copytree(ROOT / "board", board, dirs_exist_ok=True)
    application = work / "apps/az3166"
    shutil.copytree(ROOT / "apps", application, dirs_exist_ok=True)
    prepare_dropbear(work, pins["dropbear"])
    prepare_toybox(work, pins["toybox"])
    prepare_littlefs(work, pins["littlefs"])
    prepare_mqttc(work, pins["mqttc"])
    source = (work / "nuttx/boards/arm/stm32f2/photon/src/stm32_wlan_firmware.c").read_text()
    firmware = source[source.index('const uint8_t\nlocate_data(".wlan_firmware_image")'):]
    generated = (
        source[:source.index("/* BCM43362 NVRAM")]
        + text[:text.index("#ifndef INCLUDED_NVRAM_IMAGE_H_")]
        + "/* Generated in the build workspace; never contains Wi-Fi credentials. */\n"
        "#include <nuttx/config.h>\n#include <nuttx/compiler.h>\n#include <stdint.h>\n"
        f"#define NVRAM_GENERATED_MAC_ADDRESS {mac[1]}\n"
        f"const char aligned_data(16) bcm43362_nvram_image[] = {nvram[1]};\n"
        "const unsigned int bcm43362_nvram_image_len = sizeof(bcm43362_nvram_image);\n"
        + firmware
    )
    (board / "src/firmware.c").write_text(generated)
    if webpanel:
        from webpanel_build import prepare as prepare_webpanel
        pins["webpanel"] = prepare_webpanel(work, pins["libwebsockets"])
    return pins


def validate_image(image):
    if not 512 <= len(image) <= 0xB4000:
        raise ValueError("Image overlaps vendor boot/settings or has invalid size")
    sp, pc = struct.unpack_from("<II", image)
    if not 0x20000200 < sp <= 0x20040000 or sp % 8:
        raise ValueError("Invalid initial stack")
    if not pc & 1 or not 0x0800C000 <= (pc & ~1) < 0x0800C000 + len(image):
        raise ValueError("Reset vector is outside this application")
    return {"bytes": len(image), "sha256": hashlib.sha256(image).hexdigest(),
            "address": "0x0800C000", "stack": hex(sp), "reset": hex(pc)}


def validate_sections(table, image):
    sections = {}
    ram_end = 0x20000200
    pattern = re.compile(
        r"^\s*\[\s*\d+\]\s+(\S+)\s+(\S+)\s+([0-9a-fA-F]+)\s+"
        r"[0-9a-fA-F]+\s+([0-9a-fA-F]+)\s+[0-9a-fA-F]+\s+(\S+)"
    )
    for line in table.splitlines():
        match = pattern.match(line)
        if match is None or "A" not in match[5]:
            continue
        name, kind, address, size, flags = match.groups()
        address, size = int(address, 16), int(size, 16)
        if size == 0:
            continue
        end = address + size
        if 0x0800C000 <= address < end <= 0x080C0000:
            if "W" in flags or end > 0x0800C000 + image["bytes"]:
                raise ValueError(f"Invalid flash section: {name}")
        elif 0x20000200 <= address < end <= 0x20040000:
            ram_end = max(ram_end, end)
        else:
            raise ValueError(f"Allocated section overlaps preserved/unmapped memory: {name}")
        sections[name] = {"type": kind, "address": hex(address),
                          "bytes": size, "flags": flags}

    if not {".text", ".data", ".bss"}.issubset(sections):
        raise ValueError("Missing required ELF memory sections")
    if (int(sections[".text"]["address"], 16) != int(image["address"], 16) or
            sections[".data"]["address"] != "0x20000200" or
            sections[".bss"]["type"] != "NOBITS"):
        raise ValueError("Unexpected ELF application layout")
    stack = int(image["stack"], 16)
    if not ram_end <= stack < 0x20040000:
        raise ValueError("Initial stack overlaps static RAM or leaves no heap")
    return {
        "sections": sections,
        "static_ram_extent_bytes": ram_end - 0x20000200,
        "initial_stack_reservation_bytes": stack - ram_end,
        "heap_bytes_before_runtime_allocations": 0x20040000 - stack,
        "flash_remaining_bytes": 0xB4000 - image["bytes"],
        "runtime_qualified": False,
    }


def configuration_missing(requested, resolved):
    missing = set()
    for line in requested:
        if line.startswith("# "):
            name = line.split()[1]
            if f"{name}=y" in resolved or f"{name}=m" in resolved:
                missing.add(line)
        elif line not in resolved:
            missing.add(line)
    return missing


def merge_configuration(base, override):
    def name(line):
        match = re.match(r"(?:# )?(CONFIG_\w+)(?:=| is not set)", line)
        return match[1] if match else None
    replaced = {name(line) for line in override.splitlines()} - {None}
    return "\n".join(line for line in base.splitlines()
                     if name(line) not in replaced) + "\n" + override


def configure_toybox(config, commands):
    options = set(re.findall(r"^config (SYSTEM_TOYBOX_CMD_\w+)$",
                             commands.read_text(), re.M))
    selected = set(re.findall(r"^CONFIG_(SYSTEM_TOYBOX_CMD_\w+)=y$",
                              config.read_text(), re.M))
    if not selected or not selected <= options:
        raise ValueError("Invalid or empty Toybox applet selection")
    with config.open("a") as output:
        for option in sorted(options - selected):
            output.write(f"# CONFIG_{option} is not set\n")
    return selected


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--workspace", type=Path, required=True)
    parser.add_argument("--sdk-root", type=Path, required=True)
    parser.add_argument("--jobs", type=int, default=4)
    parser.add_argument("--webpanel", action="store_true",
                        help="Build the opt-in upstream WebPanel profile")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    work = args.workspace.resolve()
    (work / "build-manifest.json").unlink(missing_ok=True)
    pins = prepare(work, args.sdk_root.resolve(), webpanel=args.webpanel)
    nuttx = work / "nuttx"
    if not (nuttx / ".config").exists():
        subprocess.run(["./tools/configure.sh", "-l", str(work / "board/configs/wifi")],
                       cwd=nuttx, check=True)
    elif 'CONFIG_ARCH_BOARD_CUSTOM_NAME="az3166-wifi-experiment"' not in (nuttx / ".config").read_text():
        raise ValueError("Workspace is configured for another board; use a separate checkout")
    generated_kconfig = work / "apps/Kconfig"
    if subprocess.check_output(["git", "ls-files", "Kconfig"], cwd=work / "apps"):
        raise ValueError("Expected an untracked generated apps Kconfig")
    generated_kconfig.unlink(missing_ok=True)
    subprocess.run(["make", f"TOPDIR={nuttx}", "preconfig"],
                   cwd=work / "apps", check=True)
    shutil.copyfile(work / "board/configs/wifi/defconfig", nuttx / ".config")
    profile = (work / "board/configs/wifi/defconfig").read_text()
    if args.webpanel:
        profile = merge_configuration(profile, (ROOT / "webpanel/defconfig").read_text())
        (nuttx / ".config").write_text(profile)
    selected = configure_toybox(nuttx / ".config",
                                work / "apps/system/toybox/Kconfig.commands")
    subprocess.run(["make", "olddefconfig"], cwd=nuttx, check=True)
    requested = set(re.findall(
        r"^(?:CONFIG_\w+=.+|# CONFIG_\w+ is not set)$",
        profile, re.M,
    ))
    resolved = set((nuttx / ".config").read_text().splitlines())
    missing = configuration_missing(requested, resolved)
    if missing:
        raise ValueError(
            f"Requested configuration was not retained: {sorted(missing)}"
        )
    # Configuration/LTO changes and generated headers must not reuse stale objects.
    subprocess.run(["make", "clean"], cwd=nuttx, check=True)
    subprocess.run(["make", f"-j{args.jobs}"], cwd=nuttx, check=True)
    toybox_config = work / "apps/system/toybox/toybox/.config"
    enabled = set(re.findall(r"^CONFIG_(\w+)=y$", toybox_config.read_text(), re.M))
    available = set(re.findall(
        r"^config SYSTEM_TOYBOX_CMD_(\w+)$",
        (work / "apps/system/toybox/Kconfig.commands").read_text(), re.M,
    ))
    applets = {item.removeprefix("SYSTEM_TOYBOX_CMD_") for item in selected}
    if enabled & available != applets or "TOYBOX_FREE" not in enabled:
        raise ValueError("Generated Toybox applet selection or cleanup mode changed")
    manifest = {"sources": pins, "image": validate_image((nuttx / "nuttx.bin").read_bytes()),
                "compiler": subprocess.check_output(["arm-none-eabi-gcc", "--version"],
                                                    text=True).splitlines()[0]}
    table = subprocess.check_output(
        ["arm-none-eabi-readelf", "-SW", str(nuttx / "nuttx")], text=True,
    )
    manifest["memory"] = validate_sections(table, manifest["image"])
    manifest["toybox"] = {"applets": sorted(name.lower() for name in applets),
                          "configuration_sha256": hashlib.sha256(
                              toybox_config.read_bytes()).hexdigest()}
    manifest["elf_sha256"] = hashlib.sha256((nuttx / "nuttx").read_bytes()).hexdigest()
    inputs = [ROOT / name for name in ("build.py", "webpanel_build.py", "sources.json", "Dockerfile")]
    for directory in ("board", "apps", "patches", "readline", "toybox", "webpanel"):
        inputs.extend(p for p in (ROOT / directory).rglob("*") if p.is_file())
    manifest["input_sha256"] = {
        str(p.relative_to(ROOT)): hashlib.sha256(p.read_bytes()).hexdigest()
        for p in sorted(inputs)
    }
    manifest["generated_radio_source_sha256"] = hashlib.sha256(
        (work / "board/src/firmware.c").read_bytes()).hexdigest()
    manifest["prepared_ssh_source_sha256"] = hashlib.sha256(
        (work / "apps/netutils/dropbear/dropbear/.az3166-prepared.json").read_bytes()
    ).hexdigest()
    manifest["prepared_toybox_source_sha256"] = hashlib.sha256(
        (work / "apps/system/toybox/toybox/.az3166-prepared.json").read_bytes()
    ).hexdigest()
    manifest["prepared_littlefs_source_sha256"] = hashlib.sha256(
        (work / "nuttx/fs/littlefs/littlefs/.az3166-prepared.json").read_bytes()
    ).hexdigest()
    manifest["prepared_mqttc_source_sha256"] = hashlib.sha256(
        (work / "apps/netutils/mqttc/MQTT-C/.az3166-prepared.json").read_bytes()
    ).hexdigest()
    manifest["configuration"] = {
        "sha256": hashlib.sha256((nuttx / ".config").read_bytes()).hexdigest(),
        "requested": sorted(requested),
        "stack_settings": sorted(line for line in resolved
                                 if re.match(r"CONFIG_\w*STACKSIZE=\d+$", line)),
    }
    (work / "build-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest, indent=2))


if __name__ == "__main__":
    main()
