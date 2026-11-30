/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wireless/wapi.h"
#include "wifi_associate.h"
#include <string.h>

int wifi_associate(const char *ssid, const char *passphrase)
{
  struct wpa_wconfig_s config = {0};
  config.sta_mode = WAPI_MODE_MANAGED;
  config.auth_wpa = IW_AUTH_WPA_VERSION_WPA2;
  config.cipher_mode = IW_AUTH_CIPHER_CCMP;
  config.alg = WPA_ALG_CCMP;
  config.ifname = "wlan0";
  config.ssid = ssid;
  config.ssidlen = strlen(ssid);
  config.passphrase = passphrase;
  config.phraselen = strlen(passphrase);
  return wpa_driver_wext_associate(&config);
}
