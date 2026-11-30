/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#define main envdisplay_main
#include "apps/envdisplay_main.c"
#undef main

static int busy_left;
static int sensor_error;
static struct az3166_peripheral shown;

int boardctl(unsigned int command, uintptr_t arg)
{
  struct az3166_peripheral *request = (struct az3166_peripheral *)arg;
  assert(command == AZ3166_PERIPHERAL);
  if (busy_left > 0)
    {
      busy_left--;
      errno = EBUSY;
      return -1;
    }
  if (request->operation == AZ3166_SENSOR)
    {
      assert(request->target == AZ3166_HTS221);
      if (sensor_error)
        {
          errno = sensor_error;
          return -1;
        }
      request->reading[0] = 18349;
      request->reading[1] = 51400;
      return 0;
    }
  assert(request->operation == AZ3166_SCREEN_MEDIUM && request->value == 1);
  assert(strlen(request->text) <= AZ3166_SCREEN_MEDIUM_COLUMNS);
  shown = *request;
  return 0;
}

static void check(int32_t mc, int32_t mrh, const char *expected)
{
  char text[AZ3166_SCREEN_COLUMNS + 1];
  envdisplay_format(text, sizeof(text), mc, mrh);
  assert(strcmp(text, expected) == 0);
  assert(strlen(text) <= AZ3166_SCREEN_MEDIUM_COLUMNS);
}

int main(void)
{
  char *bad[] = {"envdisplay", "1"};
  char *junk[] = {"envdisplay", "5s"};
  char *extra[] = {"envdisplay", "5", "6"};

  check(18349, 51400, "18.3C 51.4%RH");
  check(18350, 99999, "18.4C 100.0%RH");
  check(-1250, 0, "-1.3C 0.0%RH");
  check(-40, 5, "0.0C 0.0%RH");
  check(INT32_MIN, INT32_MAX, "T/H out of range");

  assert(update() == 0 && strcmp(shown.text, "18.3C 51.4%RH") == 0);
  busy_left = 3;
  assert(update() == 0 && busy_left == 0);
  busy_left = ENV_BUSY_TRIES;
  assert(update() == -EBUSY && strcmp(shown.text, "sensor error") == 0);
  sensor_error = EIO;
  assert(update() == -EIO && strcmp(shown.text, "sensor error") == 0);

  assert(envdisplay_main(2, bad) == 1);
  assert(envdisplay_main(2, junk) == 1);
  assert(envdisplay_main(3, extra) == 1);
  puts("envdisplay tests passed");
  return 0;
}
