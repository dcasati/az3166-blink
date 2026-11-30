/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wifi_associate.h"
#include "secure_input.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  char password[64] = {0};
  size_t length;
  int ret;

  if (argc != 2 || strlen(argv[1]) == 0 || strlen(argv[1]) > 32)
    {
      fprintf(stderr, "Usage: wifi_join SSID (WPA2-PSK/CCMP only)\n");
      return 1;
    }

  ret = read_secret("Wi-Fi passphrase: ", password, sizeof(password));
  length = strlen(password);
  if (ret == 0 && length < 8)
    {
      ret = -EINVAL;
    }

  if (ret == 0)
    {
      ret = wifi_associate(argv[1], password);
    }

  clear_secret(password, sizeof(password));
  if (ret < 0)
    {
      fprintf(stderr, "wifi_join: failed: %s\n", strerror(-ret));
      return 1;
    }

  puts("Association requested, not yet verified; run renew wlan0 and ifconfig");
  return 0;
}
