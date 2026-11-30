/* SPDX-License-Identifier: Apache-2.0 */
#include "apps/sensor_json.h"

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
  __FILE__, __LINE__, #x); return 1; } } while (0)

static int g_calls;
static int g_busy;      /* EBUSY results before success, per sensor */
static int g_fail = -1; /* sensor that fails with EIO */

int boardctl(unsigned int cmd, uintptr_t arg)
{
  struct az3166_peripheral *r = (struct az3166_peripheral *)arg;
  static int busy_left = -1;
  static int last = -1;

  g_calls++;
  if (cmd != AZ3166_PERIPHERAL || r->operation != AZ3166_SENSOR)
    {
      errno = EINVAL;
      return -1;
    }
  if (r->target != last)
    {
      last = r->target;
      busy_left = g_busy;
    }
  if (busy_left-- > 0)
    {
      r->reading[0] = 99; /* must not leak into a failed snapshot */
      errno = EBUSY;
      return -1;
    }
  if (r->target == g_fail)
    {
      errno = EIO;
      return -1;
    }
  for (int i = 0; i < 6; i++)
    {
      r->reading[i] = (r->target + 1) * 1000 + i;
    }
  return 0;
}

static const char *format(const struct az3166_sensor_snapshot *s)
{
  static char out[AZ3166_SENSORS_JSON_MAX];
  return az3166_sensors_format(s, out, sizeof(out)) < 0 ? NULL : out;
}

int main(void)
{
  struct az3166_sensor_snapshot s;
  char small[16];
  const char *json;

  memset(&s, 0, sizeof(s));
  s.sensor[AZ3166_HTS221].reading[0] = 23456;
  s.sensor[AZ3166_HTS221].reading[1] = 45678;
  s.sensor[AZ3166_LPS22HB].reading[0] = 101325049; /* mPa */
  s.sensor[AZ3166_LPS22HB].reading[1] = -1500;
  s.sensor[AZ3166_LSM6DSL].reading[0] = -1500;     /* ug: rounds away */
  s.sensor[AZ3166_LSM6DSL].reading[1] = 1000000;
  s.sensor[AZ3166_LSM6DSL].reading[2] = INT32_MIN;
  s.sensor[AZ3166_LSM6DSL].reading[3] = 499;
  s.sensor[AZ3166_LSM6DSL].reading[4] = 500;
  s.sensor[AZ3166_LSM6DSL].reading[5] = INT32_MAX;
  s.sensor[AZ3166_LIS2MDL].reading[0] = 1;
  s.sensor[AZ3166_LIS2MDL].reading[1] = -999;
  s.sensor[AZ3166_LIS2MDL].reading[2] = 48000;
  json = format(&s);
  CHECK(json != NULL);
  CHECK(strcmp(json,
    "{\"hts221\":{\"temperature_c\":23.456,\"humidity_pct\":45.678},"
    "\"lps22hb\":{\"pressure_hpa\":1013.250,\"temperature_c\":-1.500},"
    "\"lsm6dsl\":{\"accel_g\":[-0.002,1.000,-2147.484],"
    "\"gyro_dps\":[0.000,0.001,2147.484]},"
    "\"lis2mdl\":{\"magnetic_ut\":[0.001,-0.999,48.000]}}") == 0);

  {
    static char flat[AZ3166_SENSORS_JSON_MAX];
    char name[AZ3166_SENSORS_NAME_MAX + 2];

    CHECK(az3166_sensors_format_flat(&s, "MasterSuite", "Master Suite",
                                     flat, sizeof(flat)) > 0);
    CHECK(strcmp(flat,
      "{\"device\":\"MasterSuite\",\"model\":\"az3166\","
      "\"location\":\"Master Suite\",\"temperature\":23.46,"
      "\"humidity\":45.68,\"pressure\":1013.25,"
      "\"accel\":{\"x\":-0.002,\"y\":1.000,\"z\":-2147.484},"
      "\"gyro\":{\"x\":0.00,\"y\":0.00,\"z\":2147.48},"
      "\"mag\":{\"x\":0.000,\"y\":-0.010,\"z\":0.480}}") == 0);

    /* Names are embedded unescaped, so anything outside the set fails. */
    CHECK(az3166_sensors_format_flat(&s, "a\"b", "x", flat,
                                     sizeof(flat)) == -EINVAL);
    CHECK(az3166_sensors_format_flat(&s, "a", "", flat,
                                     sizeof(flat)) == -EINVAL);
    CHECK(az3166_sensors_format_flat(&s, "a", "x\\", flat,
                                     sizeof(flat)) == -EINVAL);
    CHECK(az3166_sensors_format_flat(&s, NULL, "x", flat,
                                     sizeof(flat)) == -EINVAL);
    memset(name, 'n', sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    CHECK(!az3166_sensors_name_valid(name));
    name[AZ3166_SENSORS_NAME_MAX] = '\0';
    CHECK(az3166_sensors_name_valid(name));
    CHECK(az3166_sensors_format_flat(&s, name, name, flat,
                                     sizeof(flat)) > 0);
    CHECK(az3166_sensors_format_flat(&s, "a", "b", small,
                                     sizeof(small)) == -ENOSPC);

    s.error[AZ3166_HTS221] = EIO;
    s.error[AZ3166_LIS2MDL] = EBUSY;
    CHECK(az3166_sensors_format_flat(&s, "a", "b", flat, sizeof(flat)) > 0);
    CHECK(strstr(flat, "\"temperature\":null,\"humidity\":null,"
                       "\"pressure\":1013.25,") != NULL);
    CHECK(strstr(flat, "\"mag\":null}") != NULL);
    s.error[AZ3166_HTS221] = 0;
    s.error[AZ3166_LIS2MDL] = 0;
  }

  s.error[AZ3166_LPS22HB] = EIO;
  json = format(&s);
  CHECK(json != NULL && strstr(json, "\"lps22hb\":{\"error\":5}") != NULL);
  CHECK(az3166_sensors_format(&s, small, sizeof(small)) == -ENOSPC);
  CHECK(az3166_sensors_format(&s, small, 0) == -ENOSPC);

  /* Busy lock: retried, then succeeds without stale data. */
  g_busy = 3;
  g_calls = 0;
  CHECK(az3166_sensors_read(&s) == AZ3166_SENSOR_COUNT);
  CHECK(g_calls == 4 * AZ3166_SENSOR_COUNT);
  CHECK(s.sensor[AZ3166_LIS2MDL].reading[2] == 4002);

  /* Permanently busy: bounded attempts, error reported, readings zero. */
  g_busy = 1000;
  g_calls = 0;
  CHECK(az3166_sensors_read(&s) == 0);
  CHECK(g_calls == 10 * AZ3166_SENSOR_COUNT);
  for (int i = 0; i < AZ3166_SENSOR_COUNT; i++)
    {
      CHECK(s.error[i] == EBUSY && s.sensor[i].reading[0] == 0);
    }

  /* A hard failure is not retried and does not hide the others. */
  g_busy = 0;
  g_fail = AZ3166_LSM6DSL;
  g_calls = 0;
  CHECK(az3166_sensors_read(&s) == AZ3166_SENSOR_COUNT - 1);
  CHECK(g_calls == AZ3166_SENSOR_COUNT);
  CHECK(s.error[AZ3166_LSM6DSL] == EIO && s.error[AZ3166_HTS221] == 0);
  puts("ok");
  return 0;
}
