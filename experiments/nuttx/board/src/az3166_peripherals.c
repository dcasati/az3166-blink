/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/i2c/i2c_master.h>
#include <arch/board/board.h>
#include <errno.h>
#include <stdbool.h>
#include <stdatomic.h>
#include <string.h>
#include <unistd.h>
#include "stm32.h"
#include "stm32_gpio.h"
#include "stm32_i2c.h"
#include "peripheral_driver.h"

static atomic_flag g_peripheral_busy = ATOMIC_FLAG_INIT;
static struct i2c_master_s *g_i2c;
static bool g_screen_ready;
static bool g_leds_ready;
static atomic_bool g_buttons_ready;
static const uint32_t g_led_pins[] =
{
  GPIO_LED_WIFI, GPIO_LED_AZURE, GPIO_LED_USER,
  GPIO_LED_RED, GPIO_LED_GREEN, GPIO_LED_BLUE
};

static int bus_write(uint8_t address, const uint8_t *data, size_t length)
{
  struct i2c_msg_s message =
  {
    .frequency = 100000,
    .addr = address,
    .flags = 0,
    .buffer = (uint8_t *)data,
    .length = length
  };
  int ret = I2C_TRANSFER(g_i2c, &message, 1);
  return ret < 0 ? ret : 0;
}

static int bus_read(uint8_t address, uint8_t reg, uint8_t *data, size_t length)
{
  struct i2c_msg_s messages[] =
  {
    {.frequency = 100000, .addr = address, .flags = 0,
     .buffer = &reg, .length = 1},
    {.frequency = 100000, .addr = address, .flags = I2C_M_READ,
     .buffer = data, .length = length}
  };
  int ret = I2C_TRANSFER(g_i2c, messages, 2);
  return ret < 0 ? ret : 0;
}

static int delay_us(unsigned int usec)
{
  return usleep(usec) < 0 ? -errno : 0;
}

static int set_led(unsigned int target, unsigned int on)
{
  stm32_gpiowrite(g_led_pins[target], on != 0);
  return 0; /* GPIO has no electrical feedback. */
}

static int read_buttons(int32_t *pressed)
{
  /* Active low with pull-ups; one GPIO IDR read each, no shared bus. */
  pressed[AZ3166_BUTTON_A] = !stm32_gpioread(GPIO_BUTTON_A);
  pressed[AZ3166_BUTTON_B] = !stm32_gpioread(GPIO_BUTTON_B);
  return 0;
}

static const struct az3166_peripheral_io g_io =
{
  .read = bus_read,
  .write = bus_write,
  .sleep = delay_us,
  .led = set_led,
  .buttons = read_buttons
};

static int prepare_buttons(void)
{
  int ret = stm32_configgpio(GPIO_BUTTON_A);
  if (ret >= 0)
    {
      ret = stm32_configgpio(GPIO_BUTTON_B);
    }
  if (ret >= 0)
    {
      atomic_store(&g_buttons_ready, true);
    }
  return ret;
}

static int prepare_leds(void)
{
  int ret;
  if (!g_leds_ready)
    {
      for (unsigned int i = 0; i < AZ3166_LED_COUNT; i++)
        {
          ret = stm32_configgpio(g_led_pins[i]);
          if (ret < 0)
            {
              return ret;
            }
        }
      g_leds_ready = true;
    }
  return 0;
}

static int prepare_bus(void)
{
  if (g_i2c == NULL)
    {
      /* Single owner; do not register /dev/i2c or expose bus/address writes. */
      g_i2c = stm32_i2cbus_initialize(1);
    }
  return g_i2c == NULL ? -ENODEV : 0;
}

int az3166_peripheral_initialize(void)
{
  int ret;
  if (atomic_flag_test_and_set(&g_peripheral_busy))
    {
      return -EBUSY;
    }
  ret = prepare_leds();
  if (ret >= 0)
    {
      ret = prepare_bus();
    }
  if (ret >= 0)
    {
      ret = az3166_screen_blank(&g_io);
      g_screen_ready = ret >= 0;
    }
  atomic_flag_clear(&g_peripheral_busy);
  return ret;
}

int az3166_peripheral_ioctl(uintptr_t arg)
{
  struct az3166_peripheral request;
  struct az3166_peripheral *user = (struct az3166_peripheral *)arg;
  int ret;

  /* This existing flat build shares an address space; this is not an MPU
   * isolation boundary. Snapshot fixed-size input before validating it.
   */
  if (user == NULL)
    {
      return -EINVAL;
    }
  memcpy(&request, user, sizeof(request));
  ret = az3166_peripheral_validate(&request);
  if (ret < 0)
    {
      return ret;
    }
  if (request.operation == AZ3166_BUTTONS && atomic_load(&g_buttons_ready))
    {
      /* Frequent polling must not contend with OLED/sensor transactions. */
      ret = az3166_peripheral_run(&g_io, &request);
      if (ret >= 0)
        {
          memcpy(user->reading, request.reading, sizeof(request.reading));
        }
      return ret;
    }
  /* Nonblocking, including after a task is killed in a shared transaction:
   * fail closed with EBUSY until reset rather than hang another caller.
   */
  if (atomic_flag_test_and_set(&g_peripheral_busy))
    {
      return -EBUSY;
    }
  ret = request.operation == AZ3166_BUTTONS ? prepare_buttons() :
        prepare_leds();
  if (ret >= 0 && request.operation != AZ3166_LED &&
      request.operation != AZ3166_BUTTONS)
    {
      ret = prepare_bus();
    }
  if (ret >= 0 && (request.operation == AZ3166_SCREEN_TEXT ||
                   request.operation == AZ3166_SCREEN_LARGE ||
                   request.operation == AZ3166_SCREEN_MEDIUM) &&
      !g_screen_ready)
    {
      ret = az3166_screen_blank(&g_io);
    }
  if (ret >= 0)
    {
      ret = az3166_peripheral_run(&g_io, &request);
    }
  if (request.operation == AZ3166_SCREEN_CLEAR ||
      request.operation == AZ3166_SCREEN_TEXT ||
      request.operation == AZ3166_SCREEN_LARGE ||
      request.operation == AZ3166_SCREEN_MEDIUM)
    {
      g_screen_ready = ret >= 0;
    }
  if (ret >= 0)
    {
      memcpy(user->reading, request.reading, sizeof(request.reading));
    }
  atomic_flag_clear(&g_peripheral_busy);
  return ret;
}
