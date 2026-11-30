/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/clock.h>
#include <nuttx/signal.h>
#include "data_nor.h"
#include "stm32_gpio.h"
#include "hardware/stm32_rcc.h"
#include "arm_internal.h"
#include <errno.h>

#ifndef CONFIG_ARCH_CHIP_STM32F412ZG
#  error "External flash controller is qualified only for STM32F412ZG"
#endif

/* STM32F412 CMSIS QUADSPI register layout. Indirect, single-line, bank 2. */
#define QSPI_BASE 0xa0001000
#define QSPI_CR   (QSPI_BASE + 0x00)
#define QSPI_DCR  (QSPI_BASE + 0x04)
#define QSPI_SR   (QSPI_BASE + 0x08)
#define QSPI_FCR  (QSPI_BASE + 0x0c)
#define QSPI_DLR  (QSPI_BASE + 0x10)
#define QSPI_CCR  (QSPI_BASE + 0x14)
#define QSPI_AR   (QSPI_BASE + 0x18)
#define QSPI_DR   (QSPI_BASE + 0x20)
#define QSPI_TEF  (1 << 0)
#define QSPI_TCF  (1 << 1)
#define QSPI_FTF  (1 << 2)
#define QSPI_BUSY (1 << 5)

static uint32_t milliseconds(void)
{
  return TICK2MSEC(clock_systime_ticks());
}

static void pause_poll(void)
{
  nxsig_usleep(1000);
}

static int wait_status(uint32_t mask, uint32_t value, uint32_t start)
{
  do
    {
      uint32_t status = getreg32(QSPI_SR);
      if (status & QSPI_TEF)
        {
          return -EIO;
        }
      if ((status & mask) == value)
        {
          return 0;
        }
    }
  while ((uint32_t)(milliseconds() - start) < 100);
  return -ETIMEDOUT;
}

static int transfer(uint8_t opcode, bool addressed, uint32_t address,
                    void *buffer, size_t length, bool read)
{
  if (addressed)
    {
      if (address < DATA_NOR_BASE ||
          address >= DATA_NOR_BASE + DATA_NOR_SIZE ||
          length > DATA_NOR_BASE + DATA_NOR_SIZE - address)
        {
          return -EINVAL;
        }
      if (opcode == 0x20)
        {
          if (read || length != 0 || address % DATA_NOR_SECTOR != 0)
            {
              return -EINVAL;
            }
        }
      else if ((opcode != 0x03 && opcode != 0x02) || length == 0 ||
               length > DATA_NOR_PAGE || read != (opcode == 0x03) ||
               (opcode == 0x02 &&
                length > DATA_NOR_PAGE - address % DATA_NOR_PAGE))
        {
          return -EINVAL;
        }
    }
  else if (!((opcode == 0x9f && read && length == 3) ||
             (opcode == 0x05 && read && length == 1) ||
             ((opcode == 0xab || opcode == 0x06) && !read && length == 0)))
    {
      return -EINVAL;
    }
  if (length > 0 && buffer == NULL)
    {
      return -EINVAL;
    }
  uint32_t start = milliseconds();
  int ret = wait_status(QSPI_BUSY, 0, start);
  if (ret < 0)
    {
      return ret;
    }
  putreg32(0x1b, QSPI_FCR);
  putreg32(length ? length - 1 : 0, QSPI_DLR);
  uint32_t config = opcode | (1 << 8);
  if (addressed)
    {
      config |= (1 << 10) | (2 << 12);
    }
  if (length > 0)
    {
      config |= (1 << 24);
    }
  if (read)
    {
      config |= (1 << 26);
    }
  putreg32(config, QSPI_CCR);
  if (addressed)
    {
      putreg32(address, QSPI_AR);
    }
  uint8_t *bytes = buffer;
  for (size_t i = 0; i < length; i++)
    {
      ret = wait_status(QSPI_FTF, QSPI_FTF, start);
      if (ret < 0)
        {
          return ret;
        }
      if (read)
        {
          bytes[i] = getreg8(QSPI_DR);
        }
      else
        {
          putreg8(bytes[i], QSPI_DR);
        }
    }
  ret = wait_status(QSPI_TCF, QSPI_TCF, start);
  if (ret == 0)
    {
      ret = wait_status(QSPI_BUSY, 0, start);
    }
  putreg32(0x1b, QSPI_FCR);
  return ret;
}

const struct data_nor_ops *az3166_data_qspi_initialize(void)
{
  static const uint32_t pins[] =
    {
      GPIO_ALT | GPIO_AF9 | GPIO_SPEED_50MHz | GPIO_PORTB | GPIO_PIN1,
      GPIO_ALT | GPIO_AF9 | GPIO_SPEED_50MHz | GPIO_PULLUP |
        GPIO_PORTC | GPIO_PIN11,
      GPIO_ALT | GPIO_AF10 | GPIO_SPEED_50MHz | GPIO_PORTA | GPIO_PIN6,
      GPIO_ALT | GPIO_AF10 | GPIO_SPEED_50MHz | GPIO_PORTA | GPIO_PIN7,
      GPIO_OUTPUT | GPIO_OUTPUT_SET | GPIO_SPEED_50MHz |
        GPIO_PORTC | GPIO_PIN4,
      GPIO_OUTPUT | GPIO_OUTPUT_SET | GPIO_SPEED_50MHz |
        GPIO_PORTC | GPIO_PIN5
    };
  static const struct data_nor_ops ops = {transfer, milliseconds, pause_poll};
  for (size_t i = 0; i < sizeof(pins) / sizeof(pins[0]); i++)
    {
      if (stm32_configgpio(pins[i]) < 0)
        {
          return NULL;
        }
    }
  modifyreg32(STM32_RCC_AHB3ENR, 0, RCC_AHB3ENR_QSPIEN);
  modifyreg32(STM32_RCC_AHB3RSTR, 0, RCC_AHB3RSTR_QSPIRST);
  modifyreg32(STM32_RCC_AHB3RSTR, RCC_AHB3RSTR_QSPIRST, 0);
  putreg32((20 << 16) | (3 << 8), QSPI_DCR);
  putreg32((3 << 24) | (1 << 7) | 1, QSPI_CR);
  return &ops;
}
