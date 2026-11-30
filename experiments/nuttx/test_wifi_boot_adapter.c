/* SPDX-License-Identifier: Apache-2.0 */
#define socket boot_socket
#define close boot_close
#define sleep boot_sleep
#define boardctl boot_boardctl
#include "apps/wifi_boot.c"
#undef socket
#undef close
#undef sleep
#undef boardctl
#include <assert.h>

static int start_error;
static int load_error;
static int up_error;
static int association_error;
static int dhcp_error;
static int link_never;
static int address_missing;
static int polls;
static int ups;
static int dhcps;
static int sockets;
static int closes;
static int (*entry)(int, char **);

pid_t task_create(const char *name, int priority, int stack,
                  int (*main)(int, char **), char *const argv[])
{
  assert(strcmp(name, "wifi_boot") == 0 && priority == 100 && stack >= 4096);
  assert(argv == NULL);
  if (start_error)
    {
      errno = EAGAIN;
      return -1;
    }
  entry = main;
  return 42;
}

int boot_boardctl(unsigned int command, uintptr_t argument)
{
  assert(command == AZ3166_WIFI_LOAD);
  if (load_error)
    {
      errno = load_error;
      return -1;
    }
  struct wifi_profile *profile = (struct wifi_profile *)argument;
  strcpy(profile->ssid, "test-network");
  strcpy(profile->passphrase, "private-test-passphrase");
  return 0;
}

int netlib_ifup(const char *name)
{
  assert(strcmp(name, "wlan0") == 0);
  ups++;
  if (up_error)
    {
      errno = EIO;
      return -1;
    }
  return 0;
}

int wifi_associate(const char *ssid, const char *secret)
{
  assert(strcmp(ssid, "test-network") == 0);
  assert(strcmp(secret, "private-test-passphrase") == 0);
  return association_error;
}

int boot_socket(int family, int type, int protocol)
{
  assert(family == AF_INET && type == SOCK_DGRAM && protocol == 0);
  sockets++;
  return 17;
}

int boot_close(int fd)
{
  assert(fd == 17);
  closes++;
  return 0;
}

unsigned int boot_sleep(unsigned int seconds)
{
  assert(seconds == 1);
  return 0;
}

int wapi_get_ap(int fd, const char *name, struct ether_addr *ap)
{
  assert(fd == 17 && strcmp(name, "wlan0") == 0);
  polls++;
  if (!link_never && polls >= 3)
    {
      ap->ether_addr_octet[0] = 2;
    }
  return 0;
}

int netlib_obtain_ipv4addr(const char *name)
{
  assert(strcmp(name, "wlan0") == 0 && polls >= 3);
  dhcps++;
  return dhcp_error;
}

int netlib_get_ipv4addr(const char *name, struct in_addr *address)
{
  assert(strcmp(name, "wlan0") == 0);
  address->s_addr = address_missing ? 0 : 1;
  return 0;
}

static void run(int error)
{
  polls = ups = dhcps = sockets = closes = 0;
  assert(az3166_wifi_boot_start() == 0);
  assert(az3166_wifi_boot_start() == -EBUSY);
  assert(entry(0, NULL) == (error ? 1 : 0));
  assert(g_error == -error);
  assert(sockets == closes);
  assert(!g_running);
  az3166_wifi_boot_status();
}

int main(void)
{
  start_error = 1;
  assert(az3166_wifi_boot_start() == -EAGAIN && !g_running);
  start_error = 0;
  load_error = EBADMSG;
  run(EBADMSG);
  assert(ups == 0 && dhcps == 0 && sockets == 0);
  load_error = ENOENT;
  run(ENOENT);
  assert(ups == 0 && dhcps == 0);
  load_error = 0;
  up_error = 1;
  run(EIO);
  assert(dhcps == 0 && sockets == 0);
  up_error = 0;
  association_error = -EIO;
  run(EIO);
  assert(sockets == 0);
  association_error = 0;
  link_never = 1;
  run(ETIMEDOUT);
  assert(polls == 20 && dhcps == 0);
  link_never = 0;
  dhcp_error = -EIO;
  run(EIO);
  assert(dhcps == 1);
  dhcp_error = 0;
  address_missing = 1;
  run(EADDRNOTAVAIL);
  address_missing = 0;
  run(0);
  assert(g_phase == WIFI_BOOT_READY && dhcps == 1);
  puts("Wi-Fi boot adapter: start failure, serialization, storage refusal, link deadline, DHCP failure and success pass");
  return 0;
}
