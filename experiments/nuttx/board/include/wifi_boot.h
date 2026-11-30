/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_WIFI_BOOT_H
#define AZ3166_WIFI_BOOT_H
#include <arch/board/wifi_storage.h>
#include <stdbool.h>

enum wifi_boot_phase
{
  WIFI_BOOT_IDLE, WIFI_BOOT_LOAD, WIFI_BOOT_IFUP, WIFI_BOOT_ASSOCIATE,
  WIFI_BOOT_WAIT, WIFI_BOOT_DHCP, WIFI_BOOT_READY, WIFI_BOOT_FAILED
};

struct wifi_boot_ops
{
  int (*load)(struct wifi_profile *);
  int (*ifup)(void);
  int (*associate)(const char *, const char *);
  int (*wait_link)(void);
  int (*dhcp)(void);
  void (*phase)(enum wifi_boot_phase);
};

int wifi_boot_connect(const struct wifi_boot_ops *ops);
int az3166_wifi_boot_start(void);
bool az3166_wifi_boot_running(void);
void az3166_wifi_boot_status(void);
const char *wifi_storage_error(int error);
#endif
