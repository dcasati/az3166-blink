/* SPDX-License-Identifier: Apache-2.0 */
#include "board/src/peripheral_driver.h"
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

static uint8_t registers[128][256];
static unsigned int calls;
static unsigned int fail_at;
static unsigned int sleeps;
static unsigned int writes;
static unsigned int led_target;
static unsigned int led_on;
static uint8_t last_pixels[129];
static uint8_t last_position[4];
static bool not_ready;
static bool interrupted;
static bool powered[128];
static bool ready[128];

static int transport_result(void)
{
  calls++;
  return calls == fail_at ? -EIO : 0;
}

static int mock_read(uint8_t address, uint8_t reg, uint8_t *data, size_t length)
{
  int ret = transport_result();
  assert(address == 0x5f || address == 0x5c ||
         address == 0x6a || address == 0x1e);
  if (ret < 0)
    {
      return ret;
    }
  if ((address == 0x5f || address == 0x5c) && reg == 0x27)
    {
      *data = not_ready || !ready[address] ? 0 : 3;
    }
  else if (address == 0x6a && reg == 0x1e)
    {
      *data = not_ready || !ready[address] ? 0 : 3;
    }
  else if (address == 0x1e && reg == 0x67)
    {
      *data = not_ready || !ready[address] ? 0 : 8;
    }
  else
    {
      if (address == 0x5f)
        {
          reg &= 0x7f;
        }
      assert((size_t)reg + length <= 256);
      memcpy(data, registers[address] + reg, length);
      if (reg == 0x28 || (address == 0x6a && reg == 0x22) ||
          (address == 0x1e && reg == 0x68))
        {
          ready[address] = false;
        }
    }
  return 0;
}

static int mock_write(uint8_t address, const uint8_t *data, size_t length)
{
  int ret = transport_result();
  writes++;
  if (ret < 0)
    {
      return ret;
    }
  if (address == 0x3c)
    {
      if (data[0] == 0x40)
        {
          assert(length == sizeof(last_pixels));
          memcpy(last_pixels, data, length);
        }
      else if (length == sizeof(last_position))
        {
          memcpy(last_position, data, length);
        }
      return 0;
    }
  assert(length == 2);
  registers[address][data[0]] = data[1];
  if ((address == 0x5f && data[0] == 0x21 && data[1] == 1) ||
      (address == 0x5c && data[0] == 0x11 && data[1] == 0x11) ||
      (address == 0x6a && data[0] == 0x11 && data[1] == 0x40) ||
      (address == 0x1e && data[0] == 0x60 && data[1] == 0x81))
    {
      ready[address] = true;
    }
  if ((address == 0x5f && data[0] == 0x20) ||
      (address == 0x6a && (data[0] == 0x10 || data[0] == 0x11)))
    {
      powered[address] = data[1] != 0;
    }
  if (address == 0x1e && data[0] == 0x60)
    {
      powered[address] = (data[1] & 3) < 2;
    }
  return 0;
}

static int mock_sleep(unsigned int usec)
{
  assert(usec == 10000);
  sleeps++;
  return interrupted ? -EINTR : 0;
}

static int mock_led(unsigned int target, unsigned int on)
{
  calls++;
  led_target = target;
  led_on = on;
  return 0;
}

static int mock_buttons(int32_t *pressed)
{
  calls++;
  pressed[AZ3166_BUTTON_A] = 1;
  pressed[AZ3166_BUTTON_B] = 0;
  return 0;
}

static const struct az3166_peripheral_io io =
{
  mock_read, mock_write, mock_sleep, mock_led, mock_buttons
};

static void put16(uint8_t address, uint8_t reg, int value)
{
  registers[address][reg] = value & 255;
  registers[address][reg + 1] = (unsigned int)value >> 8;
}

static void setup(void)
{
  memset(registers, 0, sizeof(registers));
  memset(powered, 0, sizeof(powered));
  memset(ready, 1, sizeof(ready)); /* A stale conversion must be drained. */
  calls = fail_at = sleeps = writes = 0;
  not_ready = interrupted = false;
  registers[0x5f][0x0f] = 0xbc;
  registers[0x5c][0x0f] = 0xb1;
  registers[0x6a][0x0f] = 0x6a;
  registers[0x1e][0x4f] = 0x40;
  registers[0x5f][0x30] = 40; /* 20% RH at raw -1000. */
  registers[0x5f][0x31] = 160; /* 80% RH at raw +1000. */
  registers[0x5f][0x32] = 0; /* 0 degrees at raw -1000. */
  registers[0x5f][0x33] = 64; /* 40 degrees * 8 = 320. */
  registers[0x5f][0x35] = 4;
  put16(0x5f, 0x36, -1000);
  put16(0x5f, 0x3a, 1000);
  put16(0x5f, 0x3c, -1000);
  put16(0x5f, 0x3e, 1000);
  put16(0x5f, 0x28, 0); /* 50% RH. */
  put16(0x5f, 0x2a, 0); /* 20 degrees. */
  registers[0x5c][0x28] = 0;
  registers[0x5c][0x29] = 0x80;
  registers[0x5c][0x2a] = 0x3e; /* 1000 hPa * 4096. */
  put16(0x5c, 0x2b, -1234);
  put16(0x6a, 0x22, -32768);
  put16(0x6a, 0x24, 32767);
  put16(0x6a, 0x26, 100);
  put16(0x6a, 0x28, -32768);
  put16(0x6a, 0x2a, 32767);
  put16(0x6a, 0x2c, 100);
  put16(0x1e, 0x68, -32768);
  put16(0x1e, 0x6a, 32767);
  put16(0x1e, 0x6c, 100);
}

static void assert_empty(const struct az3166_peripheral *request)
{
  for (unsigned int i = 0; i < 6; i++)
    {
      assert(request->reading[i] == 0);
    }
}

static void test_validation(void)
{
  struct az3166_peripheral request = {.operation = AZ3166_LED};
  setup();
  assert(az3166_peripheral_validate(NULL) == -EINVAL);
  for (unsigned int led = 0; led < AZ3166_LED_COUNT; led++)
    {
      request.target = led;
      request.value = led % 2;
      assert(az3166_peripheral_run(&io, &request) == 0);
      assert(led_target == led && led_on == led % 2);
    }
  unsigned int before = calls;
  request.target = AZ3166_LED_COUNT;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.target = 0;
  request.value = 2;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.operation = AZ3166_SENSOR;
  request.target = AZ3166_SENSOR_COUNT;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.operation = 255;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.operation = AZ3166_SCREEN_TEXT;
  request.value = 8;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.value = 0;
  memset(request.text, 'a', sizeof(request.text));
  assert(az3166_peripheral_run(&io, &request) == -E2BIG);
  request.text[0] = '\n';
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.text[0] = (char)0xff;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  assert(calls == before);
}

static void test_screen(void)
{
  struct az3166_peripheral request =
    {.operation = AZ3166_SCREEN_TEXT, .value = 7, .text = "A "};
  setup();
  assert(az3166_screen_blank(&io) == 0);
  assert(writes == 17);
  for (unsigned int i = 1; i < sizeof(last_pixels); i++)
    {
      assert(last_pixels[i] == 0);
    }
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(last_position[1] == 0xb7 && last_position[3] == 1);
  /* Actual upstream font transposition, not merely a successful mock call. */
  assert(last_pixels[1] == 0x7c && last_pixels[2] == 0x12);
  assert(last_pixels[3] == 0x12 && last_pixels[4] == 0x7c);
  assert(last_pixels[5] == 0);
  for (unsigned int i = 6; i < sizeof(last_pixels); i++)
    {
      assert(last_pixels[i] == 0);
    }
  memset(request.text, '~', AZ3166_SCREEN_COLUMNS);
  request.text[AZ3166_SCREEN_COLUMNS] = '\0';
  assert(az3166_peripheral_run(&io, &request) == 0);
  for (unsigned int failure = 1; failure <= 3; failure++)
    {
      setup();
      fail_at = failure;
      assert(az3166_peripheral_run(&io, &request) == -EIO);
    }
  for (unsigned int failure = 1; failure <= 17; failure++)
    {
      setup();
      fail_at = failure;
      assert(az3166_screen_blank(&io) == -EIO);
    }
}

static void test_large_screen_and_buttons(void)
{
  struct az3166_peripheral request =
    {.operation = AZ3166_SCREEN_LARGE, .value = 1, .text = "A"};
  static const uint8_t bottom[] = {0x3f, 0x3f, 3, 3, 3, 3, 0x3f, 0x3f, 0, 0};

  setup();
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(writes == 5); /* Two pages of position+pixels, then display on. */
  assert(last_position[1] == 0xb3 && last_position[3] == 1);
  /* Lower half of the 2x-scaled upstream 'A' glyph. */
  assert(memcmp(last_pixels + 1, bottom, sizeof(bottom)) == 0);
  for (unsigned int i = 1 + sizeof(bottom); i < sizeof(last_pixels); i++)
    {
      assert(last_pixels[i] == 0);
    }
  memset(request.text, '~', AZ3166_SCREEN_LARGE_COLUMNS);
  request.text[AZ3166_SCREEN_LARGE_COLUMNS] = '\0';
  request.value = AZ3166_SCREEN_LARGE_ROWS - 1;
  setup();
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(last_position[1] == 0xb7);
  for (unsigned int failure = 1; failure <= 5; failure++)
    {
      setup();
      fail_at = failure;
      assert(az3166_peripheral_run(&io, &request) == -EIO);
    }
  setup();
  request.value = AZ3166_SCREEN_LARGE_ROWS;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.value = 0;
  request.text[AZ3166_SCREEN_LARGE_COLUMNS] = '~';
  request.text[AZ3166_SCREEN_LARGE_COLUMNS + 1] = '\0';
  assert(az3166_peripheral_run(&io, &request) == -E2BIG);
  request.text[0] = '\n';
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  assert(writes == 0 && calls == 0);

  request = (struct az3166_peripheral){.operation = AZ3166_BUTTONS};
  request.reading[0] = request.reading[1] = 77;
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(calls == 1 && writes == 0);
  assert(request.reading[AZ3166_BUTTON_A] == 1 &&
         request.reading[AZ3166_BUTTON_B] == 0);
  request.target = 1;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
}

static void test_medium_screen(void)
{
  struct az3166_peripheral request =
    {.operation = AZ3166_SCREEN_MEDIUM, .value = 1, .text = "A A"};
  /* Lower page of upstream 7x13 'A' (rows 7..12), one blank top pixel. */
  static const uint8_t bottom[] = {0x0f, 1, 1, 1, 1, 0x0f, 0};

  setup();
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(writes == 5);
  assert(last_position[1] == 0xb3 && last_position[3] == 1);
  assert(memcmp(last_pixels + 1, bottom, sizeof(bottom)) == 0);
  assert(memcmp(last_pixels + 1 + 14, bottom, sizeof(bottom)) == 0);
  for (unsigned int i = 8; i < 15; i++)
    {
      assert(last_pixels[i] == 0);
    }
  for (unsigned int i = 22; i < sizeof(last_pixels); i++)
    {
      assert(last_pixels[i] == 0);
    }
  memset(request.text, '~', AZ3166_SCREEN_MEDIUM_COLUMNS);
  request.text[AZ3166_SCREEN_MEDIUM_COLUMNS] = '\0';
  request.value = AZ3166_SCREEN_MEDIUM_ROWS - 1;
  setup();
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(last_position[1] == 0xb7);
  for (unsigned int failure = 1; failure <= 5; failure++)
    {
      setup();
      fail_at = failure;
      assert(az3166_peripheral_run(&io, &request) == -EIO);
    }
  setup();
  request.value = AZ3166_SCREEN_MEDIUM_ROWS;
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  request.value = 0;
  request.text[AZ3166_SCREEN_MEDIUM_COLUMNS] = '~';
  request.text[AZ3166_SCREEN_MEDIUM_COLUMNS + 1] = '\0';
  assert(az3166_peripheral_run(&io, &request) == -E2BIG);
  request.text[0] = '\n';
  assert(az3166_peripheral_run(&io, &request) == -EINVAL);
  assert(writes == 0 && calls == 0);
}

static void test_conversions(void)
{
  struct az3166_peripheral request = {.operation = AZ3166_SENSOR};
  setup();
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(request.reading[0] == 20000 && request.reading[1] == 50000);
  assert(!powered[0x5f]);
  request.target = AZ3166_LPS22HB;
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(request.reading[0] == 100000000 && request.reading[1] == -12340);
  request.target = AZ3166_LSM6DSL;
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(request.reading[0] == -1998848);
  assert(request.reading[1] == 1998787);
  assert(request.reading[2] == 6100);
  assert(request.reading[3] == -286720000);
  assert(request.reading[4] == 286711250);
  assert(request.reading[5] == 875000);
  assert(!powered[0x6a]);
  request.target = AZ3166_LIS2MDL;
  assert(az3166_peripheral_run(&io, &request) == 0);
  assert(request.reading[0] == -4915200);
  assert(request.reading[1] == 4915050);
  assert(request.reading[2] == 15000);
  assert(!powered[0x1e]);
}

static void test_sensor_failures(void)
{
  const uint8_t addresses[] = {0x5f, 0x5c, 0x6a, 0x1e};
  const uint8_t id_regs[] = {0x0f, 0x0f, 0x0f, 0x4f};
  struct az3166_peripheral request = {.operation = AZ3166_SENSOR};
  for (unsigned int sensor = 0; sensor < AZ3166_SENSOR_COUNT; sensor++)
    {
      unsigned int total;
      request.target = sensor;
      setup();
      assert(az3166_peripheral_run(&io, &request) == 0);
      total = calls;
      /* Every bus stage, including cleanup failures, must reach the caller. */
      for (unsigned int failure = 1; failure <= total; failure++)
        {
          setup();
          fail_at = failure;
          memset(request.reading, 0x7f, sizeof(request.reading));
          assert(az3166_peripheral_run(&io, &request) == -EIO);
          assert_empty(&request);
        }
      setup();
      registers[addresses[sensor]][id_regs[sensor]] = 0xff;
      assert(az3166_peripheral_run(&io, &request) == -ENODEV);
      assert(writes == 0);
      setup();
      not_ready = true;
      assert(az3166_peripheral_run(&io, &request) == -ETIMEDOUT);
      assert(sleeps == 50 && !powered[addresses[sensor]]);
      assert_empty(&request);
      setup();
      not_ready = interrupted = true;
      assert(az3166_peripheral_run(&io, &request) == -EINTR);
      assert(sleeps == 1 && !powered[addresses[sensor]]);
    }
  setup();
  request.target = AZ3166_HTS221;
  put16(0x5f, 0x3a, -1000);
  assert(az3166_peripheral_run(&io, &request) == -ERANGE);
  assert(writes == 0);
  setup();
  put16(0x5f, 0x2a, 32767);
  assert(az3166_peripheral_run(&io, &request) == -ERANGE);
  assert_empty(&request);
  setup();
  request.target = AZ3166_LPS22HB;
  registers[0x5c][0x2a] = 0xff;
  assert(az3166_peripheral_run(&io, &request) == -ERANGE);
  assert_empty(&request);
  setup();
  request.target = AZ3166_HTS221;
  registers[0x5f][0x30] = 0;
  registers[0x5f][0x31] = 200;
  put16(0x5f, 0x36, -32768);
  put16(0x5f, 0x3a, -32767);
  put16(0x5f, 0x28, 10182); /* 4,295,000,000 must not narrow to 32,704. */
  assert(az3166_peripheral_run(&io, &request) == -ERANGE);
  assert_empty(&request);
  setup();
  request.target = AZ3166_LPS22HB;
  registers[0x5c][0x0f] = 0xbd; /* SDK legacy ID is not an LPS22HB. */
  assert(az3166_peripheral_run(&io, &request) == -ENODEV);
  assert(writes == 0);
}

int main(void)
{
  test_validation();
  test_screen();
  test_large_screen_and_buttons();
  test_medium_screen();
  test_conversions();
  test_sensor_failures();
  puts("peripheral driver tests passed");
  return 0;
}
