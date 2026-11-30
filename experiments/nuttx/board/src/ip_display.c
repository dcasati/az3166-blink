/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/clock.h>
#include <nuttx/net/net.h>
#include <nuttx/net/netdev.h>
#include <nuttx/wqueue.h>
#include <arch/board/peripherals.h>
#include <sys/boardctl.h>
#include "ip_display.h"
#include <arpa/inet.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <syslog.h>

static struct work_s g_work;
static bool g_started;
static in_addr_t g_previous;
static int g_last_error;

static void report_error(int error)
{
  if (error != 0 && error != g_last_error)
    {
      syslog(LOG_ERR, "AZ3166: IP display update failed: %d\n", error);
    }
  g_last_error = error;
}

static void update_ip(void *arg)
{
  (void)arg;
  struct in_addr address = {0};
  int ret = net_trylock();
  if (ret == 0)
    {
      struct net_driver_s *dev = netdev_findbyname("wlan0");
      if (dev == NULL)
        {
          ret = -ENODEV;
        }
      else
        {
          address.s_addr = dev->d_ipaddr;
        }
      net_unlock();
    }
  if (ret == 0 && address.s_addr != g_previous)
    {
      struct az3166_peripheral request =
        {.operation = AZ3166_SCREEN_MEDIUM, .value = 0};
      char ip[INET_ADDRSTRLEN];
      if (address.s_addr == 0)
        {
          strcpy(request.text, "IP disconnected");
        }
      else if (inet_ntop(AF_INET, &address, ip, sizeof(ip)) == NULL)
        {
          ret = -errno;
        }
      else
        {
          /* "IP " plus at most 15 address characters fits 18 columns. */
          snprintf(request.text, sizeof(request.text), "IP %s", ip);
        }
      if (ret == 0)
        {
          ret = boardctl(AZ3166_PERIPHERAL, (uintptr_t)&request);
          ret = ret < 0 ? -errno : 0;
          if (ret == 0)
            {
              g_previous = address.s_addr;
            }
        }
    }
  report_error(ret);
  ret = work_queue(LPWORK, &g_work, update_ip, NULL, MSEC2TICK(2000));
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: IP display scheduling failed: %d\n", ret);
      __atomic_store_n(&g_started, false, __ATOMIC_RELEASE);
    }
}

int az3166_ip_display_start(void)
{
  bool expected = false;
  if (!__atomic_compare_exchange_n(&g_started, &expected, true, false,
                                    __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
    {
      return -EBUSY;
    }
  int ret = work_queue(LPWORK, &g_work, update_ip, NULL, MSEC2TICK(2000));
  if (ret < 0)
    {
      __atomic_store_n(&g_started, false, __ATOMIC_RELEASE);
    }
  return ret;
}
