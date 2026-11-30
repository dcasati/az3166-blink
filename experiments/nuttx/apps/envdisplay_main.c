/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/peripherals.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define ENV_ROW 1
#define ENV_DEFAULT_SECONDS 30
#define ENV_BUSY_TRIES 10

/* Formats milli-units with one rounded decimal, e.g. -1250 -> "-1.3". */
static void tenths(char *out, size_t size, int32_t milli)
{
  int64_t value = milli;
  int64_t magnitude = (value < 0 ? -value : value) + 50;

  snprintf(out, size, "%s%" PRId64 ".%" PRId64,
           value < 0 && magnitude >= 100 ? "-" : "",
           magnitude / 1000, magnitude / 100 % 10);
}

static void envdisplay_format(char *text, size_t size, int32_t mc, int32_t mrh)
{
  char t[16];
  char h[16];
  int length;

  tenths(t, sizeof(t), mc);
  tenths(h, sizeof(h), mrh);
  length = snprintf(text, size, "%sC %s%%RH", t, h);
  if (length < 0 || length > AZ3166_SCREEN_MEDIUM_COLUMNS ||
      (size_t)length >= size)
    {
      snprintf(text, size, "T/H out of range");
    }
}

/* Large mode: temperature and humidity on separate 10-column rows. */
static void envdisplay_format_large(char *t, char *h, size_t size,
                                    int32_t mc, int32_t mrh)
{
  char value[16];

  tenths(value, sizeof(value), mc);
  if (snprintf(t, size, "%sC", value) > AZ3166_SCREEN_LARGE_COLUMNS)
    {
      snprintf(t, size, "T range");
    }
  tenths(value, sizeof(value), mrh);
  if (snprintf(h, size, "%s%%RH", value) > AZ3166_SCREEN_LARGE_COLUMNS)
    {
      snprintf(h, size, "RH range");
    }
}

/* The peripheral lock is shared with mqttsensors and the WebPanel; a busy
 * result is retried briefly rather than treated as a failure.
 */
static int request_retry(struct az3166_peripheral *request)
{
  for (int i = 0; i < ENV_BUSY_TRIES; i++)
    {
      if (boardctl(AZ3166_PERIPHERAL, (uintptr_t)request) == 0)
        {
          return 0;
        }
      if (errno != EBUSY)
        {
          return -errno;
        }
      usleep(100000);
    }
  return -EBUSY;
}

static int update(bool large)
{
  struct az3166_peripheral sensor = {.operation = AZ3166_SENSOR,
                                     .target = AZ3166_HTS221};
  struct az3166_peripheral top = {.operation = AZ3166_SCREEN_MEDIUM,
                                  .value = ENV_ROW};
  struct az3166_peripheral bottom = {.operation = AZ3166_SCREEN_LARGE,
                                     .value = ENV_ROW + 1};
  int ret = request_retry(&sensor);
  int shown;

  if (large)
    {
      top.operation = AZ3166_SCREEN_LARGE;
      if (ret < 0)
        {
          strcpy(top.text, "sensor");
          strcpy(bottom.text, "error");
        }
      else
        {
          envdisplay_format_large(top.text, bottom.text, sizeof(top.text),
                                  sensor.reading[0], sensor.reading[1]);
        }
    }
  else if (ret < 0)
    {
      strcpy(top.text, "sensor error");
    }
  else
    {
      envdisplay_format(top.text, sizeof(top.text),
                        sensor.reading[0], sensor.reading[1]);
    }
  shown = request_retry(&top);
  if (shown == 0 && large)
    {
      shown = request_retry(&bottom);
    }
  return ret < 0 ? ret : shown;
}

int main(int argc, char **argv)
{
  long seconds = ENV_DEFAULT_SECONDS;
  bool large = false;
  int last = 0;
  int arg = 1;

  if (arg < argc && strcmp(argv[arg], "-l") == 0)
    {
      large = true;
      arg++;
    }
  if (argc - arg > 1)
    {
      goto usage;
    }
  if (arg < argc)
    {
      char *end;

      errno = 0;
      seconds = strtol(argv[arg], &end, 10);
      if (errno != 0 || end == argv[1] || *end != '\0' ||
          seconds < 2 || seconds > 3600)
        {
          goto usage;
        }
    }
  if (large)
    {
      printf("envdisplay: HTS221 on large OLED rows %d-%d every %lds\n",
             ENV_ROW, ENV_ROW + 1, seconds);
    }
  else
    {
      printf("envdisplay: HTS221 on medium OLED row %d every %lds\n",
             ENV_ROW, seconds);
    }
  for (; ; )
    {
      int ret = update(large);

      /* Log only changes in status so a persistent fault cannot flood. */
      if (ret != last)
        {
          if (ret < 0)
            {
              fprintf(stderr, "envdisplay: update failed: %d\n", ret);
            }
          else
            {
              printf("envdisplay: updates resumed\n");
            }
          last = ret;
        }
      sleep(seconds);
    }

usage:
  fprintf(stderr, "usage: envdisplay [-l] [seconds]  (2..3600, default %d)\n"
          "  shows HTS221 temperature/humidity on medium OLED row %d;\n"
          "  -l uses the large font: temperature row %d, humidity row %d\n",
          ENV_DEFAULT_SECONDS, ENV_ROW, ENV_ROW, ENV_ROW + 1);
  return 1;
}
