/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <sys/boardctl.h>
#include <arch/board/wifi_storage.h>
#include <arch/board/wifi_boot.h>
#include "secure_input.h"
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  struct wifi_profile profile = {0};
  int ret;

  if (argc != 2 || strlen(argv[1]) == 0 || strlen(argv[1]) > 32)
    {
      fprintf(stderr, "Usage: wifi_save SSID (WPA2-PSK/CCMP only)\n");
      return 1;
    }
  memcpy(profile.ssid, argv[1], strlen(argv[1]));
  ret = read_secret("Wi-Fi passphrase to save: ", profile.passphrase,
                    sizeof(profile.passphrase));
  if (ret == 0 && strlen(profile.passphrase) < 8)
    {
      ret = -EINVAL;
    }
  if (ret == 0 && boardctl(AZ3166_WIFI_SAVE, (uintptr_t)&profile) < 0)
    {
      ret = -errno;
    }
  clear_secret(&profile, sizeof(profile));
  if (ret < 0)
    {
      fprintf(stderr, "wifi_save: %s; settings were not confirmed saved\n",
              wifi_storage_error(-ret));
      return 1;
    }
  puts("Wi-Fi profile saved to internal flash (not an association test)");
  return 0;
}
