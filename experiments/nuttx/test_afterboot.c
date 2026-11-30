/* SPDX-License-Identifier: Apache-2.0 */
#define _DEFAULT_SOURCE
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char target[512];
static int (*entry)(int, char **);
static int spawn_error;
static int inspect_error;
static int home_error;
static int command_status;
static int commands;
static int waits;
static int pending;
static bool stuck;
static bool in_home;

static int test_lstat(const char *path, struct stat *st)
{
  assert(!strcmp(path, "/home/operator/.afterboot"));
  if (inspect_error)
    {
      errno = inspect_error;
      return -1;
    }
  return lstat(target, st);
}

bool az3166_wifi_boot_running(void)
{
  return pending > 0 || stuck;
}

static unsigned int test_sleep(unsigned int seconds)
{
  assert(seconds == 1);
  waits++;
  if (pending > 0) pending--;
  return 0;
}

static int test_system(const char *command)
{
  assert(in_home);
  assert(!strcmp(command, "sh \"/home/operator/.afterboot\""));
  assert(!az3166_wifi_boot_running() || waits == 60);
  commands++;
  if (command_status < 0) errno = EAGAIN;
  return command_status;
}

static int test_chdir(const char *path)
{
  assert(!strcmp(path, "/home/operator"));
  if (home_error)
    {
      errno = home_error;
      return -1;
    }
  in_home = true;
  return 0;
}

int task_create(const char *name, int priority, int stack,
                int (*worker)(int, char **), char **args)
{
  assert(!strcmp(name, "afterboot") && priority == 100 && stack >= 4096);
  assert(args == NULL);
  if (spawn_error)
    {
      errno = spawn_error;
      return -1;
    }
  entry = worker;
  return 31;
}

#define lstat test_lstat
#define sleep test_sleep
#define system test_system
#define chdir test_chdir
#include "apps/afterboot.c"
#undef lstat
#undef sleep
#undef system
#undef chdir

static void reset(void)
{
  unlink(target);
  rmdir(target);
  g_started = false;
  entry = NULL;
  spawn_error = inspect_error = 0;
  home_error = 0;
  command_status = commands = waits = pending = 0;
  stuck = false;
  in_home = false;
}

static void script(void)
{
  FILE *file = fopen(target, "w");
  assert(file != NULL);
  assert(fputs("echo boot\n", file) >= 0);
  assert(fclose(file) == 0);
}

static int run(void)
{
  assert(az3166_afterboot_start() == 0 && entry != NULL);
  assert(az3166_afterboot_start() == -EALREADY);
  int result = entry(0, NULL);
  assert(az3166_afterboot_start() == -EALREADY);
  return result;
}

int main(int argc, char **argv)
{
  assert(argc == 2);
  snprintf(target, sizeof(target), "%s/.afterboot", argv[1]);
  reset();
  assert(run() == 0 && commands == 0);
  assert(access(target, F_OK) < 0 && errno == ENOENT);
  reset();
  int fd = open(target, O_WRONLY | O_CREAT | O_EXCL, 0600);
  assert(fd >= 0 && close(fd) == 0);
  assert(run() == 0 && commands == 0);
  struct stat st;
  assert(stat(target, &st) == 0 && st.st_size == 0);
  assert((st.st_mode & 0777) == 0600);
  reset(); script(); pending = 3;
  assert(run() == 0 && waits == 3 && commands == 1);
  char contents[32] = {0};
  FILE *file = fopen(target, "r");
  assert(file != NULL && fread(contents, 1, sizeof(contents), file) == 10);
  assert(fclose(file) == 0 && !strcmp(contents, "echo boot\n"));
  reset(); script(); stuck = true;
  assert(run() == 0 && waits == 60 && commands == 1);
  reset(); script();
  assert(run() == 0 && waits == 0 && commands == 1);
  reset(); assert(mkdir(target, 0700) == 0);
  assert(run() == 1 && commands == 0);
  reset(); assert(symlink("/dev/null", target) == 0);
  assert(run() == 1 && commands == 0);
  reset(); script(); inspect_error = EIO;
  assert(run() == 1 && commands == 0);
  reset(); script(); home_error = EACCES;
  assert(run() == 1 && commands == 0);
  reset(); script(); command_status = -1;
  assert(run() == 1 && commands == 1);
  reset(); script(); command_status = 5 << 8;
  assert(run() == 1 && commands == 1);
  reset(); script(); command_status = SIGTERM;
  assert(run() == 1 && commands == 1);
  reset(); spawn_error = EAGAIN;
  assert(az3166_afterboot_start() == -EAGAIN && entry == NULL);
  spawn_error = 0;
  assert(run() == 0 && commands == 0);
  reset();
  puts("Afterboot optional/empty file, preservation, ordering, once-only and failures passed");
  return 0;
}
