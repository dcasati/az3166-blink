/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <sys/boardctl.h>
#include <arch/board/wifi_storage.h>
#include <arch/board/wifi_boot.h>
#include "secure_input.h"
#include "wifi_associate.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  struct wifi_profile profile = {0};
  int ret;

  if (argc != 1)
    {
      fprintf(stderr, "Usage: wifi_load (run ifup wlan0 first)\n");
      return 1;
    }
  ret = boardctl(AZ3166_WIFI_LOAD, (uintptr_t)&profile) < 0 ? -errno : 0;
  if (ret == 0)
    {
      ret = wifi_associate(profile.ssid, profile.passphrase);
    }
  clear_secret(&profile, sizeof(profile));
  if (ret < 0)
    {
      fprintf(stderr, "wifi_load: failed: %s\n", wifi_storage_error(-ret));
      return 1;
    }
  puts("Saved association requested; run renew wlan0 and ifconfig");
  return 0;
}
