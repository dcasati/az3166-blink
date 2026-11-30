"""Actual CGI/firmware adapters with sanitizer instrumentation and real file I/O."""
import importlib.util
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parent


class WebPanelCGI(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp = tempfile.TemporaryDirectory()
        cls.work = Path(cls.temp.name)
        cls.home = cls.work / "home"
        cls.home.mkdir()
        (cls.work / "nuttx").mkdir()
        (cls.work / "netutils").mkdir()
        (cls.work / "nuttx/config.h").write_text(
            '#define CONFIG_EXAMPLES_WEBPANEL_NETIF "wlan0"\n'
            '#define CONFIG_THTTPD_PORT 80\n')
        (cls.work / "netutils/netlib.h").write_text(
            '#include <arpa/inet.h>\n'
            'int netlib_get_ipv4addr(const char *, struct in_addr *);\n')
        stub = cls.work / "stub.c"
        stub.write_text(
            '#include <arpa/inet.h>\n#include <string.h>\n#include <assert.h>\n'
            '#include "wp_common.h"\n#include "cgi_route.h"\n'
            'int netlib_get_ipv4addr(const char *n, struct in_addr *a) '
            '{return inet_pton(AF_INET,"127.0.0.1",a)==1?0:-1;}\n'
            'int ENTRY(int,char **);\n'
            'int main(int n,char **v){return ENTRY(n,v);}\n')
        flags = ["cc", "-std=c11", "-D_POSIX_C_SOURCE=200809L",
                 "-D_DARWIN_C_SOURCE", "-g", "-fsanitize=address,undefined",
                 "-fno-omit-frame-pointer", "-Wall", "-Wextra",
                 "-Wno-unused-parameter", "-Wno-unused-function",
                 '-DCONFIG_THTTPD_CGI_PATH="/data/www/cgi-bin"',
                 f'-DWP_HOME="{cls.home}"', "-I", str(cls.work),
                 "-I", str(ROOT / "webpanel")]
        for program in ("files", "upload"):
            source = ROOT / f"webpanel/cgi_{program}.c"
            if program == "upload":
                wrapper = cls.work / "upload-wrapper.c"
                wrapper.write_text(
                    '#include <unistd.h>\n#include <stdlib.h>\n#include <errno.h>\n'
                    'static ssize_t injected_write(int,const void *,size_t);\n'
                    '#define write injected_write\n'
                    f'#include "{source}"\n'
                    '#undef write\n'
                    'static ssize_t injected_write(int fd,const void *p,size_t n)'
                    '{const char *mode=getenv("TEST_WRITE");static int calls;'
                    'if(mode&&!strcmp(mode,"enospc")){errno=ENOSPC;return -1;}'
                    'if(mode&&!strcmp(mode,"partial")){'
                    'if(!calls++){errno=EINTR;return -1;}if(n>2)n=2;}'
                    'return write(fd,p,n);}\n')
                source = wrapper
            subprocess.run(flags + [f"-DENTRY={program}_main", str(stub),
                           str(ROOT / "webpanel/wp_common.c"),
                           str(source),
                           "-o", str(cls.work / program)], check=True, capture_output=True)

        (cls.work / "arch/board").mkdir(parents=True)
        (cls.work / "sys").mkdir()
        (cls.work / "arch/board/peripherals.h").write_text(
            (ROOT / "board/include/peripherals.h").read_text())
        (cls.work / "sys/boardctl.h").write_text(
            "#include <stdint.h>\n#define BOARDIOC_USER 0x100\n"
            "int boardctl(unsigned int cmd, uintptr_t arg);\n")
        mock = cls.work / "boardctl.c"
        mock.write_text(
            '#include <errno.h>\n#include <stdlib.h>\n'
            '#include <arch/board/peripherals.h>\n'
            'int boardctl(unsigned int c,uintptr_t a){'
            'struct az3166_peripheral *r=(struct az3166_peripheral *)a;'
            'if(getenv("TEST_SENSORS_DOWN")){errno=EIO;return -1;}'
            'for(int i=0;i<6;i++)r->reading[i]=(r->target+1)*1000;return 0;}\n')
        subprocess.run(flags + ["-DENTRY=sensors_main", "-I", str(ROOT / "apps"),
                       str(stub), str(mock), str(ROOT / "webpanel/wp_common.c"),
                       str(ROOT / "apps/sensor_json.c"),
                       str(ROOT / "webpanel/cgi_sensors.c"),
                       "-o", str(cls.work / "sensors")], check=True, capture_output=True)

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def test_sensors_reports_last_readings_get_only(self):
        code, data = self.request("sensors", REQUEST_METHOD="GET")
        self.assertEqual(code, 0)
        self.assertEqual(data["hts221"], {"temperature_c": 1.0, "humidity_pct": 1.0})
        self.assertEqual(data["lis2mdl"]["magnetic_ut"], [4.0, 4.0, 4.0])
        self.assertNotEqual(self.request("sensors")[0], 0)
        code, data = self.request("sensors", REQUEST_METHOD="GET", TEST_SENSORS_DOWN="1")
        self.assertNotEqual(code, 0)
        self.assertIn("No sensor", data["error"])

    def test_route_whitelist_excludes_removed_dhcp_renew(self):
        route = (ROOT / "webpanel/cgi_route.h").read_text()
        self.assertIn('"sensors"', route)
        self.assertNotIn("dhcprenew", route)

    def request(self, program, body=b"", **values):
        env = {k: v for k, v in os.environ.items() if k not in
               {"QUERY_STRING", "CONTENT_TYPE", "CONTENT_LENGTH",
                "REQUEST_METHOD", "HTTP_REFERER"}}
        env.update(REQUEST_METHOD="POST", HTTP_REFERER="http://127.0.0.1/",
                   CONTENT_LENGTH=str(len(body)))
        env.update(values)
        result = subprocess.run([str(self.work / program)], input=body,
                                capture_output=True, env=env, timeout=20)
        self.assertNotIn(b"Sanitizer", result.stderr)
        output = result.stdout.split(b"\r\n\r\n", 1)
        self.assertEqual(len(output), 2, result.stdout)
        return result.returncode, json.loads(output[1])

    def multipart(self, name, payload):
        return (f'--boundary\r\nContent-Disposition: form-data; name="file"; '
                f'filename="{name}"\r\nContent-Type: application/octet-stream'
                '\r\n\r\n').encode() + payload + b"\r\n--boundary--\r\n"

    def upload(self, name, payload, **values):
        return self.request("upload", self.multipart(name, payload),
                            CONTENT_TYPE="multipart/form-data; boundary=boundary", **values)

    def test_binary_upload_exact_bytes_and_conflict_preservation(self):
        name = "binary-upload.nsh"
        payload = b"\0hello\r\n--other-boundary\xff\n"
        self.assertEqual(self.upload(name, payload), (0, {"ok": True, "name": name}))
        self.assertEqual((self.home / name).read_bytes(), payload)
        code, response = self.upload(name, b"replacement")
        self.assertNotEqual(code, 0)
        self.assertIn("exists", response["error"])
        self.assertEqual((self.home / name).read_bytes(), payload)
        self.assertEqual(list(self.home.glob(".webpanel-upload-*")), [])

    def test_bad_origin_methods_names_and_duplicate_query(self):
        for origin in ("", "http://127.0.0.1.evil/", "http://evil/", "http://127.0.0.1:81/"):
            code, data = self.upload("bad-origin.txt", b"x", HTTP_REFERER=origin)
            self.assertNotEqual(code, 0)
            self.assertIn("error", data)
        code, _ = self.upload("get.txt", b"x", REQUEST_METHOD="GET")
        self.assertNotEqual(code, 0)
        for name in ("../escape", ".system", "quote'file", "a/b", "a" * 64):
            code, _ = self.upload(name, b"x")
            self.assertNotEqual(code, 0)
        for query in ("action=delete", "action=delete&name=%00",
                      "action=delete&name=%zz", "action=delete&name=a&name=b",
                      "action=delete&name=../escape"):
            code, data = self.request("files", QUERY_STRING=query)
            self.assertNotEqual(code, 0)
            self.assertIn("error", data)

    def test_incomplete_oversized_and_extra_parts_not_published(self):
        for body in (b"--boundary\r\n", self.multipart("incomplete.txt", b"data")[:-4],
                     self.multipart("incomplete.txt", b"data\r\n--boundary\r\nmore")):
            code, data = self.request("upload", body,
                CONTENT_TYPE="multipart/form-data; boundary=boundary")
            self.assertNotEqual(code, 0)
            self.assertIn("error", data)
        code, _ = self.upload("incomplete.txt", b"x" * 32768)
        self.assertNotEqual(code, 0)
        code, _ = self.request("upload", b"",
            CONTENT_TYPE="multipart/form-data; boundary=boundary", CONTENT_LENGTH="100")
        self.assertNotEqual(code, 0)
        self.assertFalse((self.home / "incomplete.txt").exists())

    def test_short_interrupted_writes_and_enospc_cleanup(self):
        payload = b"checked partial-write payload"
        self.assertEqual(self.upload("partial.txt", payload, TEST_WRITE="partial")[0], 0)
        self.assertEqual((self.home / "partial.txt").read_bytes(), payload)
        code, response = self.upload("no-space.txt", payload, TEST_WRITE="enospc")
        self.assertNotEqual(code, 0)
        self.assertIn("error", response)
        self.assertFalse((self.home / "no-space.txt").exists())
        self.assertEqual(list(self.home.glob(".webpanel-upload-*")), [])

    def test_listing_json_escaping_and_post_delete(self):
        name = 'quotes"\\\n.txt'
        (self.home / name).write_text("untouched")
        (self.home / "delete-me.txt").write_text("delete")
        code, data = self.request("files", REQUEST_METHOD="GET")
        self.assertEqual(code, 0)
        self.assertIn(name, [file["name"] for file in data["files"]])
        code, _ = self.request("files", QUERY_STRING="action=delete&name=delete-me.txt",
                               REQUEST_METHOD="GET")
        self.assertNotEqual(code, 0)
        self.assertTrue((self.home / "delete-me.txt").exists())
        self.assertEqual(self.request("files", QUERY_STRING="action=delete&name=delete-me.txt"),
                         (0, {"ok": True}))
        self.assertTrue((self.home / name).exists())


class WebPanelFrontend(unittest.TestCase):
    def test_actual_adapted_frontend_syntax(self):
        native = os.environ.get("NUTTX_SOURCE_TESTS")
        if not native:
            self.skipTest("Pinned apps source not provided")
        source = Path(native).parent / "apps/examples/webpanel/content/www/index.html"
        if not source.exists():
            self.skipTest("Pinned WebPanel frontend not present")
        spec = importlib.util.spec_from_file_location("frontend", ROOT / "webpanel/frontend.py")
        module = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(module)
        import re
        data = module.adapt(source.read_text())
        with tempfile.TemporaryDirectory() as directory:
            script = Path(directory) / "frontend.js"
            script.write_text("\n".join(re.findall(r"<script>(.*?)</script>", data, re.S)))
            subprocess.run(["node", "--check", str(script)], check=True, capture_output=True)
        self.assertNotIn("python /", data)
        self.assertNotIn("onclick=\"runScript(", data)
        self.assertNotIn("sendTerminalCmd(cmd);},800", data)
        self.assertIn("textContent = file.name", data)
        self.assertIn('data-theme', data)
        for removed in ("Quick Actions", 'data-p="network"', "p-network",
                        "dhcprenew", "renewDhcp", "net-"):
            self.assertNotIn(removed, data)
        self.assertIn("/cgi-bin/sensors", data)
        self.assertIn('id="sn-temp"', data)
        self.assertIn("setInterval(fetchSensors,5000)", data)
