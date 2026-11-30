/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_WIFI_STORAGE_H
#define AZ3166_WIFI_STORAGE_H

#include <stddef.h>
#include <stdint.h>

#define WIFI_STORAGE_BASE UINT32_C(0x080e0000)
#define WIFI_STORAGE_SIZE UINT32_C(0x00020000)
#define WIFI_STORAGE_RECORD_SIZE 128

/* Include sys/boardctl.h before using these board-specific commands. */
#define AZ3166_WIFI_SAVE (BOARDIOC_USER + 0)
#define AZ3166_WIFI_LOAD (BOARDIOC_USER + 1)

struct wifi_profile
{
  char ssid[33];
  char passphrase[64];
};

struct wifi_storage
{
  int (*read)(void *arg, size_t offset, void *data, size_t length);
  int (*write)(void *arg, size_t offset, const void *data, size_t length);
  void *arg;
};

void wifi_profile_clear(struct wifi_profile *profile);
int wifi_storage_load(const struct wifi_storage *storage,
                      struct wifi_profile *profile);
int wifi_storage_save(const struct wifi_storage *storage,
                      const struct wifi_profile *profile);

#endif
