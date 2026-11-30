import errno
import json
import os
from pathlib import Path
import shutil
import signal
import socket
import subprocess
import tempfile
import time
import unittest

ROOT = Path(__file__).resolve().parent
MOCK = r"""
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <arch/board/peripherals.h>
int boardctl(unsigned int cmd, uintptr_t arg)
{
  struct az3166_peripheral *r = (struct az3166_peripheral *)arg;
  if (cmd != AZ3166_PERIPHERAL || r->operation != AZ3166_SENSOR)
    {
      errno = EINVAL;
      return -1;
    }
  if (r->target == AZ3166_LIS2MDL && getenv("MOCK_LIS2MDL_FAIL"))
    {
      errno = EIO;
      return -1;
    }
  for (int i = 0; i < 6; i++)
    r->reading[i] = 21000 + r->target * 100 + i;
  return 0;
}

/* MOCK_SYN_SENT=N reproduces NuttX unbuffered TCP: poll() reports POLLOUT
 * while getpeername() still fails ENOTCONN for N calls (N<0: forever).
 */
#include <poll.h>
#include <sys/socket.h>
static long g_unconnected = -2;
static long unconnected(void)
{
  if (g_unconnected == -2)
    {
      const char *value = getenv("MOCK_SYN_SENT");
      g_unconnected = value ? strtol(value, NULL, 10) : 0;
    }
  return g_unconnected;
}
int mock_poll(struct pollfd *fds, nfds_t count, int timeout)
{
  if (unconnected() != 0 && count == 1)
    {
      fds->revents = fds->events & POLLOUT;
      return 1;
    }
  return poll(fds, count, timeout);
}
int mock_getpeername(int fd, struct sockaddr *address, socklen_t *length)
{
  if (unconnected() != 0)
    {
      if (g_unconnected > 0)
        g_unconnected--;
      errno = ENOTCONN;
      return -1;
    }
  return getpeername(fd, address, length);
}
"""


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def mqttc_source():
    explicit = os.environ.get("MQTTC_SOURCE_TESTS")
    if explicit:
        return Path(explicit)
    nuttx = os.environ.get("NUTTX_SOURCE_TESTS")
    return Path(nuttx).parent / "apps/netutils/mqttc/MQTT-C" if nuttx else None


class SensorJsonTests(unittest.TestCase):
    def test_formatting_and_busy_retry(self):
        with tempfile.TemporaryDirectory(prefix="az-sensors-", dir=ROOT) as d:
            include = Path(d) / "include"
            (include / "arch/board").mkdir(parents=True)
            (include / "sys").mkdir()
            shutil.copyfile(ROOT / "board/include/peripherals.h",
                            include / "arch/board/peripherals.h")
            (include / "sys/boardctl.h").write_text(
                "#include <stdint.h>\n#define BOARDIOC_USER 0x100\n"
                "int boardctl(unsigned int cmd, uintptr_t arg);\n")
            executable = Path(d) / "sensors"
            subprocess.run(
                [os.environ.get("CC", "cc"), "-std=c11", "-D_DEFAULT_SOURCE",
                 "-Wall", "-Wextra", "-Werror", "-g",
                 "-fsanitize=address,undefined", f"-I{include}",
                 str(ROOT / "apps/sensor_json.c"), str(ROOT / "test_sensor_json.c"),
                 "-o", str(executable)], check=True)
            result = subprocess.run([str(executable)], capture_output=True,
                                    text=True, timeout=60)
        self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
        self.assertEqual(result.stdout, "ok\n")


@unittest.skipUnless(shutil.which("mosquitto") and shutil.which("mosquitto_sub"),
                     "mosquitto broker/client not installed")
class MqttPublisherTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        source = mqttc_source()
        if source is None or not (source / "src/mqtt.c").exists():
            raise unittest.SkipTest("prepared MQTT-C source not available")
        cls.directory = tempfile.TemporaryDirectory(prefix="az-mqtt-", dir=ROOT)
        d = Path(cls.directory.name)
        include = d / "include"
        (include / "arch/board").mkdir(parents=True)
        (include / "sys").mkdir()
        shutil.copyfile(ROOT / "board/include/peripherals.h",
                        include / "arch/board/peripherals.h")
        (include / "sys/boardctl.h").write_text(
            "#include <stdint.h>\n#define BOARDIOC_USER 0x100\n"
            "int boardctl(unsigned int cmd, uintptr_t arg);\n")
        (d / "mock.c").write_text(MOCK)
        cc = os.environ.get("CC", "cc")
        # NuttX headers provide bool implicitly; upstream patch 0001 relies on it.
        flags = ["-std=c11", "-D_DEFAULT_SOURCE", "-include", "stdbool.h", "-g",
                 "-fsanitize=address,undefined", f"-I{include}",
                 f"-I{source / 'include'}"]
        objects = []
        for name in ("mqtt.c", "mqtt_pal.c"):
            obj = d / (name + ".o")
            subprocess.run([cc, *flags, "-w", "-c", str(source / "src" / name),
                            "-o", str(obj)], check=True)
            objects.append(str(obj))
        main_obj = d / "mqtt_main.o"
        subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Werror",
                        "-Dpoll=mock_poll", "-Dgetpeername=mock_getpeername",
                        "-c", str(ROOT / "apps/mqtt_main.c"), "-o", str(main_obj)],
                       check=True)
        cls.executable = d / "mqttsensors"
        subprocess.run([cc, *flags, "-Wall", "-Wextra", "-Werror", str(main_obj),
                        str(ROOT / "apps/sensor_json.c"), str(d / "mock.c"),
                        *objects, "-o", str(cls.executable)], check=True)

    @classmethod
    def tearDownClass(cls):
        cls.directory.cleanup()

    @staticmethod
    def stop(process):
        if process.poll() is None:
            process.kill()
        process.wait(timeout=10)
        if process.stdout:
            process.stdout.close()

    def broker(self, port):
        process = subprocess.Popen(["mosquitto", "-p", str(port)],
                                   stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
        self.addCleanup(self.stop, process)
        for _ in range(100):
            try:
                socket.create_connection(("127.0.0.1", port), 0.2).close()
                return process
            except OSError:
                time.sleep(0.05)
        self.fail("broker did not start")

    def subscriber(self, port, topic, count):
        process = subprocess.Popen(
            ["mosquitto_sub", "-h", "127.0.0.1", "-p", str(port), "-t", topic,
             "-C", str(count), "-W", "40"], stdout=subprocess.PIPE, text=True)
        self.addCleanup(self.stop, process)
        time.sleep(0.5)
        return process

    def publisher(self, *args, env=None):
        return subprocess.Popen(
            [str(self.executable), *args], stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT, text=True,
            env={**os.environ, **(env or {})})

    def test_publishes_sensor_json_then_exits(self):
        port = free_port()
        self.broker(port)
        sub = self.subscriber(port, "lab/az", 2)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-t", "lab/az",
                             "-i", "1", "-n", "2",
                             env={"MOCK_LIS2MDL_FAIL": "1"})
        out, _ = pub.communicate(timeout=30)
        self.assertEqual(pub.returncode, 0, out)
        self.assertIn("connected to 127.0.0.1", out)
        messages = [json.loads(line) for line in sub.communicate(timeout=30)[0].split()]
        self.assertEqual(len(messages), 2)
        self.assertEqual(messages[0]["hts221"],
                         {"temperature_c": 21.0, "humidity_pct": 21.001})
        self.assertEqual(messages[0]["lsm6dsl"]["accel_g"], [0.021, 0.021, 0.021])
        self.assertEqual(messages[0]["lis2mdl"], {"error": 5})

    def test_publishes_flat_format(self):
        port = free_port()
        self.broker(port)
        sub = self.subscriber(port, "sensors", 1)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-t", "sensors",
                             "-f", "flat", "-d", "MasterSuite", "-l", "Upstairs",
                             "-n", "1", env={"MOCK_LIS2MDL_FAIL": "1"})
        out, _ = pub.communicate(timeout=30)
        self.assertEqual(pub.returncode, 0, out)
        message = json.loads(sub.communicate(timeout=30)[0])
        self.assertEqual(list(message), ["device", "model", "location",
                                         "temperature", "humidity", "pressure",
                                         "accel", "gyro", "mag"])
        self.assertEqual(message["device"], "MasterSuite")
        self.assertEqual(message["model"], "az3166")
        self.assertEqual(message["location"], "Upstairs")
        self.assertEqual(message["temperature"], 21.0)
        self.assertEqual(message["accel"], {"x": 0.021, "y": 0.021, "z": 0.021})
        self.assertIsNone(message["mag"])

    def test_flat_defaults_device_and_location_to_client_id(self):
        port = free_port()
        self.broker(port)
        sub = self.subscriber(port, "sensors", 1)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-t", "sensors",
                             "-f", "flat", "-c", "Kitchen", "-n", "1")
        out, _ = pub.communicate(timeout=30)
        self.assertEqual(pub.returncode, 0, out)
        message = json.loads(sub.communicate(timeout=30)[0])
        self.assertEqual((message["device"], message["location"]),
                         ("Kitchen", "Kitchen"))

    def test_reconnects_after_broker_restart(self):
        port = free_port()
        first = self.broker(port)
        sub = self.subscriber(port, "lab/re", 1)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-t", "lab/re",
                             "-i", "1", "-n", "4")
        self.assertEqual(len(sub.communicate(timeout=30)[0].split()), 1)
        first.terminate()
        first.wait(timeout=10)
        time.sleep(1.5)
        self.broker(port)
        sub = self.subscriber(port, "lab/re", 1)
        self.assertEqual(len(sub.communicate(timeout=40)[0].split()), 1)
        out, _ = pub.communicate(timeout=40)
        self.assertEqual(pub.returncode, 0, out)
        self.assertIn("connection lost", out)
        self.assertIn("reconnecting in 5s", out)
        self.assertEqual(out.count("connected to 127.0.0.1"), 2, out)

    def test_unreachable_broker_backs_off_and_stops_on_sigint(self):
        pub = self.publisher("-h", "127.0.0.1", "-p", str(free_port()))
        time.sleep(1)
        pub.send_signal(signal.SIGINT)
        out, _ = pub.communicate(timeout=10)
        self.assertEqual(pub.returncode, 0, out)
        self.assertIn("connect 127.0.0.1", out)
        self.assertIn("reconnecting in 5s", out)

    def test_premature_pollout_is_not_treated_as_connected(self):
        port = free_port()
        self.broker(port)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-n", "1",
                             env={"MOCK_SYN_SENT": "-1"})
        time.sleep(11.5)
        pub.send_signal(signal.SIGINT)
        out, _ = pub.communicate(timeout=10)
        self.assertIn(f"connect 127.0.0.1:{port} failed: {errno.ETIMEDOUT}", out)
        self.assertNotIn("CONNACK", out)
        self.assertNotIn("connected to", out)

    def test_waits_for_handshake_after_premature_pollout(self):
        port = free_port()
        self.broker(port)
        sub = self.subscriber(port, "lab/syn", 1)
        pub = self.publisher("-h", "127.0.0.1", "-p", str(port), "-t", "lab/syn",
                             "-n", "1", env={"MOCK_SYN_SENT": "3"})
        out, _ = pub.communicate(timeout=30)
        self.assertEqual(pub.returncode, 0, out)
        self.assertIn("connected to 127.0.0.1", out)
        self.assertEqual(len(sub.communicate(timeout=30)[0].split()), 1)

    def test_rejects_invalid_options(self):
        for args in ([], ["-h", "b", "-p", "0"], ["-h", "b", "-t", "a/#"],
                     ["-h", "b", "-i", "0"], ["-h", "b", "-P", "secret"],
                     ["-h", "b", "-c", "x" * 24], ["-h", "b", "extra"],
                     ["-h", "b", "-f", "csv"], ["-h", "b", "-d", "x"],
                     ["-h", "b", "-f", "flat", "-d", 'a"b'],
                     ["-h", "b", "-f", "flat", "-l", "x" * 33],
                     ["-h", "b", "-f", "flat", "-c", "a/b"]):
            result = subprocess.run([str(self.executable), *args],
                                    capture_output=True, text=True, timeout=10)
            self.assertEqual(result.returncode, 2, args)
            self.assertIn("usage: mqttsensors", result.stderr)


if __name__ == "__main__":
    unittest.main()
