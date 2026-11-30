/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdarg.h>
#include <stdlib.h>
#include "board/src/ip_display.c"

static worker_t queued;
static uint32_t lease;
static int read_error;
static int display_error;
static int scheduling_error;
static int writes;
static int errors;
static struct az3166_peripheral displayed;
static struct net_driver_s device;
static bool locked;
static bool device_missing;

int work_queue(int queue, struct work_s *work, worker_t worker, void *arg,
               uint32_t delay)
{
  assert(queue == LPWORK && work == &g_work && arg == NULL && delay > 0);
  if (scheduling_error)
    {
      return -EIO;
    }
  queued = worker;
  return 0;
}

int net_trylock(void)
{
  assert(!locked);
  if (read_error)
    {
      return -EBUSY;
    }
  locked = true;
  return 0;
}

void net_unlock(void)
{
  assert(locked);
  locked = false;
}

struct net_driver_s *netdev_findbyname(const char *name)
{
  assert(locked && strcmp(name, "wlan0") == 0);
  if (device_missing)
    {
      return NULL;
    }
  device.d_ipaddr = lease;
  return &device;
}

int boardctl(unsigned int command, uintptr_t argument)
{
  const struct az3166_peripheral *request = (const void *)argument;
  assert(command == AZ3166_PERIPHERAL);
  assert(!locked);
  assert(request->operation == AZ3166_SCREEN_MEDIUM && request->value == 0);
  assert(memchr(request->text, 0, sizeof(request->text)) != NULL);
  if (display_error)
    {
      errno = EIO;
      return -1;
    }
  writes++;
  displayed = *request;
  return 0;
}

void syslog(int priority, const char *format, ...)
{
  assert(priority == LOG_ERR);
  va_list args;
  va_start(args, format);
  int error = va_arg(args, int);
  va_end(args);
  assert(error < 0);
  errors++;
}

static void tick(void)
{
  assert(queued != NULL);
  worker_t callback = queued;
  queued = NULL;
  callback(NULL);
}

int main(void)
{
  assert(az3166_ip_display_start() == 0);
  assert(az3166_ip_display_start() == -EBUSY);
  tick();
  assert(writes == 0 && queued != NULL && errors == 0);
  lease = inet_addr("192.168.100.123");
  tick();
  assert(writes == 1 && strcmp(displayed.text, "IP 192.168.100.123") == 0);
  tick();
  assert(writes == 1);
  lease = inet_addr("255.255.255.254");
  display_error = 1;
  tick();
  assert(writes == 1 && errors == 1);
  tick();
  assert(writes == 1 && errors == 1);
  display_error = 0;
  tick();
  assert(writes == 2 && strcmp(displayed.text, "IP 255.255.255.254") == 0);
  assert(errors == 1);
  read_error = 1;
  tick();
  tick();
  assert(writes == 2 && errors == 2);
  read_error = 0;
  lease = 0;
  tick();
  assert(writes == 3 && strcmp(displayed.text, "IP disconnected") == 0);
  assert(errors == 2);
  tick();
  assert(writes == 3);
  scheduling_error = 1;
  tick();
  assert(errors == 3 && queued == NULL);
  assert(az3166_ip_display_start() == -EIO);
  scheduling_error = 0;
  assert(az3166_ip_display_start() == 0);
  lease = inet_addr("10.2.3.4");
  tick();
  assert(writes == 4 && strcmp(displayed.text, "IP 10.2.3.4") == 0);
  device_missing = true;
  tick();
  tick();
  assert(writes == 4 && errors == 4 && !locked);
  device_missing = false;
  tick();
  assert(writes == 4 && errors == 4);
  puts("OLED IPv4 acquisition, renewal, retry, disconnect and queue failure passed");
  return 0;
}
