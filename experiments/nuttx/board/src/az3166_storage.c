/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/board.h>
#include <nuttx/mutex.h>
#include <nuttx/progmem.h>
#include <sys/boardctl.h>
#include <arch/board/wifi_storage.h>
#include <arch/board/peripherals.h>
#include <errno.h>
#include <string.h>
#include "stm32_flash.h"
#include "arm_internal.h"

#ifndef CONFIG_ARCH_CHIP_STM32F412ZG
#  error "Wi-Fi journal geometry is only qualified for STM32F412ZG"
#endif

static mutex_t g_storage_lock = NXMUTEX_INITIALIZER;

static int storage_read(void *arg, size_t offset, void *data, size_t length)
{
  if (offset > WIFI_STORAGE_SIZE || length > WIFI_STORAGE_SIZE - offset)
    {
      return -EFAULT;
    }
  memcpy(data, (const void *)(uintptr_t)(WIFI_STORAGE_BASE + offset), length);
  return 0;
}

static int storage_write(void *arg, size_t offset, const void *data,
                         size_t length)
{
  ssize_t written;
  int ret;

  if (offset > WIFI_STORAGE_SIZE || length > WIFI_STORAGE_SIZE - offset ||
      offset % 4 != 0 || length % 4 != 0)
    {
      return -EFAULT;
    }

  written = up_progmem_write(WIFI_STORAGE_BASE + offset, data, length);
  ret = stm32_flash_lock();

  /* The upstream driver's error paths can leave the data cache disabled. */
  modifyreg32(STM32_FLASH_ACR, FLASH_ACR_DCEN, 0);
  modifyreg32(STM32_FLASH_ACR, 0, FLASH_ACR_DCRST);
  modifyreg32(STM32_FLASH_ACR, FLASH_ACR_DCRST, FLASH_ACR_DCEN);
  if (ret < 0)
    {
      return ret;
    }
  return written == (ssize_t)length ? 0 : (written < 0 ? written : -EIO);
}

int board_ioctl(unsigned int cmd, uintptr_t arg)
{
  const struct wifi_storage storage = {storage_read, storage_write, NULL};
  struct wifi_profile *profile = (struct wifi_profile *)arg;
  int ret;

  if (cmd == AZ3166_PERIPHERAL)
    {
      return az3166_peripheral_ioctl(arg);
    }
  if (cmd != AZ3166_WIFI_SAVE && cmd != AZ3166_WIFI_LOAD)
    {
      return -ENOTTY;
    }
  if (profile == NULL)
    {
      return -EINVAL;
    }
  if (up_progmem_getaddress(11) != WIFI_STORAGE_BASE ||
      up_progmem_erasesize(11) != WIFI_STORAGE_SIZE)
    {
      return -ENODEV;
    }

  ret = nxmutex_lock(&g_storage_lock);
  if (ret < 0)
    {
      return ret;
    }
  ret = cmd == AZ3166_WIFI_SAVE ? wifi_storage_save(&storage, profile) :
                                wifi_storage_load(&storage, profile);
  nxmutex_unlock(&g_storage_lock);
  return ret;
}
