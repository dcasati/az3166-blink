/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include "board/src/data_qspi.c"

static uint32_t time_ticks;
static uint32_t regs[10];
static uint8_t memory[DATA_NOR_PAGE];
static size_t index_byte;
static bool timeout;
static bool error;
static int touches;

uint32_t clock_systime_ticks(void)
{
  return time_ticks++;
}

int nxsig_usleep(unsigned int usec)
{
  (void)usec;
  time_ticks++;
  return 0;
}

int stm32_configgpio(uint32_t pin)
{
  (void)pin;
  return 0;
}

uint32_t getreg32(uint32_t address)
{
  if (address == QSPI_SR)
    {
      return error ? QSPI_TEF : (timeout ? QSPI_BUSY :
                                QSPI_FTF | QSPI_TCF);
    }
  assert(address >= QSPI_BASE && address < QSPI_BASE + sizeof(regs));
  return regs[(address - QSPI_BASE) / 4];
}

uint8_t getreg8(uint32_t address)
{
  assert(address == QSPI_DR && index_byte < sizeof(memory));
  return memory[index_byte++];
}

void putreg32(uint32_t value, uint32_t address)
{
  assert(address >= QSPI_BASE && address < QSPI_BASE + sizeof(regs));
  regs[(address - QSPI_BASE) / 4] = value;
  touches++;
}

void putreg8(uint8_t value, uint32_t address)
{
  assert(address == QSPI_DR && index_byte < sizeof(memory));
  memory[index_byte++] = value;
}

void modifyreg32(uint32_t address, uint32_t clear, uint32_t set)
{
  (void)address;
  (void)clear;
  (void)set;
}

int main(void)
{
  uint8_t data[DATA_NOR_PAGE];
  const struct data_nor_ops *ops = az3166_data_qspi_initialize();
  assert(ops != NULL);
  memset(memory, 0x59, sizeof(memory));
  assert(ops->command(0x03, true, DATA_NOR_BASE, data, sizeof(data), true) == 0);
  assert(memcmp(data, memory, sizeof(data)) == 0);
  assert(getreg32(QSPI_AR) == DATA_NOR_BASE);
  assert(getreg32(QSPI_CCR) & (1 << 26));
  index_byte = 0;
  memset(data, 0xc3, sizeof(data));
  assert(ops->command(0x02, true, DATA_NOR_BASE, data, sizeof(data), false) == 0);
  assert(memcmp(data, memory, sizeof(data)) == 0);
  assert(!(getreg32(QSPI_CCR) & (1 << 26)));
  int prior = touches;
  assert(ops->command(0x03, true, DATA_NOR_BASE - 1, data, 1, true) == -EINVAL);
  assert(ops->command(0x02, true, 0x1fffff, data, 2, false) == -EINVAL);
  assert(ops->command(0x02, true, DATA_NOR_BASE + 255, data, 2, false) == -EINVAL);
  assert(ops->command(0x20, true, DATA_NOR_BASE + 1, NULL, 0, false) == -EINVAL);
  assert(ops->command(0xc7, false, 0, NULL, 0, false) == -EINVAL);
  assert(ops->command(0x01, false, 0, data, 1, false) == -EINVAL);
  assert(touches == prior);
  error = true;
  assert(ops->command(0x05, false, 0, data, 1, true) == -EIO);
  error = false;
  timeout = true;
  assert(ops->command(0x05, false, 0, data, 1, true) == -ETIMEDOUT);
  assert(touches == prior);
  puts("Real QSPI transport bounds, mode, unsupported mutation and timeout passed");
  return 0;
}
