/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_boot.h>
#include <errno.h>
#include <string.h>

int wifi_boot_connect(const struct wifi_boot_ops *ops)
{
  struct wifi_profile profile = {0};
  int ret;

  ops->phase(WIFI_BOOT_LOAD);
  ret = ops->load(&profile);
  if (ret < 0)
    {
      goto out;
    }
  if (strnlen(profile.ssid, sizeof(profile.ssid)) == 0 ||
      strnlen(profile.ssid, sizeof(profile.ssid)) > 32 ||
      strnlen(profile.passphrase, sizeof(profile.passphrase)) < 8 ||
      strnlen(profile.passphrase, sizeof(profile.passphrase)) > 63)
    {
      ret = -EBADMSG;
      goto out;
    }
  ops->phase(WIFI_BOOT_IFUP);
  ret = ops->ifup();
  if (ret < 0)
    {
      goto out;
    }
  ops->phase(WIFI_BOOT_ASSOCIATE);
  ret = ops->associate(profile.ssid, profile.passphrase);
  wifi_profile_clear(&profile);
  if (ret < 0)
    {
      goto out;
    }
  ops->phase(WIFI_BOOT_WAIT);
  ret = ops->wait_link();
  if (ret < 0)
    {
      goto out;
    }
  ops->phase(WIFI_BOOT_DHCP);
  ret = ops->dhcp();
out:
  wifi_profile_clear(&profile);
  ops->phase(ret < 0 ? WIFI_BOOT_FAILED : WIFI_BOOT_READY);
  return ret;
}
