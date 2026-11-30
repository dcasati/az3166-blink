/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_boot.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  if (argc == 2 && strcmp(argv[1], "status") == 0)
    {
      az3166_wifi_boot_status();
      return 0;
    }
  if (argc == 2 && strcmp(argv[1], "start") == 0)
    {
      int ret = az3166_wifi_boot_start();
      if (ret < 0)
        {
          fprintf(stderr, "wifi_boot: start failed (%d): %s\n", -ret,
                  wifi_storage_error(-ret));
          return 1;
        }
      puts("wifi_boot: background connection started");
      return 0;
    }
  fprintf(stderr, "Usage: wifi_boot {start|status}\n");
  return 1;
}
