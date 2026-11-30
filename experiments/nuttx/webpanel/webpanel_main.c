/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/drivers/ramdisk.h>
#include <nuttx/fs/fs.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <stdbool.h>
#include "netutils/thttpd.h"
#include "ws_terminal.h"
#include "wp_romfs.h"

#define WWW "/webpanel-www"
#define BIN "/webpanel-bin"
#define ROMDEV "/dev/ram10"

static bool g_started;

static int directory(const char *path)
{
  struct stat st;
  if (mkdir(path, 0700) == 0)
    {
      return 0;
    }
  if (errno != EEXIST || stat(path, &st) < 0)
    {
      return -errno;
    }
  return S_ISDIR(st.st_mode) ? 0 : -ENOTDIR;
}

int main(int argc, char **argv)
{
  struct stat st;
  bool expected = false;
  if (argc != 2 || strcmp(argv[1], "--trusted-lan") != 0)
    {
      fprintf(stderr, "Usage: webpanel --trusted-lan\n"
              "Unauthenticated HTTP/NSH access; trusted LAN only. "
              "Do not expose to the Internet.\n");
      return EXIT_FAILURE;
    }
  if (!__atomic_compare_exchange_n(&g_started, &expected, true, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
      fprintf(stderr, "WebPanel: already started; reset after forced termination\n");
      return EXIT_FAILURE;
    }
  int ret = 0;
  bool device = false;
  bool www = false;
  bool bin = false;
  bool combined = false;
  if (stat("/home/operator", &st) < 0 || !S_ISDIR(st.st_mode))
    {
      fprintf(stderr, "WebPanel: persistent user home is unavailable\n");
      ret = -ENOENT;
      goto failed;
    }
  ret = directory(WWW);
  if (ret == 0)
    {
      ret = directory(BIN);
    }
  if (ret == 0)
    {
      ret = directory(CONFIG_THTTPD_PATH);
    }
  if (ret < 0)
    {
      goto failed;
    }
  ret = romdisk_register(10, g_webpanel_romfs, g_webpanel_romfs_size / 512, 512);
  if (ret < 0)
    {
      goto failed;
    }
  device = true;
  if (mount(ROMDEV, WWW, "romfs", MS_RDONLY, NULL) < 0)
    {
      ret = -errno;
      goto failed;
    }
  www = true;
  if (mount(NULL, BIN, "binfs", MS_RDONLY, NULL) < 0)
    {
      ret = -errno;
      goto failed;
    }
  bin = true;
  if (mount(NULL, CONFIG_THTTPD_PATH, "unionfs", MS_RDONLY,
            "fspath1=" WWW ",prefix1=,fspath2=" BIN ",prefix2=cgi-bin") < 0)
    {
      ret = -errno;
      goto failed;
    }
  www = false;
  bin = false;
  combined = true;
  ret = ws_terminal_start();
  if (ret < 0)
    {
      goto failed;
    }
  printf("WebPanel: manual trusted-LAN HTTP on port 80; WS on port 8080\n");
  char *args[] = {"thttpd", NULL};
  ret = thttpd_main(1, args);
  fprintf(stderr, "WebPanel: HTTP server exited (%d); reset before reuse\n", ret);
  return EXIT_FAILURE;
failed:
  if (combined && umount(CONFIG_THTTPD_PATH) < 0)
    {
      fprintf(stderr, "WebPanel: union cleanup failed: %d\n", errno);
      device = false;
    }
  if (bin && umount(BIN) < 0)
    {
      fprintf(stderr, "WebPanel: BINFS cleanup failed: %d\n", errno);
    }
  if (www && umount(WWW) < 0)
    {
      fprintf(stderr, "WebPanel: ROMFS cleanup failed: %d\n", errno);
      device = false;
    }
  if (device && unregister_blockdriver(ROMDEV) < 0)
    {
      fprintf(stderr, "WebPanel: ROM disk cleanup failed: %d\n", errno);
    }
  fprintf(stderr, "WebPanel: startup failed: %d\n", ret);
  __atomic_store_n(&g_started, false, __ATOMIC_RELEASE);
  return EXIT_FAILURE;
}
