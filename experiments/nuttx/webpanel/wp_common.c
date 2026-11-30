/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wp_common.h"
#include "netutils/netlib.h"
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static int g_active;
static pthread_mutex_t g_files = PTHREAD_MUTEX_INITIALIZER;

int wp_enter(void)
{
  int previous = __atomic_fetch_add(&g_active, 1, __ATOMIC_ACQUIRE);
  if (previous >= 2)
    {
      __atomic_fetch_sub(&g_active, 1, __ATOMIC_RELEASE);
      return -EBUSY;
    }
  return 0;
}

void wp_leave(void)
{
  __atomic_fetch_sub(&g_active, 1, __ATOMIC_RELEASE);
}

int wp_lock(void)
{
  return -pthread_mutex_trylock(&g_files);
}

void wp_unlock(void)
{
  int ret = pthread_mutex_unlock(&g_files);
  if (ret != 0)
    {
      fprintf(stderr, "WebPanel: file lock release failed: %d\n", ret);
    }
}

void wp_json(const char *text)
{
  putchar('"');
  for (const unsigned char *p = (const unsigned char *)text; *p; p++)
    {
      if (*p == '"' || *p == '\\')
        {
          putchar('\\');
          putchar(*p);
        }
      else if (*p < 32)
        {
          printf("\\u%04x", *p);
        }
      else
        {
          putchar(*p);
        }
    }
  putchar('"');
}

void wp_error(int status, const char *message)
{
  printf("Status: %d\r\nContent-Type: application/json\r\n"
         "Cache-Control: no-store\r\n\r\n{\"error\":", status);
  wp_json(message);
  puts("}");
  fprintf(stderr, "WebPanel: request failed (%d): %s\n", status, message);
}

int wp_origin(const char *origin)
{
  struct in_addr address;
  char ip[INET_ADDRSTRLEN];
  char expected[48];
  if (origin == NULL || strlen(origin) > 512 ||
      netlib_get_ipv4addr(CONFIG_EXAMPLES_WEBPANEL_NETIF, &address) < 0 ||
      address.s_addr == 0 || inet_ntop(AF_INET, &address, ip, sizeof(ip)) == NULL)
    {
      return 0;
    }
  snprintf(expected, sizeof(expected), "http://%s", ip);
  size_t n = strlen(expected);
  if (strncmp(origin, expected, n) != 0)
    {
      return 0;
    }
  const char *tail = origin + n;
  if (*tail == ':')
    {
      char port[12];
      snprintf(port, sizeof(port), ":%d", CONFIG_THTTPD_PORT);
      n = strlen(port);
      if (strncmp(tail, port, n) != 0)
        {
          return 0;
        }
      tail += n;
    }
  return *tail == 0 || *tail == '/';
}

int wp_mutation(void)
{
  const char *method = getenv("REQUEST_METHOD");
  return method && strcmp(method, "POST") == 0 &&
         wp_origin(getenv("HTTP_REFERER"));
}

int wp_name(const char *name)
{
  size_t length = strlen(name);
  if (length == 0 || length > 63 || name[0] == '.')
    {
      return 0;
    }
  for (const unsigned char *p = (const unsigned char *)name; *p; p++)
    {
      if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
            (*p >= '0' && *p <= '9') || strchr("._- ", *p)))
        {
          return 0;
        }
    }
  return 1;
}

static int hex(unsigned char c)
{
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

int wp_query(const char *query, const char *key, char *out, size_t capacity)
{
  int found = 0;
  if (capacity == 0) return -EINVAL;
  out[0] = 0;
  if (query == NULL) return 0;
  if (strlen(query) > 1024) return -E2BIG;
  size_t keylen = strlen(key);
  for (const char *p = query; *p;)
    {
      const char *end = strchr(p, '&');
      if (!end) end = p + strlen(p);
      if ((size_t)(end - p) > keylen &&
          memcmp(p, key, keylen) == 0 && p[keylen] == '=')
        {
          if (found) return -EINVAL;
          found = 1;
          size_t n = 0;
          p += keylen + 1;
          while (p < end)
            {
              unsigned char c = *p++;
              if (c == '%')
                {
                  if (end - p < 2 || hex(p[0]) < 0 || hex(p[1]) < 0)
                    return -EINVAL;
                  c = (hex(p[0]) << 4) | hex(p[1]);
                  p += 2;
                }
              else if (c == '+') c = ' ';
              if (c == 0 || n + 1 >= capacity) return -EINVAL;
              out[n++] = c;
            }
          out[n] = 0;
        }
      p = *end ? end + 1 : end;
    }
  return found;
}

int wp_read_body(void *buffer, size_t length)
{
  struct timespec start, now;
  if (clock_gettime(CLOCK_MONOTONIC, &start) < 0) return -errno;
  size_t done = 0;
  while (done < length)
    {
      if (clock_gettime(CLOCK_MONOTONIC, &now) < 0) return -errno;
      long left = 15000 - (now.tv_sec - start.tv_sec) * 1000 -
                  (now.tv_nsec - start.tv_nsec) / 1000000;
      if (left <= 0) return -ETIMEDOUT;
      struct pollfd fd = {.fd = 0, .events = POLLIN};
      int ret = poll(&fd, 1, left);
      if (ret < 0 && errno == EINTR) continue;
      if (ret < 0) return -errno;
      if (ret == 0) return -ETIMEDOUT;
      ssize_t n = read(0, (char *)buffer + done, length - done);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) return n == 0 ? -EPIPE : -errno;
      done += n;
    }
  return 0;
}
