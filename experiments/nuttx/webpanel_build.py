"""Pinned upstream WebPanel preparation; no device access or firmware flashing."""
import hashlib
import gzip
import json
import re
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import urllib.request

ROOT = Path(__file__).resolve().parent
BASE_TARGETS = {
    "examples/webpanel/Makefile",
    "examples/webpanel/webpanel_main.c",
    "netutils/libwebsockets/lws_config.h",
    "netutils/libwebsockets/Makefile",
}
TARGETS = BASE_TARGETS | {
    "examples/webpanel/ws_terminal.c",
    "examples/webpanel/cgi_files.c",
    "examples/webpanel/cgi_upload.c",
    "examples/webpanel/cgi_sysinfo.c",
    "netutils/thttpd/libhttpd.c",
    "netutils/thttpd/thttpd_cgi.c",
}
COMMON_GENERATED = {"examples/webpanel/wp_common.c", "examples/webpanel/wp_common.h"}
GENERATED = COMMON_GENERATED | {
    "examples/webpanel/wp_romfs.c", "examples/webpanel/wp_romfs.h",
    "examples/webpanel/cgi_sensors.c"}
# Earlier overlays also rewrote the upstream renew CGI; restore accepts them.
RENEW_TARGETS = TARGETS | {"examples/webpanel/cgi_renew.c"}
RADIO_TARGET = "drivers/wireless/ieee80211/bcm43xxx/bcmf_core.c"


def sha(data):
    return hashlib.sha256(data).hexdigest()


def restore(apps):
    marker = apps / ".az3166-webpanel-overlay.json"
    if not marker.exists():
        return
    saved = json.loads(marker.read_text())
    old_targets = BASE_TARGETS - {"netutils/libwebsockets/Makefile"}
    if (set(saved["files"]) not in (TARGETS, RENEW_TARGETS, BASE_TARGETS, old_targets) or
            set(saved.get("generated", {})) - GENERATED):
        raise ValueError("Unexpected WebPanel overlay target set")
    for name, digest in saved["files"].items():
        if sha((apps / name).read_bytes()) != digest:
            raise ValueError(f"WebPanel workspace changed: {name}")
    for name, digest in saved.get("generated", {}).items():
        if sha((apps / name).read_bytes()) != digest:
            raise ValueError(f"WebPanel generated source changed: {name}")
    for name in sorted(saved["files"]):
        original = subprocess.check_output(["git", "show", f"HEAD:{name}"], cwd=apps)
        (apps / name).write_bytes(original)
    for name in saved.get("generated", {}):
        (apps / name).unlink()
    marker.unlink()


def restore_radio(kernel):
    marker = kernel / ".az3166-radio-overlay.json"
    if not marker.exists():
        return
    saved = json.loads(marker.read_text())
    path = kernel / RADIO_TARGET
    if saved.get("file") != RADIO_TARGET or sha(path.read_bytes()) != saved.get("sha256"):
        raise ValueError("Radio loader overlay changed")
    path.write_bytes(subprocess.check_output(["git", "show", f"HEAD:{RADIO_TARGET}"],
                                            cwd=kernel))
    marker.unlink()


def prepare_radio_loader(kernel):
    path = kernel / RADIO_TARGET
    data = path.read_text()
    def replace(old, new):
        nonlocal data
        if data.count(old) != 1:
            raise ValueError("Pinned radio file-loader source changed")
        data = data.replace(old, new, 1)
    replace('#include "bcmf_core.h"', '#include "bcmf_core.h"\n'
            '#ifdef CONFIG_EXAMPLES_WEBPANEL\n'
            '#include <crypto/sha2.h>\n#include <arch/board/radio_firmware.h>\n'
            '#endif')
    replace("  /* Open the file in the detached state */",
            "#ifdef CONFIG_EXAMPLES_WEBPANEL\n"
            "  SHA2_CTX hash;\n  uint8_t digest[SHA256_DIGEST_LENGTH];\n"
            "  const uint8_t expected[] = AZ3166_RADIO_SHA256;\n"
            "  size_t verified = 0;\n"
            "  bool verify = strcmp(path, CONFIG_IEEE80211_BROADCOM_FWFILENAME) == 0;\n"
            "  if (verify) sha256init(&hash);\n#endif\n\n"
            "  /* Open the file in the detached state */")
    replace("  buf = kmm_malloc(BCMF_UPLOAD_TRANSFER_SIZE);",
            "  buf = kmm_memalign(16, BCMF_UPLOAD_TRANSFER_SIZE);")
    replace("      nread = file_read(&finfo, buf, BCMF_UPLOAD_TRANSFER_SIZE);",
            "      nread = 0;\n"
            "      while (nread < BCMF_UPLOAD_TRANSFER_SIZE)\n        {\n"
            "          ssize_t got = file_read(&finfo, buf + nread,\n"
            "                                  BCMF_UPLOAD_TRANSFER_SIZE - nread);\n"
            "          if (got < 0) { nread = got; break; }\n"
            "          if (got == 0) break;\n"
            "          nread += got;\n        }")
    replace('      wlinfo("Read %ld bytes\\n", (long)nread);',
            "#ifdef CONFIG_EXAMPLES_WEBPANEL\n"
            "      if (verify)\n        {\n"
            "          if ((nread & 3) != 0)\n"
            "            { ret = -EBADMSG; goto errout_with_buf; }\n"
            "          if ((size_t)nread > AZ3166_RADIO_BYTES - verified)\n"
            "            { ret = -EFBIG; goto errout_with_buf; }\n"
            "          sha256update(&hash, buf, nread);\n"
            "          verified += nread;\n        }\n#endif\n"
            '      wlinfo("Read %ld bytes\\n", (long)nread);')
    replace("  while (nread == BCMF_UPLOAD_TRANSFER_SIZE);\n\n  file_close(&finfo);",
            "  while (nread != 0);\n\n"
            "#ifdef CONFIG_EXAMPLES_WEBPANEL\n"
            "  if (verify)\n    {\n      sha256final(digest, &hash);\n"
            "      if (verified != AZ3166_RADIO_BYTES ||\n"
            "          memcmp(digest, expected, sizeof(digest)) != 0)\n"
            "        { ret = -EBADMSG; goto errout_with_buf; }\n    }\n#endif\n"
            "  ret = file_close(&finfo);\n"
            "  if (ret < 0) { kmm_free(buf); return ret; }")
    path.write_text(data)
    identity = {"file": RADIO_TARGET, "sha256": sha(path.read_bytes())}
    (kernel / ".az3166-radio-overlay.json").write_text(json.dumps(identity) + "\n")
    return identity


def prepare_library(work, pin):
    parent = work / "apps/netutils/libwebsockets"
    archive = parent / f"v{pin['version']}.tar.gz"
    if not archive.exists():
        cache = work / "libwebsockets-source.tar.gz"
        if cache.exists():
            shutil.copyfile(cache, archive)
        else:
            url = f"https://codeload.github.com/warmcat/libwebsockets/tar.gz/{pin['commit']}"
            with urllib.request.urlopen(url, timeout=60) as response:
                data = response.read(32 * 1024 * 1024 + 1)
            if len(data) > 32 * 1024 * 1024:
                raise ValueError("Oversized libwebsockets archive")
            archive.write_bytes(data)
    if archive.stat().st_size > 32 * 1024 * 1024 or sha(archive.read_bytes()) != pin["archive_sha256"]:
        raise ValueError("libwebsockets archive checksum/size mismatch")
    source = parent / "libwebsockets"
    marker = source / ".az3166-prepared.json"
    patch = parent / "libwebsockets.patch"
    identity = {"archive": pin["archive_sha256"], "patch": sha(patch.read_bytes())}
    if source.exists():
        if not marker.exists():
            raise ValueError("Unverified libwebsockets source directory")
        saved = json.loads(marker.read_text())
        if any(saved.get(key) != value for key, value in identity.items()):
            raise ValueError("libwebsockets prepared-source identity changed")
        for name, digest in saved["files"].items():
            if sha((source / name).read_bytes()) != digest:
                raise ValueError(f"libwebsockets source changed: {name}")
    else:
        with tarfile.open(archive, "r:gz") as package:
            members = package.getmembers()
            if len(members) > 5000 or sum(p.size for p in members) > 64 * 1024 * 1024:
                raise ValueError("Oversized libwebsockets source tree")
            prefix = f"libwebsockets-{pin['commit']}"
            selected = []
            for item in members:
                parts = Path(item.name).parts
                if (not parts or parts[0] != prefix or Path(item.name).is_absolute()
                        or ".." in parts):
                    raise ValueError("Unsafe libwebsockets archive path")
                relative = Path(*parts[1:])
                if relative.parts and relative.parts[0] in {"lib", "include", "LICENSE"}:
                    if not (item.isfile() or item.isdir()):
                        raise ValueError("Unsupported linked/special build source")
                    selected.append((item, relative))
            source.mkdir()
            for item, relative in selected:
                path = source / relative
                if item.isdir():
                    path.mkdir(parents=True, exist_ok=True)
                else:
                    path.parent.mkdir(parents=True, exist_ok=True)
                    with package.extractfile(item) as stream:
                        path.write_bytes(stream.read())
                    path.chmod(0o644)
        command = ["patch", "--batch", "--forward", "-F", "0",
                   "-p0", "-i", str(patch)]
        subprocess.run(command + ["--dry-run"], cwd=parent, check=True)
        subprocess.run(command, cwd=parent, check=True)
        identity["files"] = {str(p.relative_to(source)): sha(p.read_bytes())
                             for p in source.rglob("*") if p.is_file()}
        marker.write_text(json.dumps(identity, indent=2) + "\n")
    source.touch()
    return sha(marker.read_bytes())


def prepare(work, pin):
    library_hash = prepare_library(work, pin)
    apps = work / "apps"
    panel = apps / "examples/webpanel"
    data = (panel / "Makefile").read_text()
    old = "CSRCS   = romfs.c ws_terminal.c"
    if data.count(old) != 1:
        raise ValueError("Upstream WebPanel source list changed")
    data = data.replace(old, "CSRCS   = ws_terminal.c wp_common.c wp_romfs.c", 1)
    # Replace the DHCP-renew CGI with the read-only sensor CGI.
    for old, replacement in (
            ("cgi_upload.c cgi_renew.c", "cgi_upload.c cgi_sensors.c"),
            ("$(CONFIG_EXAMPLES_WEBPANEL_CGI_RENEW_PROGNAME)", "sensors"),
            ("$(CONFIG_EXAMPLES_WEBPANEL_CGI_RENEW_PRIORITY)",
             "$(CONFIG_EXAMPLES_WEBPANEL_CGI_SYSINFO_PRIORITY)"),
            ("$(CONFIG_EXAMPLES_WEBPANEL_CGI_RENEW_STACKSIZE)",
             "$(CONFIG_EXAMPLES_WEBPANEL_CGI_SYSINFO_STACKSIZE)"),
            ("-I$(LWS_DIR)/libwebsockets/include",
             "-I$(LWS_DIR)/libwebsockets/include \\\n          -I$(APPDIR)/az3166")):
        if data.count(old) != 1:
            raise ValueError("Upstream WebPanel program list changed")
        data = data.replace(old, replacement, 1)
    start = data.index("VPATH   += content")
    end = data.index("include $(APPDIR)/Application.mk", start)
    data = data[:start] + data[end:]
    (panel / "Makefile").write_text(data)
    original = (panel / "webpanel_main.c").read_text()
    license_header = original[:original.index("#include <nuttx/config.h>")]
    (panel / "webpanel_main.c").write_text(
        license_header + (ROOT / "webpanel/webpanel_main.c").read_text())
    for name in ("ws_terminal.c", "cgi_files.c", "cgi_upload.c"):
        original = (panel / name).read_text()
        header = original[:original.index("#include <nuttx/config.h>")]
        (panel / name).write_text(header + (ROOT / "webpanel" / name).read_text())
    generated = {}
    for name in sorted(COMMON_GENERATED | {"examples/webpanel/cgi_sensors.c"}):
        target = apps / name
        if target.exists():
            raise ValueError(f"Unowned generated WebPanel source: {name}")
        shutil.copyfile(ROOT / "webpanel" / target.name, target)
        generated[name] = sha(target.read_bytes())
    sysinfo = panel / "cgi_sysinfo.c"
    data = sysinfo.read_text().replace('"/mnt"', '"/home/operator"')
    sysinfo.write_text(data)
    http = apps / "netutils/thttpd/libhttpd.c"
    data = http.read_text()
    include = '#include "libhttpd.h"'
    if data.count(include) != 1:
        raise ValueError("Pinned HTTP includes changed")
    route = (ROOT / "webpanel/cgi_route.h").read_text()
    data = data.replace(include, include + "\n#ifdef CONFIG_EXAMPLES_WEBPANEL\n" +
                        route + "\n#endif", 1)
    condition = "  if (!fnmatch(CONFIG_THTTPD_CGI_PATTERN, hc->expnfilename, 0))"
    if data.count(condition) != 1:
        raise ValueError("Pinned CGI dispatch changed")
    data = data.replace(condition,
        "#ifdef CONFIG_EXAMPLES_WEBPANEL\n"
        "  if (webpanel_cgi_route(hc->expnfilename) < 0)\n    {\n"
        '      httpd_send_err(hc, 403, err403title, "", err403form, hc->encodedurl);\n'
        "      return -1;\n    }\n"
        "  if (webpanel_cgi_route(hc->expnfilename) > 0)\n"
        "#else\n" + condition + "\n#endif", 1)
    http.write_text(data)
    cgi = apps / "netutils/thttpd/thttpd_cgi.c"
    data = cgi.read_text()
    data = data.replace("#include <nuttx/config.h>",
                        "#include <nuttx/config.h>\n#include <fcntl.h>", 1)
    if data.count("ret = pipe(pipefd);") != 2:
        raise ValueError("Pinned CGI pipe creation changed")
    data = data.replace("ret = pipe(pipefd);", "ret = pipe2(pipefd, O_CLOEXEC);")
    start = "  /* Schedule a kill for the child task in case it runs too long. */"
    if data.count(start) != 1:
        raise ValueError("Pinned CGI child launch changed")
    data = data.replace(start, "  close(0);\n  close(1);\n\n" + start, 1)
    old = '          nerr("ERROR: httpd_write failed\\n");\n          return 1;'
    if data.count(old) != 1:
        raise ValueError("Pinned CGI initial-input failure changed")
    data = data.replace(old, '          nerr("ERROR: httpd_write failed\\n");\n'
                        "          goto errout_with_watch;", 1)
    cgi.write_text(data)
    config = apps / "netutils/libwebsockets/lws_config.h"
    data = config.read_text()
    index = data.rfind("#endif")
    if index < 0:
        raise ValueError("libwebsockets configuration guard missing")
    minimal = ("\n#ifdef CONFIG_EXAMPLES_WEBPANEL\n"
               "#ifndef __NuttX__\n#define __NuttX__ 1\n#endif\n"
               "#undef LWS_WITH_CLIENT\n#define LWS_NO_CLIENT\n"
               "#undef LWS_CLIENT_HTTP_PROXYING\n#undef LWS_WITH_CONMON\n"
               "#undef LWS_WITH_CACHE_NSCOOKIEJAR\n"
               "#undef LWS_ROLE_H2\n#undef LWS_WITH_HTTP2\n"
               "#undef LWS_ROLE_RAW_FILE\n"
               "#endif\n\n")
    config.write_text(data[:index] + minimal + data[index:])
    makefile = apps / "netutils/libwebsockets/Makefile"
    data = makefile.read_text()
    block = (
        "\nifeq ($(CONFIG_EXAMPLES_WEBPANEL),y)\n"
        "CSRCS := $(filter-out "
        "$(LIBWEBSOCKETS_UNPACK)/lib/core-net/client/%.c "
        "$(LIBWEBSOCKETS_UNPACK)/lib/roles/http/client/%.c "
        "$(LIBWEBSOCKETS_UNPACK)/lib/roles/http/cookie.c "
        "$(LIBWEBSOCKETS_UNPACK)/lib/roles/ws/client%.c "
        "$(LIBWEBSOCKETS_UNPACK)/lib/roles/h2/%.c "
        "$(LIBWEBSOCKETS_UNPACK)/lib/roles/raw-file/%.c,$(CSRCS))\n"
        "endif\n\n"
    )
    include = "include $(APPDIR)/Application.mk"
    if data.count(include) != 1:
        raise ValueError("libwebsockets build include changed")
    makefile.write_text(data.replace(include, block + include, 1))
    files = {name: sha((apps / name).read_bytes()) for name in sorted(TARGETS)}
    marker = apps / ".az3166-webpanel-overlay.json"
    marker.write_text(json.dumps({"files": files, "generated": generated}, indent=2) + "\n")
    assets = work / "webpanel-assets"
    assets.mkdir(exist_ok=True)
    asset_hashes = {}
    radio_source = (work / "board/src/firmware.c").read_text()
    image = re.search(r"bcm43362_firmware_image\[\s*\]\s*=\s*\{(.*?)\};",
                      radio_source, re.S)
    if image is None:
        raise ValueError("Pinned radio firmware array format changed")
    radio = bytes(int(value, 16) for value in re.findall(r"0x([0-9a-fA-F]{2})", image[1]))
    if (len(radio) != 210412 or sha(radio) !=
            "4db59f8f3a9cf56449a8498b4a3cb0bc4d4efdb122a093ee92a18af11c3f3659"):
        raise ValueError("Radio firmware differs from the installed/approved image")
    (assets / "bcm43362.bin").write_bytes(radio)
    digest = bytes.fromhex(sha(radio))
    (work / "board/include/radio_firmware.h").write_text(
        "/* Generated from the pinned, identity-verified radio image. */\n"
        f"#define AZ3166_RADIO_BYTES {len(radio)}u\n"
        "#define AZ3166_RADIO_SHA256 {" +
        ",".join(f"0x{value:02x}" for value in digest) + "}\n")
    asset_hashes["bcm43362.bin"] = {"bytes": len(radio), "sha256": sha(radio)}
    for name in ("index.html", "xterm.min.js", "xterm.css"):
        source = panel / "content/www" / name
        data = source.read_bytes()
        if name == "index.html":
            import importlib.util
            spec = importlib.util.spec_from_file_location("webpanel_frontend",
                                                          ROOT / "webpanel/frontend.py")
            frontend = importlib.util.module_from_spec(spec)
            spec.loader.exec_module(frontend)
            data = frontend.adapt(data.decode()).encode()
        elif name == "xterm.min.js":
            data = gzip.compress(data, mtime=0)
            name += ".gz"
        (assets / name).write_bytes(data)
        asset_hashes[name] = {"bytes": len(data), "sha256": sha(data)}
    (assets / "manifest.json").write_text(json.dumps(asset_hashes, indent=2) + "\n")
    romfs = prepare_romfs(assets, panel)
    generated.update(romfs["generated"])
    marker.write_text(json.dumps({"files": files, "generated": generated}, indent=2) + "\n")
    loader = prepare_radio_loader(work / "nuttx")
    return {"prepared_library_sha256": library_hash, "overlays": files,
            "generated": generated, "radio_loader": loader,
            "external_frontend_assets": asset_hashes,
            "embedded_frontend_romfs": romfs["image"], "runtime_qualified": False}


def prepare_romfs(assets, panel):
    with tempfile.TemporaryDirectory() as temporary:
        directory = Path(temporary) / "www"
        directory.mkdir()
        for name in ("index.html", "xterm.css", "xterm.min.js.gz"):
            shutil.copyfile(assets / name, directory / name)
        image = Path(temporary) / "frontend.romfs"
        subprocess.run(["genromfs", "-d", str(directory), "-f", str(image),
                        "-V", "AZ3166-WEB"], check=True)
        data = image.read_bytes()
    data += b"\0" * (-len(data) % 512)
    if len(data) > 102400:
        raise ValueError("Compressed frontend ROMFS exceeds its flash budget")
    source = panel / "wp_romfs.c"
    header = panel / "wp_romfs.h"
    if source.exists() or header.exists():
        raise ValueError("Unowned frontend ROMFS source")
    source.write_text(
        "/* Generated from verified public frontend assets. */\n"
        '#include "wp_romfs.h"\n'
        "const uint8_t g_webpanel_romfs[] __attribute__((aligned(16))) = {\n" +
        "".join("  " + ",".join(f"0x{b:02x}" for b in data[i:i + 16]) + ",\n"
                for i in range(0, len(data), 16)) +
        "};\nconst size_t g_webpanel_romfs_size = sizeof(g_webpanel_romfs);\n")
    header.write_text(
        "#ifndef WP_ROMFS_H\n#define WP_ROMFS_H\n"
        "#include <stdint.h>\n#include <stddef.h>\n"
        "extern const uint8_t g_webpanel_romfs[];\n"
        "extern const size_t g_webpanel_romfs_size;\n#endif\n")
    return {"image": {"bytes": len(data), "sha256": sha(data)},
            "generated": {str(p.relative_to(panel.parent.parent)): sha(p.read_bytes())
                          for p in (source, header)}}
