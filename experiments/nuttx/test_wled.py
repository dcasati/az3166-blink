import json
import os
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import socket
import subprocess
import tempfile
import threading
import unittest


class FakeWled(BaseHTTPRequestHandler):
    state = {"on": False, "bri": 255}
    bodies = []

    def do_POST(self):
        length = int(self.headers["Content-Length"])
        update = json.loads(self.rfile.read(length))
        FakeWled.bodies.append((self.headers["Host"], update))
        if update.get("on") == "t":
            self.state["on"] = not self.state["on"]
        elif "on" in update:
            self.state["on"] = update["on"]
        if "bri" in update:
            self.state["bri"] = update["bri"]
        # Mirror real WLED: top-level keys first, nested "on" afterwards,
        # and a body longer than the client's response buffer.
        body = json.dumps({**self.state, "nl": {"on": True, "bri": 1},
                           "pad": "x" * 4000}).encode()
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args):
        pass


class WledTests(unittest.TestCase):
    def build(self, directory):
        root = Path(__file__).resolve().parent
        executable = Path(directory) / "wled"
        subprocess.run(
            [os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE",
             "-Wall", "-Wextra", "-Werror", "-g",
             "-fsanitize=address,undefined",
             str(root / "apps/wled_client.c"), str(root / "test_wled.c"),
             "-o", str(executable)],
            check=True,
        )
        return executable

    def test_logic_and_real_http_exchange(self):
        root = Path(__file__).resolve().parent
        server = ThreadingHTTPServer(("127.0.0.1", 0), FakeWled)
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        FakeWled.state.update(on=False, bri=255)
        FakeWled.bodies.clear()
        try:
            with tempfile.TemporaryDirectory(prefix="az-wled-", dir=root) as d:
                result = subprocess.run(
                    [str(self.build(d)), f"127.0.0.1:{server.server_port}"],
                    capture_output=True, text=True, timeout=60)
        finally:
            server.shutdown()
            server.server_close()
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout,
                         "toggle on=1 bri=255\nstep on=1 bri=32\n"
                         "step on=1 bri=64\nstep on=1 bri=128\n"
                         "toggle on=0 bri=128\nok\n")
        self.assertEqual([b for _, b in FakeWled.bodies], [
            {"on": "t", "tt": 0, "v": True}, {"v": True},
            {"on": True, "bri": 32, "tt": 0, "v": True},
            {"on": True, "bri": 64, "tt": 0, "v": True}, {"v": True},
            {"on": True, "bri": 128, "tt": 0, "v": True},
            {"on": "t", "tt": 0, "v": True}])
        self.assertTrue(all(h == "127.0.0.1" for h, _ in FakeWled.bodies))

    def test_unreachable_endpoint_fails(self):
        root = Path(__file__).resolve().parent
        listener = socket.socket()
        listener.bind(("127.0.0.1", 0))
        port = listener.getsockname()[1]
        listener.close()
        with tempfile.TemporaryDirectory(prefix="az-wled-", dir=root) as d:
            result = subprocess.run(
                [str(self.build(d)), f"127.0.0.1:{port}", "fail"],
                capture_output=True, text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertIn("error=-", result.stdout)


if __name__ == "__main__":
    unittest.main()
