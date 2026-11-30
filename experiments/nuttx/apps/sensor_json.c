/* SPDX-License-Identifier: Apache-2.0 */
#include "sensor_json.h"

#include <errno.h>
#include <inttypes.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/boardctl.h>
#include <unistd.h>

#define BUSY_RETRIES 10
#define BUSY_DELAY_US 20000

struct writer
{
  char *buffer;
  size_t cap;
  size_t length;
  int overflow;
};

static void put(struct writer *w, const char *format, ...)
{
  va_list ap;
  int n;

  if (w->overflow)
    {
      return;
    }
  va_start(ap, format);
  n = vsnprintf(w->buffer + w->length, w->cap - w->length, format, ap);
  va_end(ap);
  if (n < 0 || (size_t)n >= w->cap - w->length)
    {
      w->overflow = 1;
      return;
    }
  w->length += n;
}

/* Prints value/divisor with 1..3 decimals, rounded half away from zero.
 * divisor must be a multiple of 10^decimals.
 */
static void put_decimals(struct writer *w, int64_t value, int64_t divisor,
                         int decimals)
{
  int64_t base = decimals == 1 ? 10 : decimals == 2 ? 100 : 1000;
  int64_t unit = divisor / base;
  int64_t scaled;
  uint64_t magnitude;

  scaled = (value + (value < 0 ? -unit / 2 : unit / 2)) / unit;
  magnitude = scaled < 0 ? (uint64_t)-scaled : (uint64_t)scaled;
  put(w, "%s%" PRIu64 ".%0*" PRIu64, scaled < 0 ? "-" : "",
      magnitude / base, decimals, magnitude % base);
}

static void put_fixed(struct writer *w, int64_t value, int64_t divisor)
{
  put_decimals(w, value, divisor, 3);
}

static void put_vector(struct writer *w, const char *name,
                       const int32_t *axis, int64_t divisor)
{
  int i;

  put(w, "\"%s\":[", name);
  for (i = 0; i < 3; i++)
    {
      put(w, i ? "," : "");
      put_fixed(w, axis[i], divisor);
    }
  put(w, "]");
}

int az3166_sensors_read(struct az3166_sensor_snapshot *snapshot)
{
  int target;
  int attempt;
  int count = 0;

  memset(snapshot, 0, sizeof(*snapshot));
  for (target = 0; target < AZ3166_SENSOR_COUNT; target++)
    {
      struct az3166_peripheral *request = &snapshot->sensor[target];

      for (attempt = 0; ; attempt++)
        {
          memset(request, 0, sizeof(*request));
          request->operation = AZ3166_SENSOR;
          request->target = target;
          if (boardctl(AZ3166_PERIPHERAL, (uintptr_t)request) >= 0)
            {
              snapshot->error[target] = 0;
              count++;
              break;
            }
          snapshot->error[target] = errno > 0 ? errno : EIO;
          if (snapshot->error[target] != EBUSY || attempt + 1 >= BUSY_RETRIES)
            {
              memset(request->reading, 0, sizeof(request->reading));
              break;
            }
          usleep(BUSY_DELAY_US);
        }
    }
  return count;
}

int az3166_sensors_format(const struct az3166_sensor_snapshot *snapshot,
                          char *buffer, size_t cap)
{
  static const char *const names[AZ3166_SENSOR_COUNT] =
  {
    "hts221", "lps22hb", "lsm6dsl", "lis2mdl"
  };

  struct writer w = { buffer, cap, 0, cap == 0 };
  int target;

  put(&w, "{");
  for (target = 0; target < AZ3166_SENSOR_COUNT; target++)
    {
      const int32_t *r = snapshot->sensor[target].reading;

      put(&w, "%s\"%s\":{", target ? "," : "", names[target]);
      if (snapshot->error[target] != 0)
        {
          put(&w, "\"error\":%d}", snapshot->error[target]);
          continue;
        }
      switch (target)
        {
          case AZ3166_HTS221:
            put(&w, "\"temperature_c\":");
            put_fixed(&w, r[0], 1000);
            put(&w, ",\"humidity_pct\":");
            put_fixed(&w, r[1], 1000);
            break;
          case AZ3166_LPS22HB:
            put(&w, "\"pressure_hpa\":");
            put_fixed(&w, r[0], 100000);
            put(&w, ",\"temperature_c\":");
            put_fixed(&w, r[1], 1000);
            break;
          case AZ3166_LSM6DSL:
            put_vector(&w, "accel_g", r, 1000000);
            put(&w, ",");
            put_vector(&w, "gyro_dps", r + 3, 1000000);
            break;
          default:
            put_vector(&w, "magnetic_ut", r, 1000);
            break;
        }
      put(&w, "}");
    }
  put(&w, "}");
  if (w.overflow)
    {
      return -ENOSPC;
    }
  return (int)w.length;
}

/* Writes ,"name":value or ,"name":null when the source sensor failed. */
static void put_flat(struct writer *w, const char *name, int error,
                     int64_t value, int64_t divisor, int decimals)
{
  put(w, ",\"%s\":", name);
  if (error != 0)
    {
      put(w, "null");
      return;
    }
  put_decimals(w, value, divisor, decimals);
}

static void put_xyz(struct writer *w, const char *name, int error,
                    const int32_t *axis, int64_t divisor, int decimals)
{
  static const char axes[] = "xyz";
  int i;

  put(w, ",\"%s\":", name);
  if (error != 0)
    {
      put(w, "null");
      return;
    }
  put(w, "{");
  for (i = 0; i < 3; i++)
    {
      put(w, "%s\"%c\":", i ? "," : "", axes[i]);
      put_decimals(w, axis[i], divisor, decimals);
    }
  put(w, "}");
}

int az3166_sensors_name_valid(const char *name)
{
  size_t length;

  if (name == NULL)
    {
      return 0;
    }
  length = strlen(name);
  if (length < 1 || length > AZ3166_SENSORS_NAME_MAX)
    {
      return 0;
    }
  return strspn(name, "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz"
                      "0123456789 _.-") == length;
}

int az3166_sensors_format_flat(const struct az3166_sensor_snapshot *snapshot,
                               const char *device, const char *location,
                               char *buffer, size_t cap)
{
  const int32_t *hts = snapshot->sensor[AZ3166_HTS221].reading;
  const int32_t *lps = snapshot->sensor[AZ3166_LPS22HB].reading;
  const int32_t *imu = snapshot->sensor[AZ3166_LSM6DSL].reading;
  const int32_t *mag = snapshot->sensor[AZ3166_LIS2MDL].reading;
  const int *error = snapshot->error;
  struct writer w = { buffer, cap, 0, cap == 0 };

  if (!az3166_sensors_name_valid(device) ||
      !az3166_sensors_name_valid(location))
    {
      return -EINVAL;
    }

  put(&w, "{\"device\":\"%s\",\"model\":\"az3166\",\"location\":\"%s\"",
      device, location);
  put_flat(&w, "temperature", error[AZ3166_HTS221], hts[0], 1000, 2);
  put_flat(&w, "humidity", error[AZ3166_HTS221], hts[1], 1000, 2);
  put_flat(&w, "pressure", error[AZ3166_LPS22HB], lps[0], 100000, 2);
  put_xyz(&w, "accel", error[AZ3166_LSM6DSL], imu, 1000000, 3);
  put_xyz(&w, "gyro", error[AZ3166_LSM6DSL], imu + 3, 1000000, 2);

  /* LIS2MDL reading is nT; 1 gauss = 100000 nT. */
  put_xyz(&w, "mag", error[AZ3166_LIS2MDL], mag, 100000, 3);
  put(&w, "}");
  if (w.overflow)
    {
      return -ENOSPC;
    }
  return (int)w.length;
}
