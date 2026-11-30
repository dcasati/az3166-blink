/* SPDX-License-Identifier: Apache-2.0 */
#include "wled_client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#define WLED_CONNECT_ATTEMPTS 3
#define WLED_TIMEOUT_SECONDS 3

static const int g_levels[] = {32, 64, 128, 192, 255};

int wled_parse_endpoint(const char *text, struct sockaddr_in *address)
{
  char host[INET_ADDRSTRLEN];
  const char *colon = strchr(text, ':');
  size_t length = colon != NULL ? (size_t)(colon - text) : strlen(text);
  unsigned long port = 80;

  if (length == 0 || length >= sizeof(host))
    {
      return -EINVAL;
    }
  memcpy(host, text, length);
  host[length] = '\0';
  if (colon != NULL)
    {
      char *end;
      if (colon[1] < '0' || colon[1] > '9')
        {
          return -EINVAL;
        }
      errno = 0;
      port = strtoul(colon + 1, &end, 10);
      if (errno != 0 || *end != '\0' || port == 0 || port > 65535)
        {
          return -EINVAL;
        }
    }
  memset(address, 0, sizeof(*address));
  address->sin_family = AF_INET;
  address->sin_port = htons((uint16_t)port);
  if (inet_pton(AF_INET, host, &address->sin_addr) != 1)
    {
      return -EINVAL;
    }
  return 0;
}

int wled_next_brightness(int current)
{
  for (size_t i = 0; i < sizeof(g_levels) / sizeof(g_levels[0]); i++)
    {
      if (g_levels[i] > current)
        {
          return g_levels[i];
        }
    }
  return g_levels[0];
}

/* Parse a top-level key's value. WLED emits "on" and "bri" before any nested
 * object, so the search stops at the first nested '{' to avoid matching
 * nested keys such as "nl":{"on":...}.
 */
static const char *top_level_value(const char *body, const char *end,
                                   const char *key)
{
  size_t key_length = strlen(key);
  const char *limit = memchr(body + 1, '{', (size_t)(end - body - 1));

  if (limit == NULL)
    {
      limit = end;
    }
  for (const char *p = body + 1; p + key_length <= limit; p++)
    {
      if (memcmp(p, key, key_length) == 0)
        {
          p += key_length;
          while (p < end && (*p == ' ' || *p == '\t'))
            {
              p++;
            }
          return p;
        }
    }
  return NULL;
}

int wled_parse_state(const char *response, size_t length, bool *on, int *bri)
{
  const char *end = response + length;
  const char *body = NULL;
  const char *value;
  int parsed = 0;

  /* The response buffer is not NUL-terminated; parse with explicit bounds. */
  if (length < 13 || memcmp(response, "HTTP/1.", 7) != 0 ||
      (response[7] != '0' && response[7] != '1') || response[8] != ' ' ||
      response[9] < '1' || response[9] > '5' ||
      response[10] < '0' || response[10] > '9' ||
      response[11] < '0' || response[11] > '9' || response[12] != ' ')
    {
      return -EPROTO;
    }
  if (memcmp(response + 9, "200", 3) != 0)
    {
      return -EIO;
    }
  for (const char *p = response; p + 4 <= end; p++)
    {
      if (memcmp(p, "\r\n\r\n", 4) == 0)
        {
          body = p + 4;
          break;
        }
    }
  if (body == NULL || body >= end || *body != '{')
    {
      return -EPROTO;
    }
  value = top_level_value(body, end, "\"on\":");
  if (value == NULL)
    {
      return -EPROTO;
    }
  if ((size_t)(end - value) >= 4 && memcmp(value, "true", 4) == 0)
    {
      *on = true;
    }
  else if ((size_t)(end - value) >= 5 && memcmp(value, "false", 5) == 0)
    {
      *on = false;
    }
  else
    {
      return -EPROTO;
    }
  value = top_level_value(body, end, "\"bri\":");
  if (value == NULL || value >= end || *value < '0' || *value > '9')
    {
      return -EPROTO;
    }
  while (value < end && *value >= '0' && *value <= '9' && parsed <= 255)
    {
      parsed = parsed * 10 + (*value++ - '0');
    }
  if (parsed > 255 || value >= end)
    {
      return -EPROTO;
    }
  *bri = parsed;
  return 0;
}

bool wled_debounce_press(struct wled_debounce *state, int sample)
{
  sample = sample != 0;
  if (sample != state->candidate)
    {
      state->candidate = sample;
      state->count = 1;
      return false;
    }
  if (state->count < 2)
    {
      state->count++;
    }
  if (state->count >= 2 && state->stable != sample)
    {
      state->stable = sample;
      return sample == 1;
    }
  return false;
}

static void pause_ms(long milliseconds)
{
  struct timespec delay = {0, milliseconds * 1000000L};
  nanosleep(&delay, NULL);
}

static int open_connection(const struct sockaddr_in *address)
{
  struct timeval timeout = {WLED_TIMEOUT_SECONDS, 0};
  int error = ECONNREFUSED;

  for (int attempt = 0; attempt < WLED_CONNECT_ATTEMPTS; attempt++)
    {
      int fd = socket(AF_INET, SOCK_STREAM, 0);
      if (fd < 0)
        {
          return -errno;
        }
      if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout,
                     sizeof(timeout)) < 0 ||
          setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout,
                     sizeof(timeout)) < 0)
        {
          error = errno;
          close(fd);
          return -error;
        }
      if (connect(fd, (const struct sockaddr *)address,
                  sizeof(*address)) == 0)
        {
          return fd;
        }
      error = errno;
      close(fd);
      /* A first connect can fail ENETUNREACH while ARP resolves. */
      pause_ms(100);
    }
  return -error;
}

static int send_all(int fd, const char *data, size_t length)
{
  while (length > 0)
    {
      ssize_t sent = send(fd, data, length, 0);
      if (sent < 0)
        {
          if (errno == EINTR)
            {
              continue;
            }
          return -errno;
        }
      if (sent == 0)
        {
          return -EIO;
        }
      data += sent;
      length -= (size_t)sent;
    }
  return 0;
}

int wled_post_state(const struct sockaddr_in *address, const char *json,
                    bool *on, int *bri)
{
  char request[256];
  char response[WLED_RESPONSE_MAX];
  char host[INET_ADDRSTRLEN];
  size_t used = 0;
  int length;
  int fd;
  int ret;

  if (inet_ntop(AF_INET, &address->sin_addr, host, sizeof(host)) == NULL)
    {
      return -EINVAL;
    }
  length = snprintf(request, sizeof(request),
                    "POST /json/state HTTP/1.1\r\n"
                    "Host: %s\r\n"
                    "Content-Type: application/json\r\n"
                    "Content-Length: %zu\r\n"
                    "Connection: close\r\n\r\n%s",
                    host, strlen(json), json);
  if (length < 0 || (size_t)length >= sizeof(request))
    {
      return -E2BIG;
    }
  fd = open_connection(address);
  if (fd < 0)
    {
      return fd;
    }
  ret = send_all(fd, request, (size_t)length);
  while (ret == 0 && used < sizeof(response))
    {
      ssize_t received = recv(fd, response + used, sizeof(response) - used, 0);
      if (received < 0)
        {
          if (errno == EINTR)
            {
              continue;
            }
          ret = -errno;
        }
      else if (received == 0)
        {
          break;
        }
      else
        {
          used += (size_t)received;
        }
    }
  close(fd);
  if (ret < 0 && used == 0)
    {
      return ret;
    }
  /* The leading state keys are all that is needed; truncation is fine. */
  return wled_parse_state(response, used, on, bri);
}

int wled_toggle(const struct sockaddr_in *address, bool *on, int *bri)
{
  /* tt:0 skips WLED's configured fade so the press is visible at once. */
  return wled_post_state(address, "{\"on\":\"t\",\"tt\":0,\"v\":true}",
                         on, bri);
}

int wled_step_brightness(const struct sockaddr_in *address, bool known,
                         bool known_on, int known_bri, bool *on, int *bri)
{
  char json[56];
  bool current_on = known_on;
  int current = known_bri;
  int ret;

  if (!known || known_bri < 0 || known_bri > 255)
    {
      /* An update with only "v" is a no-op that returns current state. */
      ret = wled_post_state(address, "{\"v\":true}", &current_on, &current);
      if (ret < 0)
        {
          return ret;
        }
    }
  snprintf(json, sizeof(json), "{\"on\":true,\"bri\":%d,\"tt\":0,\"v\":true}",
           wled_next_brightness(current_on ? current : 0));
  return wled_post_state(address, json, on, bri);
}
