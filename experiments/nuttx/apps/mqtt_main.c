/* SPDX-License-Identifier: Apache-2.0 */
/* mqttsensors: publish the board's sensor readings to an MQTT broker. */
#include "sensor_json.h"

#include <mqtt.h>

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#define CONNECT_TIMEOUT_MS 10000
#define CONNACK_TIMEOUT_MS 10000
#define POLL_MS 100
#define BACKOFF_MIN_S 5
#define BACKOFF_MAX_S 60
#define KEEP_ALIVE_S 60

struct options
{
  const char *host;
  const char *port;
  const char *topic;
  const char *client_id;
  const char *user;
  const char *password;
  const char *device;
  const char *location;
  bool flat;
  long interval;
  long count;
};

/* NuttX flat builds share these statics among all instances. */
static uint8_t g_sendbuf[1024];
static uint8_t g_recvbuf[256];
static struct mqtt_client g_client;
static char g_payload[AZ3166_SENSORS_JSON_MAX];
static char g_default_id[24];
static volatile sig_atomic_t g_stop;
static volatile char g_running;

static void on_signal(int signo)
{
  (void)signo;
  g_stop = 1;
}

static void on_publish(void **state, struct mqtt_response_publish *message)
{
  (void)state;
  (void)message;
}

static long now_ms(void)
{
  struct timespec now;

  clock_gettime(CLOCK_MONOTONIC, &now);
  return now.tv_sec * 1000L + now.tv_nsec / 1000000L;
}

static void pause_ms(long duration)
{
  long end = now_ms() + duration;

  while (!g_stop && now_ms() < end)
    {
      usleep(POLL_MS * 1000);
    }
}

static int parse_long(const char *text, long low, long high, long *value)
{
  char *end;

  errno = 0;
  *value = strtol(text, &end, 10);
  if (errno != 0 || end == text || *end != '\0' || *value < low ||
      *value > high)
    {
      return -1;
    }
  return 0;
}

static int bounded(const char *text, size_t low, size_t high)
{
  size_t length = text ? strlen(text) : 0;

  return length >= low && length <= high;
}

static int parse_options(int argc, char **argv, struct options *o)
{
  long port;
  int option;

  memset(o, 0, sizeof(*o));
  o->port = "1883";
  o->topic = "az3166/telemetry";
  o->interval = 30;
  optind = 1;
  while ((option = getopt(argc, argv, "h:p:t:i:n:c:u:P:f:d:l:")) != -1)
    {
      switch (option)
        {
          case 'h': o->host = optarg; break;
          case 'p': o->port = optarg; break;
          case 't': o->topic = optarg; break;
          case 'c': o->client_id = optarg; break;
          case 'u': o->user = optarg; break;
          case 'P': o->password = optarg; break;
          case 'd': o->device = optarg; break;
          case 'l': o->location = optarg; break;
          case 'f':
            if (strcmp(optarg, "flat") == 0)
              {
                o->flat = true;
              }
            else if (strcmp(optarg, "nested") != 0)
              {
                return -1;
              }
            break;
          case 'i':
            if (parse_long(optarg, 1, 86400, &o->interval) < 0)
              {
                return -1;
              }
            break;
          case 'n':
            if (parse_long(optarg, 0, 1000000, &o->count) < 0)
              {
                return -1;
              }
            break;
          default:
            return -1;
        }
    }
  if (optind != argc || !bounded(o->host, 1, 253) ||
      parse_long(o->port, 1, 65535, &port) < 0 ||
      !bounded(o->topic, 1, 128) || strpbrk(o->topic, "+#") != NULL ||
      (o->client_id && !bounded(o->client_id, 1, 23)) ||
      (o->user && !bounded(o->user, 1, 64)) ||
      (o->password && (!o->user || !bounded(o->password, 1, 64))) ||
      (o->device && !az3166_sensors_name_valid(o->device)) ||
      (o->location && !az3166_sensors_name_valid(o->location)) ||
      (!o->flat && (o->device || o->location)))
    {
      return -1;
    }
  if (!o->client_id)
    {
#ifdef __NuttX__
      /* STM32F4 96-bit unique device ID; the low word differs per die. */
      snprintf(g_default_id, sizeof(g_default_id), "az3166-%08lx",
               (unsigned long)*(volatile uint32_t *)0x1fff7a10);
#else
      snprintf(g_default_id, sizeof(g_default_id), "az3166-%d", getpid());
#endif
      o->client_id = g_default_id;
    }
  if (o->flat)
    {
      if (!o->device)
        {
          o->device = o->client_id;
        }
      if (!o->location)
        {
          o->location = o->device;
        }
      if (!az3166_sensors_name_valid(o->device))
        {
          return -1;
        }
    }
  return 0;
}

/* Returns a connected nonblocking IPv4 TCP socket, or -1. */
static int open_socket(const struct options *o)
{
  struct addrinfo hints;
  struct addrinfo *result;
  struct pollfd ready;
  struct sockaddr_storage peer;
  socklen_t peer_length;
  socklen_t length = sizeof(int);
  long deadline;
  long remaining;
  int error = 0;
  int fd;
  int ret;

  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_INET;
  hints.ai_socktype = SOCK_STREAM;
  ret = getaddrinfo(o->host, o->port, &hints, &result);
  if (ret != 0)
    {
      printf("mqttsensors: cannot resolve %s (%d)\n", o->host, ret);
      return -1;
    }
  fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0 || fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK) < 0)
    {
      error = errno;
      goto fail;
    }
  if (connect(fd, result->ai_addr, result->ai_addrlen) < 0)
    {
      if (errno != EINPROGRESS)
        {
          error = errno;
          goto fail;
        }
      /* NuttX's unbuffered TCP poll reports POLLOUT on periodic ticks
       * while still in SYN_SENT; only getpeername() proves the handshake.
       */

      deadline = now_ms() + CONNECT_TIMEOUT_MS;
      while (true)
        {
          remaining = deadline - now_ms();
          if (g_stop || remaining <= 0)
            {
              error = g_stop ? EINTR : ETIMEDOUT;
              goto fail;
            }
          ready.fd = fd;
          ready.events = POLLOUT;
          ready.revents = 0;
          ret = poll(&ready, 1, (int)remaining);
          if (ret == 0)
            {
              continue;
            }
          if (ret < 0)
            {
              if (errno == EINTR)
                {
                  continue;
                }
              error = errno;
              goto fail;
            }
          length = sizeof(error);
          if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &length) < 0)
            {
              error = errno;
              goto fail;
            }
          if (error != 0)
            {
              goto fail;
            }
          peer_length = sizeof(peer);
          if (getpeername(fd, (struct sockaddr *)&peer, &peer_length) == 0)
            {
              break;
            }
          if (errno != ENOTCONN)
            {
              error = errno;
              goto fail;
            }
          usleep(50000);
        }
    }
  freeaddrinfo(result);
  return fd;

fail:
  printf("mqttsensors: connect %s:%s failed: %d\n", o->host, o->port, error);
  if (fd >= 0)
    {
      close(fd);
    }
  freeaddrinfo(result);
  return -1;
}

static int await_connack(void)
{
  long deadline = now_ms() + CONNACK_TIMEOUT_MS;

  while (!g_stop && now_ms() < deadline)
    {
      if (mqtt_sync(&g_client) != MQTT_OK)
        {
          return -1;
        }
      if (g_client.event_connect)
        {
          return 0;
        }
      usleep(POLL_MS * 1000);
    }
  return -ETIMEDOUT;
}

static int publish_once(const struct options *o)
{
  struct az3166_sensor_snapshot snapshot;
  int length;

  az3166_sensors_read(&snapshot);
  if (o->flat)
    {
      length = az3166_sensors_format_flat(&snapshot, o->device, o->location,
                                          g_payload, sizeof(g_payload));
    }
  else
    {
      length = az3166_sensors_format(&snapshot, g_payload, sizeof(g_payload));
    }
  if (length < 0)
    {
      return -1;
    }
  return mqtt_publish(&g_client, o->topic, g_payload, length,
                      MQTT_PUBLISH_QOS_0) == MQTT_OK ? 0 : -1;
}

/* One broker session. Returns 1 after -n messages, 0 on disconnect. */
static int session(const struct options *o, long *published, long *backoff)
{
  long next;
  int fd = open_socket(o);
  int result = 0;

  if (fd < 0)
    {
      return 0;
    }
  mqtt_init(&g_client, fd, g_sendbuf, sizeof(g_sendbuf), g_recvbuf,
            sizeof(g_recvbuf), on_publish);
  if (mqtt_connect(&g_client, o->client_id, NULL, NULL, 0, o->user,
                   o->password, MQTT_CONNECT_CLEAN_SESSION,
                   KEEP_ALIVE_S) != MQTT_OK || (result = await_connack()) < 0)
    {
      if (!g_stop)
        {
          printf("mqttsensors: no CONNACK: %s\n", result == -ETIMEDOUT ?
                 "timeout" : mqtt_error_str(g_client.error));
        }
      close(fd);
      return 0;
    }
  printf("mqttsensors: connected to %s:%s as %s, topic %s every %lds\n",
         o->host, o->port, o->client_id, o->topic, o->interval);
  *backoff = BACKOFF_MIN_S;
  next = now_ms();
  while (!g_stop)
    {
      if (now_ms() - next >= 0)
        {
          if (publish_once(o) < 0)
            {
              break;
            }
          next += o->interval * 1000L;
          if (o->count && ++*published >= o->count)
            {
              result = 1;
            }
        }
      /* An unanswered PINGREQ means the broker or path is gone. */
      if (mqtt_sync(&g_client) != MQTT_OK || g_client.number_of_timeouts)
        {
          break;
        }
      if (result)
        {
          break;
        }
      usleep(POLL_MS * 1000);
    }
  if (result || g_stop)
    {
      mqtt_disconnect(&g_client);
      mqtt_sync(&g_client);
    }
  else
    {
      printf("mqttsensors: connection lost: %s\n",
             g_client.number_of_timeouts ? "keep-alive timeout" :
             mqtt_error_str(g_client.error));
    }
  close(fd);
  return result;
}

int main(int argc, char **argv)
{
  struct options o;
  long published = 0;
  long backoff = BACKOFF_MIN_S;

  if (parse_options(argc, argv, &o) < 0)
    {
      fprintf(stderr,
              "usage: mqttsensors -h broker [-p 1883] [-t az3166/telemetry]\n"
              "       [-i seconds] [-n count] [-c client-id]"
              " [-u user [-P password]]\n"
              "       [-f nested|flat] [-d device] [-l location]\n"
              "-d/-l (flat only): 1-32 of A-Z a-z 0-9 space _ . -\n"
              "Plaintext MQTT 3.1.1, QoS 0, no TLS.\n");
      return 2;
    }
  if (__atomic_test_and_set(&g_running, __ATOMIC_ACQUIRE))
    {
      fprintf(stderr, "mqttsensors: already running\n");
      return 1;
    }
  g_stop = 0;
  signal(SIGINT, on_signal);
  signal(SIGTERM, on_signal);
  signal(SIGPIPE, SIG_IGN);
  while (!g_stop && session(&o, &published, &backoff) == 0 && !g_stop)
    {
      printf("mqttsensors: reconnecting in %lds\n", backoff);
      pause_ms(backoff * 1000L);
      backoff = backoff * 2 > BACKOFF_MAX_S ? BACKOFF_MAX_S : backoff * 2;
    }
  __atomic_clear(&g_running, __ATOMIC_RELEASE);
  return 0;
}
