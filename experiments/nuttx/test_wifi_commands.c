/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_storage.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static unsigned char flash[WIFI_STORAGE_SIZE];
static int geometry_bad;
static int write_calls;
static int lock_calls;
static int short_write;
static int lock_error;
static int secret_error;
static int association_error;
static int associations;
static unsigned int cache;

int az3166_peripheral_ioctl(uintptr_t arg)
{
  return arg == 123 ? 17 : -EINVAL;
}

static void *read_mapping(void *dest, const void *src, size_t length)
{
  uintptr_t address = (uintptr_t)src;
  assert(address >= WIFI_STORAGE_BASE);
  assert(address - WIFI_STORAGE_BASE + length <= sizeof(flash));
  return memcpy(dest, flash + address - WIFI_STORAGE_BASE, length);
}

#define CONFIG_ARCH_CHIP_STM32F412ZG 1
#define memcpy read_mapping
#include "board/src/az3166_storage.c"
#undef memcpy

size_t up_progmem_getaddress(size_t page)
{
  assert(page == 11);
  return geometry_bad ? 0 : WIFI_STORAGE_BASE;
}

size_t up_progmem_erasesize(size_t page)
{
  assert(page == 11);
  return WIFI_STORAGE_SIZE;
}

ssize_t up_progmem_write(size_t address, const void *data, size_t length)
{
  const unsigned char *p = data;
  assert(address >= WIFI_STORAGE_BASE);
  assert(address - WIFI_STORAGE_BASE + length <= sizeof(flash));
  write_calls++;
  if (short_write)
    {
      return length - 2;
    }
  for (size_t i = 0; i < length; i++)
    {
      flash[address - WIFI_STORAGE_BASE + i] &= p[i];
    }
  return length;
}

int stm32_flash_lock(void)
{
  lock_calls++;
  return lock_error;
}

void modifyreg32(uintptr_t address, uint32_t clear, uint32_t set)
{
  assert(address == STM32_FLASH_ACR);
  cache = (cache & ~clear) | set;
}

int nxmutex_lock(mutex_t *mutex)
{
  assert(*mutex == 0);
  *mutex = 1;
  return 0;
}

int nxmutex_unlock(mutex_t *mutex)
{
  assert(*mutex == 1);
  *mutex = 0;
  return 0;
}

int boardctl(unsigned int command, uintptr_t argument)
{
  int ret = board_ioctl(command, argument);
  if (ret < 0)
    {
      errno = -ret;
      return -1;
    }
  return ret;
}

int read_secret(const char *prompt, char *buffer, size_t size)
{
  (void)prompt;
  assert(size >= sizeof("test-passphrase"));
  strcpy(buffer, "test-passphrase");
  return secret_error;
}

void clear_secret(void *buffer, size_t size)
{
  volatile unsigned char *p = buffer;
  while (size--)
    {
      *p++ = 0;
    }
}

int wifi_associate(const char *ssid, const char *passphrase)
{
  assert(strcmp(ssid, "test-ssid") == 0);
  assert(strcmp(passphrase, "test-passphrase") == 0);
  associations++;
  return association_error;
}

#define main wifi_save_command
#include "apps/wifi_save_main.c"
#undef main
#define main wifi_load_command
#include "apps/wifi_load_main.c"
#undef main

int main(void)
{
  char *save[] = {"wifi_save", "test-ssid"};
  char *load[] = {"wifi_load"};
  struct wifi_profile profile;
  uint32_t word = 0;
  int before;

  memset(flash, 0xff, sizeof(flash));
  assert(wifi_load_command(1, load) == 1 && associations == 0);
  assert(wifi_save_command(1, save) == 1 && write_calls == 0);
  secret_error = -EINVAL;
  assert(wifi_save_command(2, save) == 1 && write_calls == 0);
  secret_error = 0;
  geometry_bad = 1;
  assert(wifi_save_command(2, save) == 1 && write_calls == 0);
  geometry_bad = 0;
  assert(wifi_save_command(2, save) == 0 && write_calls > 0);
  assert(lock_calls == write_calls && cache == FLASH_ACR_DCEN);
  assert(wifi_load_command(1, load) == 0 && associations == 1);
  association_error = -EIO;
  assert(wifi_load_command(1, load) == 1 && associations == 2);
  assert(g_storage_lock == 0);
  assert(board_ioctl(0, (uintptr_t)&profile) == -ENOTTY);
  assert(board_ioctl(AZ3166_PERIPHERAL, 123) == 17);
  assert(board_ioctl(AZ3166_PERIPHERAL, 0) == -EINVAL);
  assert(board_ioctl(AZ3166_WIFI_LOAD, 0) == -EINVAL);
  before = write_calls;
  assert(storage_write(NULL, WIFI_STORAGE_SIZE - 2, &word, 4) == -EFAULT);
  assert(storage_write(NULL, 0, &word, WIFI_STORAGE_SIZE + 4) == -EFAULT);
  assert(storage_read(NULL, WIFI_STORAGE_SIZE, &word, 1) == -EFAULT);
  assert(write_calls == before);
  short_write = 1;
  assert(storage_write(NULL, 512, &word, 4) == -EIO);
  assert(lock_calls == write_calls && cache == FLASH_ACR_DCEN);
  short_write = 0;
  lock_error = -EIO;
  assert(storage_write(NULL, 512, &word, 4) == -EIO);
  assert(lock_calls == write_calls && cache == FLASH_ACR_DCEN);
  puts("Wi-Fi commands and board adapter: save/load, dispatch, bounds and failures pass");
  return 0;
}
