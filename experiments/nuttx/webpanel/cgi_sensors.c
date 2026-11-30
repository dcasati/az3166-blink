/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wp_common.h"
#include "sensor_json.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int sensors_main(int argc, char **argv)
{
  static char body[AZ3166_SENSORS_JSON_MAX];
  struct az3166_sensor_snapshot snapshot;
  const char *method = getenv("REQUEST_METHOD");
  int result = 1;

  (void)argc;
  (void)argv;
  if (wp_enter() < 0)
    {
      wp_error(503, "Too many requests");
      return 1;
    }
  if (method == NULL || strcmp(method, "GET") != 0)
    wp_error(405, "GET is required");
  else if (az3166_sensors_read(&snapshot) == 0)
    wp_error(503, "No sensor could be read");
  else if (az3166_sensors_format(&snapshot, body, sizeof(body)) < 0)
    wp_error(500, "Sensor report too large");
  else
    {
      printf("Content-Type: application/json\r\nCache-Control: no-store"
             "\r\n\r\n%s\n", body);
      result = 0;
    }
  wp_leave();
  return result;
}
