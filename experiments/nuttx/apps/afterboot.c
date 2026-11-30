/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <arch/board/afterboot.h>
#include <arch/board/wifi_boot.h>
#include <errno.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

static bool g_started;

static int worker(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  struct stat st;
  int ret;
  if (lstat(AZ3166_AFTERBOOT_PATH, &st) < 0)
    {
      if (errno == ENOENT)
        {
          puts("afterboot: no startup file; skipped");
          return 0;
        }
      fprintf(stderr, "afterboot: file inspection failed: %d\n", errno);
      return 1;
    }
  if (!S_ISREG(st.st_mode))
    {
      fprintf(stderr, "afterboot: expected a regular NSH script\n");
      return 1;
    }
  if (st.st_size == 0)
    {
      return 0;
    }
  if (chdir(AZ3166_AFTERBOOT_HOME) < 0)
    {
      fprintf(stderr, "afterboot: home directory unavailable: %d\n", errno);
      return 1;
    }

  unsigned int seconds = 0;
  while (az3166_wifi_boot_running() && seconds < 60)
    {
      sleep(1);
      seconds++;
    }
  if (az3166_wifi_boot_running())
    {
      fprintf(stderr, "afterboot: Wi-Fi startup still pending after 60 seconds; "
              "running local script anyway\n");
    }

  puts("afterboot: executing " AZ3166_AFTERBOOT_PATH);
  ret = system("sh \"" AZ3166_AFTERBOOT_PATH "\"");
  if (ret < 0)
    {
      fprintf(stderr, "afterboot: NSH launch/wait failed: %d\n", errno);
      return 1;
    }
  if (!WIFEXITED(ret) || WEXITSTATUS(ret) != 0)
    {
      fprintf(stderr, "afterboot: NSH script failed (wait status %d)\n", ret);
      return 1;
    }
  puts("afterboot: script completed");
  return 0;
}

int az3166_afterboot_start(void)
{
  bool expected = false;
  if (!__atomic_compare_exchange_n(&g_started, &expected, true, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
      return -EALREADY;
    }
  if (task_create("afterboot", 100, 4096, worker, NULL) < 0)
    {
      int ret = -errno;
      __atomic_store_n(&g_started, false, __ATOMIC_RELEASE);
      return ret;
    }
  return 0;
}
