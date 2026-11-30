/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_SENSOR_JSON_H
#define AZ3166_SENSOR_JSON_H

#include <arch/board/peripherals.h>
#include <stddef.h>

/* Enough for all four sensors at their widest int32 values. */
#define AZ3166_SENSORS_JSON_MAX 512

/* One snapshot: reading[] is valid only where error[i] == 0, else a
 * positive errno.
 */
struct az3166_sensor_snapshot
{
  struct az3166_peripheral sensor[AZ3166_SENSOR_COUNT];
  int error[AZ3166_SENSOR_COUNT];
};

/* Reads every sensor; retries a busy peripheral lock a bounded number of
 * times. Returns the number of sensors that were read successfully.
 */
int az3166_sensors_read(struct az3166_sensor_snapshot *snapshot);

/* Formats a snapshot as one JSON object without floating point.
 * Returns the length, or -ENOSPC (buffer untouched beyond cap) on overflow.
 */
int az3166_sensors_format(const struct az3166_sensor_snapshot *snapshot,
                          char *buffer, size_t cap);

/* Longest -d/-l value; names use only [A-Za-z0-9 _.-], so no escaping. */
#define AZ3166_SENSORS_NAME_MAX 32

int az3166_sensors_name_valid(const char *name);

/* Flat format: {"device","model":"az3166","location","temperature"
 * (HTS221, C, 2 dp),"humidity" (%RH, 2 dp),"pressure" (hPa, 2 dp),
 * "accel" (g, 3 dp),"gyro" (dps, 2 dp),"mag" (gauss, 3 dp)}. Values of a
 * failed sensor are null. Returns the length, -EINVAL for an invalid
 * name, or -ENOSPC on overflow.
 */
int az3166_sensors_format_flat(const struct az3166_sensor_snapshot *snapshot,
                               const char *device, const char *location,
                               char *buffer, size_t cap);

#endif
