/* SPDX-License-Identifier: Apache-2.0 */
#include "wled_client.h"

#include <arch/board/peripherals.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#define POLL_MS 10
/* Reuse WLED's last reported state for button B only while it is recent;
 * after that, read it again in case another client changed it.
 */
#define STATE_FRESH_MS 10000

static long long now_ms(void)
{
  struct timespec ts;

  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

static void show(const char *text)
{
  struct az3166_peripheral request = {0};

  request.operation = AZ3166_SCREEN_LARGE;
  request.value = 3;
  snprintf(request.text, sizeof(request.text), "%-10.10s", text);
  /* The OLED is optional feedback; a busy panel must not stop the daemon. */
  boardctl(AZ3166_PERIPHERAL, (uintptr_t)&request);
}

static void report(const char *action, int ret, bool on, int bri,
                   long long elapsed)
{
  char text[16];

  if (ret < 0)
    {
      fprintf(stderr, "wledbtn: %s failed: %d (%lld ms)\n", action, ret,
              elapsed);
      show("WLED ERR");
      return;
    }
  printf("wledbtn: %s -> on=%d bri=%d (%lld ms)\n", action, on, bri,
         elapsed);
  if (on)
    {
      snprintf(text, sizeof(text), "ON %d%%", (bri * 100 + 127) / 255);
    }
  else
    {
      snprintf(text, sizeof(text), "OFF");
    }
  show(text);
}

int main(int argc, char **argv)
{
  struct sockaddr_in address;
  struct wled_debounce a = {0};
  struct wled_debounce b = {0};
  struct timespec delay = {0, POLL_MS * 1000000L};
  bool known_on = false;
  int known_bri = -1;
  long long known_at = 0;

  if (argc > 2 ||
      wled_parse_endpoint(argc == 2 ? argv[1] : WLED_DEFAULT_HOST,
                          &address) < 0)
    {
      fprintf(stderr, "usage: wledbtn [ipv4[:port]]  (default %s)\n"
              "  A toggles on/off, B steps brightness 32/64/128/192/255\n",
              WLED_DEFAULT_HOST);
      return 1;
    }
  printf("wledbtn: controlling %s\n", argc == 2 ? argv[1] : WLED_DEFAULT_HOST);

  for (; ; )
    {
      struct az3166_peripheral request = {0};
      bool on = false;
      int bri = -1;
      int ret = 0;
      long long start = 0;
      const char *action = NULL;

      request.operation = AZ3166_BUTTONS;
      if (boardctl(AZ3166_PERIPHERAL, (uintptr_t)&request) < 0)
        {
          if (errno != EBUSY)
            {
              perror("wledbtn: buttons");
              return 1;
            }
        }
      else
        {
          if (wled_debounce_press(&a, request.reading[AZ3166_BUTTON_A]))
            {
              action = "toggle";
              start = now_ms();
              ret = wled_toggle(&address, &on, &bri);
            }
          else if (wled_debounce_press(&b,
                                       request.reading[AZ3166_BUTTON_B]))
            {
              action = "brightness";
              start = now_ms();
              ret = wled_step_brightness(&address,
                                         known_bri >= 0 &&
                                         start - known_at < STATE_FRESH_MS,
                                         known_on, known_bri, &on, &bri);
            }
          if (action != NULL)
            {
              long long end = now_ms();

              /* Elapsed covers the HTTP exchange only, not the OLED update. */
              report(action, ret, on, bri, end - start);
              known_bri = ret < 0 ? -1 : bri;
              known_on = on;
              known_at = end;
            }
        }
      nanosleep(&delay, NULL);
    }
}
