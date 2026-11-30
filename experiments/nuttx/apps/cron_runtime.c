/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/sched.h>
#include "cron_runtime.h"
#include "cron_schedule.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <syslog.h>
#include <unistd.h>

static pthread_mutex_t g_lock = PTHREAD_MUTEX_INITIALIZER;
static bool g_running;
static bool g_stop;
static bool g_faulted;
static time_t g_last_minute = -1;

static int read_text(const char *path, char **text, size_t *length)
{
  FILE *file = fopen(path, "rb");
  char *buffer;
  size_t count;
  int ret = 0;

  if (file == NULL)
    {
      return -errno;
    }

  buffer = malloc(CRON_FILE_MAX + 1);
  if (buffer == NULL)
    {
      fclose(file);
      return -ENOMEM;
    }

  count = fread(buffer, 1, CRON_FILE_MAX + 1, file);
  if (ferror(file))
    {
      ret = -EIO;
    }
  else if (count > CRON_FILE_MAX)
    {
      ret = -EFBIG;
    }
  else if (memchr(buffer, '\0', count) != NULL)
    {
      ret = -EINVAL;
    }

  if (fclose(file) != 0 && ret == 0)
    {
      ret = -errno;
    }

  if (ret < 0)
    {
      free(buffer);
      return ret;
    }

  buffer[count] = '\0';
  *text = buffer;
  *length = count;
  return 0;
}

static int parse_table(const char *text, struct cron_job *jobs, int *count)
{
  char line[CRON_LINE_MAX];
  size_t length;
  int number = 0;
  int used = 0;
  int ret;
  struct cron_job job;

  while (*text != '\0')
    {
      number++;
      length = strcspn(text, "\n");
      if (length >= sizeof(line))
        {
          ret = -E2BIG;
          goto invalid;
        }

      memcpy(line, text, length);
      line[length] = '\0';
      ret = cron_parse_line(line, &job);
      if (ret < 0)
        {
          goto invalid;
        }

      if (ret == 0)
        {
          if (used == CRON_MAX_JOBS)
            {
              ret = -E2BIG;
              goto invalid;
            }

          jobs[used++] = job;
        }

      text += length;
      if (*text == '\n')
        {
          text++;
        }
    }

  *count = used;
  return 0;

invalid:
  fprintf(stderr, "crontab: invalid/oversized entry on line %d\n", number);
  return ret;
}

int cron_install(const char *path)
{
  struct cron_job jobs[CRON_MAX_JOBS];
  char *text;
  size_t length;
  size_t written = 0;
  ssize_t amount;
  int count;
  int fd;
  int ret = read_text(path, &text, &length);

  if (ret < 0)
    {
      return ret;
    }

  ret = parse_table(text, jobs, &count);
  if (ret < 0)
    {
      free(text);
      return ret;
    }

  ret = pthread_mutex_lock(&g_lock);
  if (ret != 0)
    {
      free(text);
      return -ret;
    }

  fd = open(CRON_PATH ".new", O_WRONLY | O_CREAT | O_TRUNC, 0600);
  if (fd < 0)
    {
      ret = -errno;
    }
  else
    {
      while (written < length)
        {
          amount = write(fd, text + written, length - written);
          if (amount < 0 && errno == EINTR)
            {
              continue;
            }

          if (amount <= 0)
            {
              ret = amount < 0 ? -errno : -EIO;
              break;
            }

          written += amount;
        }

      if (close(fd) < 0 && ret == 0)
        {
          ret = -errno;
        }

      if (ret == 0 && rename(CRON_PATH ".new", CRON_PATH) < 0)
        {
          ret = -errno;
        }

      if (ret < 0 && unlink(CRON_PATH ".new") < 0)
        {
          syslog(LOG_ERR, "crontab: failed to clean temporary table: %d\n",
                 errno);
        }
    }

  pthread_mutex_unlock(&g_lock);
  free(text);
  if (ret == 0)
    {
      printf("Installed %d UTC jobs (RAM-only; lost on reset)\n", count);
    }

  return ret;
}

int cron_remove(void)
{
  int ret = pthread_mutex_lock(&g_lock);

  if (ret != 0)
    {
      return -ret;
    }

  ret = unlink(CRON_PATH) < 0 ? -errno : 0;
  pthread_mutex_unlock(&g_lock);
  return ret;
}

int cron_list(void)
{
  char *text;
  size_t length;
  int ret = pthread_mutex_lock(&g_lock);

  if (ret != 0)
    {
      return -ret;
    }

  ret = read_text(CRON_PATH, &text, &length);
  pthread_mutex_unlock(&g_lock);
  if (ret == 0)
    {
      if (fwrite(text, 1, length, stdout) != length)
        {
          ret = -EIO;
        }

      free(text);
    }

  return ret;
}

static int stopped(bool *stop)
{
  int ret = pthread_mutex_lock(&g_lock);

  if (ret != 0)
    {
      return -ret;
    }

  *stop = g_stop;
  pthread_mutex_unlock(&g_lock);
  return 0;
}

static int cron_daemon(int argc, char **argv)
{
  struct cron_job jobs[CRON_MAX_JOBS];
  struct timespec now;
  struct tm utc;
  char *text;
  size_t length;
  bool stop = false;
  bool warned_clock = false;
  bool faulted = false;
  bool due;
  int count;
  int ret;
  int i;

  (void)argc;
  (void)argv;
  while ((ret = stopped(&stop)) == 0 && !stop)
    {
      if (clock_gettime(CLOCK_REALTIME, &now) < 0)
        {
          syslog(LOG_ERR, "cron: clock read failed: %d\n", errno);
          sleep(1);
          continue;
        }

      ret = pthread_mutex_lock(&g_lock);
      if (ret != 0)
        {
          ret = -ret;
          break;
        }

      due = cron_new_minute(now.tv_sec, &g_last_minute);
      count = 0;
      if (due)
        {
          ret = read_text(CRON_PATH, &text, &length);
          if (ret == 0)
            {
              ret = parse_table(text, jobs, &count);
              free(text);
            }

          if (ret < 0 && ret != -ENOENT)
            {
              syslog(LOG_ERR, "cron: table read/validation failed: %d\n",
                     ret);
              count = 0;
            }
        }

      pthread_mutex_unlock(&g_lock);
      if (now.tv_sec < (time_t)1577836800 && !warned_clock)
        {
          syslog(LOG_WARNING, "cron: waiting for UTC clock; use date/ntpcstart\n");
          warned_clock = true;
        }

      if (due && gmtime_r(&now.tv_sec, &utc) != NULL)
        {
          for (i = 0; i < count; i++)
            {
              ret = stopped(&stop);
              if (ret < 0 || stop)
                {
                  break;
                }

              if (cron_matches(&jobs[i], &utc))
                {
                  ret = system(jobs[i].command);
                  if (ret < 0)
                    {
                      ret = -errno;
                      faulted = true;
                      goto finished;
                    }

                  if (ret != 0)
                    {
                      syslog(LOG_ERR, "cron: job %d failed: %d\n", i + 1,
                             ret);
                    }
                }
            }
        }

      sleep(1);
    }

finished:
  if (ret < 0)
    {
      syslog(LOG_ERR, "cron: scheduler stopped on runtime failure: %d\n",
             ret);
    }

  ret = pthread_mutex_lock(&g_lock);
  if (ret == 0)
    {
      g_running = false;
      g_faulted = faulted;
      pthread_mutex_unlock(&g_lock);
    }
  else
    {
      syslog(LOG_ERR, "cron: cannot clear running state: %d\n", ret);
    }

  return 0;
}

int cron_control(const char *action)
{
  int ret = pthread_mutex_lock(&g_lock);
  int pid;

  if (ret != 0)
    {
      return -ret;
    }

  if (strcmp(action, "start") == 0)
    {
      if (g_faulted)
        {
          ret = -EIO;
        }
      else if (g_running)
        {
          ret = -EALREADY;
        }
      else
        {
          g_running = true;
          g_stop = false;
          pid = task_create("cron", 100, 8192, cron_daemon, NULL);
          if (pid < 0)
            {
              ret = -errno;
              g_running = false;
            }
        }
    }
  else if (strcmp(action, "stop") == 0)
    {
      g_stop = true;
      puts("Stop requested; any current command must finish first");
    }
  else if (strcmp(action, "status") == 0)
    {
      printf("cron: %s, UTC, %d-job limit, serial execution, no catch-up\n",
             g_faulted ? "faulted (reset required)" :
             g_running ? "running" : "stopped", CRON_MAX_JOBS);
    }
  else
    {
      ret = -EINVAL;
    }

  pthread_mutex_unlock(&g_lock);
  return ret;
}
