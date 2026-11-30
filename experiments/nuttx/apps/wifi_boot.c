/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <arch/board/wifi_boot.h>
#include <sys/boardctl.h>
#include "netutils/netlib.h"
#include "wireless/wapi.h"
#include "wifi_associate.h"
#include <errno.h>
#include <netinet/in.h>
#include <sched.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

static bool g_running;
static int g_phase;
static int g_error;
static const char *const g_names[] =
{
  "idle", "loading profile", "bringing wlan0 up", "associating",
  "waiting for association", "requesting DHCP", "connected", "failed"
};

static void set_phase(enum wifi_boot_phase phase)
{
  __atomic_store_n(&g_phase, phase, __ATOMIC_RELEASE);
}

static int load_profile(struct wifi_profile *profile)
{
  return boardctl(AZ3166_WIFI_LOAD, (uintptr_t)profile) < 0 ? -errno : 0;
}

static int interface_up(void)
{
  return netlib_ifup("wlan0") < 0 ? -errno : 0;
}

static int wait_link(void)
{
  int fd = socket(AF_INET, SOCK_DGRAM, 0);
  int ret = -ETIMEDOUT;
  if (fd < 0)
    {
      return -errno;
    }
  for (int attempt = 0; attempt < 20; attempt++)
    {
      struct ether_addr ap = {0};
      ret = wapi_get_ap(fd, "wlan0", &ap);
      if (ret < 0)
        {
          break;
        }
      const unsigned char empty[6] = {0};
      const unsigned char broadcast[6] = {255, 255, 255, 255, 255, 255};
      if (memcmp(ap.ether_addr_octet, empty, 6) != 0 &&
          memcmp(ap.ether_addr_octet, broadcast, 6) != 0)
        {
          ret = 0;
          break;
        }
      ret = -ETIMEDOUT;
      sleep(1);
    }
  close(fd);
  return ret;
}

static int obtain_dhcp(void)
{
  struct in_addr address = {0};
  int ret = netlib_obtain_ipv4addr("wlan0");
  if (ret < 0)
    {
      return ret == -1 ? -errno : ret;
    }
  if (netlib_get_ipv4addr("wlan0", &address) < 0)
    {
      return -errno;
    }
  return address.s_addr != 0 ? 0 : -EADDRNOTAVAIL;
}

static int worker(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  const struct wifi_boot_ops ops =
    {load_profile, interface_up, wifi_associate, wait_link, obtain_dhcp,
     set_phase};
  int ret = wifi_boot_connect(&ops);
  __atomic_store_n(&g_error, ret, __ATOMIC_RELEASE);
  if (ret < 0)
    {
      fprintf(stderr, "wifi_boot: failed (%d): %s\n", -ret,
              wifi_storage_error(-ret));
    }
  else
    {
      puts("wifi_boot: saved Wi-Fi connected; DHCP configured");
    }
  __atomic_store_n(&g_running, false, __ATOMIC_RELEASE);
  return ret < 0 ? 1 : 0;
}

int az3166_wifi_boot_start(void)
{
  bool expected = false;
  if (!__atomic_compare_exchange_n(&g_running, &expected, true, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
      return -EBUSY;
    }
  __atomic_store_n(&g_error, 0, __ATOMIC_RELEASE);
  set_phase(WIFI_BOOT_LOAD);
  int pid = task_create("wifi_boot", 100, 4096, worker, NULL);
  if (pid < 0)
    {
      int ret = -errno;
      __atomic_store_n(&g_error, ret, __ATOMIC_RELEASE);
      set_phase(WIFI_BOOT_FAILED);
      __atomic_store_n(&g_running, false, __ATOMIC_RELEASE);
      return ret;
    }
  return 0;
}

bool az3166_wifi_boot_running(void)
{
  return __atomic_load_n(&g_running, __ATOMIC_ACQUIRE);
}

void az3166_wifi_boot_status(void)
{
  int phase = __atomic_load_n(&g_phase, __ATOMIC_ACQUIRE);
  int error = __atomic_load_n(&g_error, __ATOMIC_ACQUIRE);
  printf("wifi_boot: %s", g_names[phase]);
  if (error < 0)
    {
      printf(" (%d): %s", -error, wifi_storage_error(-error));
    }
  putchar('\n');
}
