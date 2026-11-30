/* SPDX-License-Identifier: Apache-2.0 */
#include "apps/wled_client.h"

#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#define CHECK(x) do { if (!(x)) { fprintf(stderr, "%s:%d: %s\n", \
  __FILE__, __LINE__, #x); return 1; } } while (0)

static int parse(const char *text, bool *on, int *bri)
{
  return wled_parse_state(text, strlen(text), on, bri);
}

int main(int argc, char **argv)
{
  struct sockaddr_in address;
  struct wled_debounce d = {0};
  bool on = false;
  int bri = -1;
  static const int presses[] = {0, 1, 0, 1, 1, 1, 0, 0, 1, 1};
  int edges = 0;

  CHECK(wled_parse_endpoint("172.16.5.173", &address) == 0);
  CHECK(ntohs(address.sin_port) == 80);
  CHECK(wled_parse_endpoint("10.0.0.1:8080", &address) == 0);
  CHECK(ntohs(address.sin_port) == 8080);
  CHECK(wled_parse_endpoint("", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("wled.local", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1.2.3.4:", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1.2.3.4:0", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1.2.3.4:65536", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1.2.3.4:-1", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1.2.3.4:80x", &address) == -EINVAL);
  CHECK(wled_parse_endpoint("1111.2222.3333.4444", &address) == -EINVAL);

  CHECK(wled_next_brightness(0) == 32);
  CHECK(wled_next_brightness(32) == 64);
  CHECK(wled_next_brightness(100) == 128);
  CHECK(wled_next_brightness(192) == 255);
  CHECK(wled_next_brightness(255) == 32);

  CHECK(parse("HTTP/1.1 200 OK\r\nX: y\r\n\r\n{\"on\":true,\"bri\":128,"
              "\"nl\":{\"on\":false}}", &on, &bri) == 0);
  CHECK(on && bri == 128);
  /* Nested keys after the first nested object are never used. */
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"nl\":{\"on\":true,\"bri\":9}}",
              &on, &bri) == -EPROTO);
  CHECK(parse("HTTP/1.0 200 OK\r\n\r\n{\"on\":false,\"bri\":0}", &on, &bri)
        == 0);
  CHECK(!on && bri == 0);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\": true, \"bri\": 7,", &on, &bri)
        == 0);
  CHECK(on && bri == 7);
  CHECK(parse("HTTP/1.1 500 Err\r\n\r\n{\"on\":true,\"bri\":1}", &on, &bri)
        == -EIO);
  CHECK(parse("garbage", &on, &bri) == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n", &on, &bri) == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\":maybe,\"bri\":1}", &on, &bri)
        == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\":true,\"bri\":256,", &on, &bri)
        == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\":true,\"bri\":12", &on, &bri)
        == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\":true,\"bri\":99999999999,",
              &on, &bri) == -EPROTO);
  CHECK(parse("HTTP/1.1 200 OK\r\n\r\n{\"on\":tr", &on, &bri) == -EPROTO);

  /* Two equal samples are required; one press is reported once. */
  for (size_t i = 0; i < sizeof(presses) / sizeof(presses[0]); i++)
    {
      edges += wled_debounce_press(&d, presses[i]);
    }
  CHECK(edges == 2);

  if (argc == 2)
    {
      CHECK(wled_parse_endpoint(argv[1], &address) == 0);
      CHECK(wled_toggle(&address, &on, &bri) == 0);
      printf("toggle on=%d bri=%d\n", on, bri);
      /* Unknown state: read, then set. */
      CHECK(wled_step_brightness(&address, false, false, -1, &on, &bri) == 0);
      printf("step on=%d bri=%d\n", on, bri);
      /* Known state: a single request. */
      CHECK(wled_step_brightness(&address, true, on, bri, &on, &bri) == 0);
      printf("step on=%d bri=%d\n", on, bri);
      /* An out-of-range cached value is not trusted. */
      CHECK(wled_step_brightness(&address, true, on, 999, &on, &bri) == 0);
      printf("step on=%d bri=%d\n", on, bri);
      CHECK(wled_toggle(&address, &on, &bri) == 0);
      printf("toggle on=%d bri=%d\n", on, bri);
    }
  if (argc == 3)
    {
      CHECK(wled_parse_endpoint(argv[1], &address) == 0);
      int ret = wled_toggle(&address, &on, &bri);
      printf("error=%d\n", ret);
      CHECK(ret < 0);
    }
  puts("ok");
  return 0;
}
