/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_boot.h>
#include <errno.h>
#include <string.h>

const char *wifi_storage_error(int error)
{
  switch (error)
    {
      case EBADMSG:
        return "Wi-Fi journal is foreign/corrupt; initialization requires a "
               "backed-up sector-11 erase";
      case EBUSY:
        return "Wi-Fi journal sector contains other data; not erased";
      case ENOENT:
        return "no saved Wi-Fi profile; run wifi_save SSID";
      case ENOSPC:
        return "Wi-Fi journal is full; no automatic erase";
      default:
        return strerror(error);
    }
}
