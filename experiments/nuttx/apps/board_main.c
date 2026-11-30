/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/peripherals.h>
#include <errno.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static const char *const g_led_names[] =
{
  "wifi", "azure", "user", "red", "green", "blue"
};
static const char *const g_sensor_names[] =
{
  "hts221", "lps22hb", "lsm6dsl", "lis2mdl"
};

static int name_index(const char *name, const char *const *names, size_t count)
{
  for (size_t i = 0; i < count; i++)
    {
      if (strcmp(name, names[i]) == 0)
        {
          return i;
        }
    }
  return -1;
}

int main(int argc, char **argv)
{
  struct az3166_peripheral request = {0};
  int target;

  if (argc == 4 && strcmp(argv[1], "led") == 0)
    {
      target = name_index(argv[2], g_led_names, AZ3166_LED_COUNT);
      if (target < 0 ||
          (strcmp(argv[3], "on") != 0 && strcmp(argv[3], "off") != 0))
        {
          goto usage;
        }
      request.operation = AZ3166_LED;
      request.target = target;
      request.value = strcmp(argv[3], "on") == 0;
    }
  else if (argc == 3 && strcmp(argv[1], "screen") == 0 &&
           strcmp(argv[2], "clear") == 0)
    {
      request.operation = AZ3166_SCREEN_CLEAR;
    }
  else if (argc == 5 && strcmp(argv[1], "screen") == 0 &&
           strcmp(argv[2], "text") == 0)
    {
      if (strlen(argv[3]) != 1 || argv[3][0] < '0' || argv[3][0] > '7' ||
          strlen(argv[4]) > AZ3166_SCREEN_COLUMNS)
        {
          goto usage;
        }
      for (size_t i = 0; argv[4][i] != '\0'; i++)
        {
          if ((unsigned char)argv[4][i] < 32 ||
              (unsigned char)argv[4][i] > 126)
            {
              goto usage;
            }
        }
      request.operation = AZ3166_SCREEN_TEXT;
      request.value = argv[3][0] - '0';
      strcpy(request.text, argv[4]);
    }
  else if (argc == 5 && strcmp(argv[1], "screen") == 0 &&
           (strcmp(argv[2], "big") == 0 || strcmp(argv[2], "medium") == 0))
    {
      bool big = strcmp(argv[2], "big") == 0;

      if (strlen(argv[3]) != 1 || argv[3][0] < '0' || argv[3][0] > '3' ||
          strlen(argv[4]) > (big ? AZ3166_SCREEN_LARGE_COLUMNS :
                                   AZ3166_SCREEN_MEDIUM_COLUMNS))
        {
          goto usage;
        }
      for (size_t i = 0; argv[4][i] != '\0'; i++)
        {
          if ((unsigned char)argv[4][i] < 32 ||
              (unsigned char)argv[4][i] > 126)
            {
              goto usage;
            }
        }
      request.operation = big ? AZ3166_SCREEN_LARGE : AZ3166_SCREEN_MEDIUM;
      request.value = argv[3][0] - '0';
      strcpy(request.text, argv[4]);
    }
  else if (argc == 2 && strcmp(argv[1], "buttons") == 0)
    {
      request.operation = AZ3166_BUTTONS;
    }
  else if (argc == 3 && strcmp(argv[1], "sensors") == 0)
    {
      target = name_index(argv[2], g_sensor_names, AZ3166_SENSOR_COUNT);
      if (target < 0)
        {
          goto usage;
        }
      request.operation = AZ3166_SENSOR;
      request.target = target;
    }
  else
    {
      goto usage;
    }

  if (boardctl(AZ3166_PERIPHERAL, (uintptr_t)&request) < 0)
    {
      fprintf(stderr, "board: %s\n", strerror(errno));
      return 1;
    }
  if (request.operation == AZ3166_BUTTONS)
    {
      printf("A=%s B=%s\n",
             request.reading[AZ3166_BUTTON_A] ? "pressed" : "released",
             request.reading[AZ3166_BUTTON_B] ? "pressed" : "released");
    }
  if (request.operation == AZ3166_SENSOR)
    {
      switch (request.target)
        {
          case AZ3166_HTS221:
            printf("HTS221 temperature_mC=%" PRId32 " humidity_milli_pct=%"
                   PRId32 "\n", request.reading[0], request.reading[1]);
            break;
          case AZ3166_LPS22HB:
            printf("LPS22HB pressure_mPa=%" PRId32 " temperature_mC=%"
                   PRId32 "\n", request.reading[0], request.reading[1]);
            break;
          case AZ3166_LSM6DSL:
            printf("LSM6DSL accel_ug=%" PRId32 ",%" PRId32 ",%" PRId32
                   " gyro_udps=%" PRId32 ",%" PRId32 ",%" PRId32 "\n",
                   request.reading[0], request.reading[1], request.reading[2],
                   request.reading[3], request.reading[4], request.reading[5]);
            break;
          default:
            printf("LIS2MDL magnetic_nT=%" PRId32 ",%" PRId32 ",%" PRId32
                   "\n", request.reading[0], request.reading[1],
                   request.reading[2]);
            break;
        }
    }
  return 0;

usage:
  fprintf(stderr,
          "board led {wifi|azure|user|red|green|blue} {on|off}\n"
          "board screen clear\n"
          "board screen text <0..7> \"<0..21 printable ASCII characters>\"\n"
          "board screen big <0..3> \"<0..10 printable ASCII characters>\"\n"
          "board screen medium <0..3> \"<0..18 printable ASCII characters>\"\n"
          "board buttons\n"
          "board sensors {hts221|lps22hb|lsm6dsl|lis2mdl}\n");
  return 1;
}
