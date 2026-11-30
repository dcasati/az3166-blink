/* SPDX-License-Identifier: Apache-2.0 */
#include "apps/cron_runtime.h"
#include "apps/cron_schedule.h"

#include <assert.h>
#include <stdbool.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static bool g_create_fail = true;
static bool g_system_fail;
static int g_commands;
static int (*g_entry)(int, char **);
static time_t g_now = 1577836800;

int cron_test_clock_gettime(clockid_t clock, struct timespec *now)
{
  (void)clock;
  now->tv_sec = g_now;
  now->tv_nsec = 0;
  return 0;
}

unsigned int cron_test_sleep(unsigned int seconds)
{
  (void)seconds;
  return 0;
}

int task_create(const char *name, int priority, int stacksize,
                int (*entry)(int, char **), char * const *argv)
{
  (void)name;
  (void)priority;
  (void)stacksize;
  (void)entry;
  (void)argv;
  if (g_create_fail)
    {
      errno = ENOSYS;
      return -1;
    }

  g_entry = entry;
  return 123;
}

int nsh_system(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  assert(0 && "nsh_system must not be called directly in the daemon");
  return -ENOSYS;
}

int system(const char *command)
{
  assert(strcmp(command, "echo tick") == 0);
  g_commands++;
  if (g_system_fail)
    {
      errno = EIO;
      return -1;
    }

  assert(cron_control("stop") == 0);
  return 0;
}

static void write_input(const char *path, const char *text, size_t size)
{
  FILE *file = fopen(path, "wb");
  assert(file != NULL);
  assert(fwrite(text, 1, size, file) == size);
  assert(fclose(file) == 0);
}

static void assert_preserved(const char *expected)
{
  char buffer[128];
  FILE *file = fopen(CRON_PATH, "rb");
  size_t length = strlen(expected);
  assert(file != NULL);
  assert(fread(buffer, 1, sizeof(buffer), file) == length);
  assert(memcmp(buffer, expected, length) == 0);
  assert(fclose(file) == 0);
}

int main(int argc, char **argv)
{
  const char valid[] = "* * * * * echo tick\n";
  const char invalid[] = "60 * * * * echo bad\n";
  const char nul[] = "* * * * * echo tick\0hidden\n";
  char oversized[CRON_FILE_MAX + 1];
  char many[1024] = "";
  struct stat info;
  int i;

  assert(argc == 2);
  write_input(argv[1], valid, strlen(valid));
  assert(cron_install(argv[1]) == 0);
  assert_preserved(valid);
  assert(stat(CRON_PATH, &info) == 0);
  assert((info.st_mode & 0777) == 0600);

  write_input(argv[1], invalid, strlen(invalid));
  assert(cron_install(argv[1]) == -EINVAL);
  assert_preserved(valid);
  write_input(argv[1], nul, sizeof(nul) - 1);
  assert(cron_install(argv[1]) == -EINVAL);
  assert_preserved(valid);
  memset(oversized, 'x', sizeof(oversized));
  write_input(argv[1], oversized, sizeof(oversized));
  assert(cron_install(argv[1]) == -EFBIG);
  assert_preserved(valid);

  for (i = 0; i <= CRON_MAX_JOBS; i++)
    {
      strcat(many, valid);
    }

  write_input(argv[1], many, strlen(many));
  assert(cron_install(argv[1]) == -E2BIG);
  assert_preserved(valid);

  assert(mkdir(CRON_PATH ".new", 0700) == 0);
  write_input(argv[1], valid, strlen(valid));
  assert(cron_install(argv[1]) < 0);
  assert_preserved(valid);
  assert(rmdir(CRON_PATH ".new") == 0);

  assert(cron_control("start") == -ENOSYS);
  assert(cron_control("start") == -ENOSYS);
  assert(cron_control("unknown") == -EINVAL);

  g_create_fail = false;
  assert(cron_control("start") == 0);
  assert(g_entry != NULL);
  assert(g_entry(0, NULL) == 0);
  assert(g_commands == 1);

  g_now += 60;
  g_system_fail = true;
  assert(cron_control("start") == 0);
  assert(g_entry(0, NULL) == 0);
  assert(g_commands == 2);
  assert(cron_control("start") == -EIO);

  assert(cron_remove() == 0);
  assert(cron_remove() == -ENOENT);
  puts("Crontab preservation, daemon execution and failure-state tests passed");
  return 0;
}
