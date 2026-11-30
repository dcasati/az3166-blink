/* SPDX-License-Identifier: Apache-2.0 */
#define _DEFAULT_SOURCE 1
#include <assert.h>
#include "board/src/az3166_peripherals.c"

static struct i2c_master_s bus = {1};
static unsigned int configurations;
static unsigned int led_writes;
static unsigned int bus_initializations;
static unsigned int transfers;
static unsigned int fail_at;
static int gpio_error;
static bool bus_absent;
static bool nested;
static unsigned int button_configurations;
static unsigned int button_reads;
static bool button_a_level = true;

int stm32_configgpio(uint32_t pin)
{
  static const unsigned int pins[] = {0x12, 0x0f, 0x2d, 0x14, 0x13, 0x27};
  if (pin & GPIO_INPUT)
    {
      /* Buttons are configured while the adapter guard is held. */
      assert(atomic_flag_test_and_set(&g_peripheral_busy));
      assert(pin == GPIO_BUTTON_A || pin == GPIO_BUTTON_B);
      assert(pin & GPIO_PULLUP);
      if (gpio_error)
        {
          return gpio_error;
        }
      button_configurations++;
      return 0;
    }
  assert((pin & 0xff) == pins[configurations % 6]);
  assert(pin & GPIO_OUTPUT_CLEAR);
  if (gpio_error)
    {
      return gpio_error;
    }
  configurations++;
  return 0;
}

bool stm32_gpioread(uint32_t pin)
{
  assert(pin == GPIO_BUTTON_A || pin == GPIO_BUTTON_B);
  button_reads++;
  return pin == GPIO_BUTTON_A ? button_a_level : true;
}

void stm32_gpiowrite(uint32_t pin, bool on)
{
  assert(pin == GPIO_LED_BLUE && on);
  led_writes++;
}

struct i2c_master_s *stm32_i2cbus_initialize(int port)
{
  assert(port == 1);
  bus_initializations++;
  return bus_absent ? NULL : &bus;
}

int mock_i2c_transfer(struct i2c_master_s *dev, struct i2c_msg_s *msg, int count)
{
  struct az3166_peripheral other = {.operation = AZ3166_LED};
  assert(dev == &bus && (count == 1 || count == 2));
  assert(atomic_flag_test_and_set(&g_peripheral_busy));
  if (nested)
    {
      assert(az3166_peripheral_ioctl((uintptr_t)&other) == -EBUSY);
    }
  transfers++;
  for (int i = 0; i < count; i++)
    {
      assert(msg[i].frequency == 100000 && msg[i].addr == msg[0].addr);
      assert(msg[i].length > 0 && msg[i].length <= 129);
    }
  if (transfers == fail_at)
    {
      return -ETIMEDOUT;
    }
  if (count == 2)
    {
      assert(msg[0].flags == 0 && msg[0].length == 1);
      assert(msg[1].flags == I2C_M_READ);
      assert(msg[0].addr == 0x5f && msg[0].buffer[0] == 0x0f);
      memset(msg[1].buffer, 0xff, msg[1].length); /* Reject wrong silicon. */
    }
  else
    {
      assert(msg[0].flags == 0 && msg[0].addr == 0x3c);
    }
  return count;
}

int main(void)
{
  struct az3166_peripheral request =
    {.operation = AZ3166_LED, .target = AZ3166_LED_BLUE, .value = 1};
  unsigned int before;
  gpio_error = -EIO;
  assert(az3166_peripheral_initialize() == -EIO);
  assert(bus_initializations == 0);
  gpio_error = 0;
  bus_absent = true;
  assert(az3166_peripheral_initialize() == -ENODEV);
  assert(configurations == 6 && transfers == 0);
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == 0);
  assert(led_writes == 1 && bus_initializations == 1);
  assert(az3166_peripheral_ioctl(0) == -EINVAL);
  request.target = 255;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -EINVAL);
  assert(led_writes == 1 && transfers == 0);

  bus_absent = false;
  nested = true;
  assert(az3166_peripheral_initialize() == 0);
  assert(bus_initializations == 2 && transfers == 17);
  assert(g_screen_ready);
  request.operation = AZ3166_SCREEN_TEXT;
  request.target = 0;
  request.value = 2;
  strcpy(request.text, "Hello");
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == 0);
  assert(transfers == 20 && bus_initializations == 2);
  fail_at = transfers + 2;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -ETIMEDOUT);
  assert(!g_screen_ready);
  fail_at = 0;
  before = transfers;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == 0);
  assert(transfers == before + 20); /* Retry reinitializes/clears first. */

  request.operation = AZ3166_SENSOR;
  request.target = AZ3166_HTS221;
  request.reading[0] = 123456;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -ENODEV);
  assert(request.reading[0] == 123456); /* No fabricated successful output. */
  assert(g_screen_ready);

  /* Model a forced termination that never ran the guard release. */
  assert(!atomic_flag_test_and_set(&g_peripheral_busy));
  before = transfers;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -EBUSY);
  assert(az3166_peripheral_initialize() == -EBUSY);
  assert(transfers == before);
  atomic_flag_clear(&g_peripheral_busy);

  /* Button configuration failure is reported and leaves buttons unready. */
  request = (struct az3166_peripheral){.operation = AZ3166_BUTTONS};
  gpio_error = -EIO;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -EIO);
  assert(!atomic_load(&g_buttons_ready) && button_reads == 0);
  gpio_error = 0;
  before = transfers;
  button_a_level = false; /* Active low: A pressed, B released. */
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == 0);
  assert(button_configurations == 2 && button_reads == 2);
  assert(request.reading[AZ3166_BUTTON_A] == 1 &&
         request.reading[AZ3166_BUTTON_B] == 0);
  /* Once configured, polling neither reconfigures nor needs the I2C guard. */
  assert(!atomic_flag_test_and_set(&g_peripheral_busy));
  button_a_level = true;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == 0);
  atomic_flag_clear(&g_peripheral_busy);
  assert(button_configurations == 2 && button_reads == 4);
  assert(request.reading[AZ3166_BUTTON_A] == 0 && transfers == before);
  request.target = 1;
  assert(az3166_peripheral_ioctl((uintptr_t)&request) == -EINVAL);
  return 0;
}
