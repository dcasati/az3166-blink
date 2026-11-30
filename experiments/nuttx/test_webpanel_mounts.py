import pathlib
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parent

HARNESS = r'''
#include <assert.h>
#include <errno.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
static int scenario, rom, bin, combined, registered, unregistered, served;
static int test_stat(const char *p, struct stat *st)
{
  assert(!strcmp(p, "/home/operator"));
  st->st_mode = S_IFDIR;
  return 0;
}
static int test_mkdir(const char *p, mode_t mode)
{
  (void)mode;
  assert(strncmp(p, "/data/", 6) && strncmp(p, "/home/", 6));
  return 0;
}
#define stat(p,s) test_stat(p,s)
#define mkdir(p,m) test_mkdir(p,m)
#define main webpanel_entry
'''

TAIL = r'''
#undef main
const uint8_t g_webpanel_romfs[512] = {0};
const size_t g_webpanel_romfs_size = sizeof(g_webpanel_romfs);
int ramdisk_register(int minor, uint8_t *data, uint32_t sectors,
                     uint16_t size, uint8_t flags)
{
  assert(minor == 10 && data == g_webpanel_romfs && sectors == 1);
  assert(size == 512 && flags == 0);
  if (scenario == 1) return -EEXIST;
  registered = 1;
  return 0;
}
int mount(const char *source, const char *target, const char *type,
          unsigned long flags, const void *options)
{
  assert(flags == MS_RDONLY);
  assert(strncmp(target, "/data/", 6) && strncmp(target, "/home/", 6));
  if (!strcmp(type, "romfs"))
    {
      assert(!strcmp(source, "/dev/ram10"));
      if (scenario == 5) { errno = EIO; return -1; }
      rom = 1;
    }
  else if (!strcmp(type, "binfs"))
    {
      if (scenario == 2) { errno = ENOTDIR; return -1; }
      bin = 1;
    }
  else
    {
      assert(!strcmp(type, "unionfs") && rom && bin);
      assert(!strcmp(options,
        "fspath1=/webpanel-www,prefix1=,fspath2=/webpanel-bin,prefix2=cgi-bin"));
      if (scenario == 3) { errno = EINVAL; return -1; }
      rom = bin = 0;
      combined = 1;
    }
  return 0;
}
int umount(const char *path)
{
  if (!strcmp(path, "/webpanel-root")) { assert(combined); combined = 0; }
  else if (!strcmp(path, "/webpanel-bin")) { assert(bin); bin = 0; }
  else { assert(!strcmp(path, "/webpanel-www") && rom); rom = 0; }
  return 0;
}
int unregister_blockdriver(const char *path)
{
  assert(!strcmp(path, "/dev/ram10") && registered && !rom && !combined);
  unregistered++;
  registered = 0;
  return 0;
}
int ws_terminal_start(void) { return scenario == 4 ? -EIO : 10; }
int thttpd_main(int argc, char **argv)
{
  assert(argc == 1 && !strcmp(argv[0], "thttpd") && combined);
  served = 1;
  return 0;
}
int main(int argc, char **argv)
{
  assert(argc == 2);
  scenario = atoi(argv[1]);
  char *args[] = {"webpanel", "--trusted-lan", NULL};
  assert(webpanel_entry(2, args) == EXIT_FAILURE);
  if (scenario == 0) assert(served && combined && registered && !unregistered);
  else
    {
      assert(!served && !rom && !bin && !combined && !registered);
      assert(unregistered == (scenario == 1 ? 0 : 1));
    }
  return 0;
}
'''


class MountTests(unittest.TestCase):
    def test_private_mounts_and_failure_cleanup(self):
        headers = {
            "nuttx/config.h": '#define CONFIG_THTTPD_PATH "/webpanel-root"\n',
            "nuttx/drivers/ramdisk.h":
                "#include <stdint.h>\n"
                "int ramdisk_register(int,uint8_t *,uint32_t,uint16_t,uint8_t);\n"
                "#define romdisk_register(m,b,n,s) ramdisk_register(m,(uint8_t *)b,n,s,0)\n",
            "nuttx/fs/fs.h": "int unregister_blockdriver(const char *);\n",
            "sys/mount.h":
                "#define MS_RDONLY 1\n"
                "int mount(const char *,const char *,const char *,unsigned long,const void *);\n"
                "int umount(const char *);\n",
            "netutils/thttpd.h": "int thttpd_main(int,char **);\n",
            "ws_terminal.h": "int ws_terminal_start(void);\n",
            "wp_romfs.h":
                "#include <stdint.h>\n#include <stddef.h>\n"
                "extern const uint8_t g_webpanel_romfs[];\n"
                "extern const size_t g_webpanel_romfs_size;\n"}
        with tempfile.TemporaryDirectory() as temporary:
            directory = pathlib.Path(temporary)
            for name, text in headers.items():
                path = directory / name
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_text(text)
            source = directory / "mounts.c"
            source.write_text(HARNESS +
                              (ROOT / "webpanel/webpanel_main.c").read_text() + TAIL)
            binary = directory / "mounts"
            subprocess.run(["cc", "-fsanitize=address,undefined", "-g",
                            "-I" + str(directory), "-I" + str(ROOT / "webpanel"),
                            str(source), "-o", str(binary)], check=True)
            for scenario in range(6):
                with self.subTest(scenario=scenario):
                    subprocess.run([str(binary), str(scenario)], check=True,
                                   stdout=subprocess.PIPE, stderr=subprocess.PIPE)


if __name__ == "__main__":
    unittest.main()
