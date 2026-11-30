/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/board.h>
#include <nuttx/clock.h>
#include <nuttx/fs/fs.h>
#include <nuttx/sdio.h>
#include <nuttx/wqueue.h>
#include <nuttx/wireless/ieee80211/bcmf_board.h>
#include <nuttx/wireless/ieee80211/bcmf_sdio.h>
#include <arch/board/board.h>
#include <arch/board/afterboot.h>
#include <arch/board/peripherals.h>
#include <arch/board/wifi_boot.h>
#include <errno.h>
#include <stdint.h>
#include <sys/stat.h>
#include <syslog.h>

#include "stm32.h"
#include "stm32_gpio.h"
#include "stm32_sdio.h"
#include "arm_internal.h"
#include "nvic.h"
#include "data_nor.h"
#include "ip_display.h"

static struct sdio_dev_s *g_wlan_sdio;
static int (*g_wlan_irq)(void *);
static void *g_wlan_irq_arg;
static struct work_s g_wlan_poll;

static void az3166_wlan_poll(void *arg)
{
  irqstate_t flags;
  int ret = 0;

  flags = enter_critical_section();
  if (g_wlan_irq != NULL)
    {
      g_wlan_irq(g_wlan_irq_arg);
      ret = work_queue(HPWORK, &g_wlan_poll, az3166_wlan_poll, NULL,
                       MSEC2TICK(20));
    }

  leave_critical_section(flags);
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: WLAN poll scheduling failed: %d\n", ret);
    }
}

void stm32_boardinitialize(void)
{
  /* The vendor bootloader leaves SLEEPDEEP set; WFI would stop the PLL. */
  modifyreg32(NVIC_SYSCON,
              NVIC_SYSCON_SLEEPDEEP | NVIC_SYSCON_SLEEPONEXIT, 0);
}

void bcmf_board_initialize(int minor)
{
  if (minor == 0)
    {
      stm32_configgpio(GPIO_WLAN_RESET);
      /* Match the SDK's internal-radio-clock mode, not the EMW3162 MCO. */
      stm32_configgpio(GPIO_WLAN_32K);
    }
}

void bcmf_board_reset(int minor, bool reset)
{
  if (minor == 0)
    {
      if (reset)
        {
          irqstate_t flags = enter_critical_section();

          g_wlan_irq = NULL;
          leave_critical_section(flags);
        }

      stm32_gpiowrite(GPIO_WLAN_RESET, !reset);
    }
}

void bcmf_board_power(int minor, bool power)
{
  /* The module has no separately controlled Wi-Fi power pin. */
}

void bcmf_board_setup_oob_irq(int minor, int (*func)(void *), void *arg)
{
  if (minor == 0 && g_wlan_sdio != NULL)
    {
      irqstate_t flags;
      int ret = 0;

      flags = enter_critical_section();
      g_wlan_irq_arg = arg;
      g_wlan_irq = func;
      /* Bring-up mode: poll status until hardware IRQ delivery is qualified.
       * HPWORK must preempt the driver's initial no-credit transmit loop.
       */
      if (func != NULL && work_available(&g_wlan_poll))
        {
          ret = work_queue(HPWORK, &g_wlan_poll, az3166_wlan_poll, NULL,
                           MSEC2TICK(20));
        }

      leave_critical_section(flags);
      if (ret < 0)
        {
          syslog(LOG_ERR, "AZ3166: WLAN poll setup failed: %d\n", ret);
        }
    }
}

bool bcmf_board_etheraddr(struct ether_addr *address)
{
  uint64_t hash = UINT64_C(14695981039346656037);
  const volatile uint8_t *uid = (const volatile uint8_t *)0x1fff7a10;
  unsigned int i;

  for (i = 0; i < 12; i++)
    {
      hash = (hash ^ uid[i]) * UINT64_C(1099511628211);
    }

  address->ether_addr_octet[0] = 0x02;
  for (i = 1; i < 6; i++)
    {
      address->ether_addr_octet[i] = hash >> (8 * (i - 1));
    }

  return true;
}

void board_late_initialize(void)
{
  bool home_ready;
  int ret;

  ret = az3166_peripheral_initialize();
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: peripheral initialization failed: %d\n", ret);
    }

  ret = nx_mount(NULL, "/proc", "procfs", 0, NULL);
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: procfs mount failed: %d\n", ret);
    }

  ret = nx_mount(NULL, "/data", "tmpfs", 0, NULL);
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: RAM filesystem mount failed: %d\n", ret);
      return;
    }

  ret = nx_mount(NULL, "/tmp", "tmpfs", 0, NULL);
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: temporary filesystem mount failed: %d\n", ret);
      return;
    }

  ret = az3166_data_mount();
  home_ready = ret >= 0;
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: persistent home unavailable: %d; "
             "no RAM fallback or destructive recovery\n", ret);
    }

#ifdef CONFIG_IEEE80211_BROADCOM_FWFILES
  extern int az3166_radio_verify(void);
  ret = az3166_radio_verify();
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: radio firmware integrity/availability failure: %d\n",
             ret);
      goto run_afterboot;
    }
#endif
  g_wlan_sdio = sdio_initialize(0);
  if (g_wlan_sdio == NULL)
    {
      syslog(LOG_ERR, "AZ3166: SDIO initialization failed\n");
      goto run_afterboot;
    }

  ret = bcmf_sdio_initialize(0, g_wlan_sdio);
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: BCM43362 initialization failed: %d\n", ret);
      goto run_afterboot;
    }

  syslog(LOG_INFO, "AZ3166: BCM43362 driver registered; test wlan0 with wapi\n");
  ret = az3166_ip_display_start();
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: IP display startup failed: %d\n", ret);
    }
  ret = az3166_wifi_boot_start();
  if (ret < 0)
    {
      syslog(LOG_ERR, "AZ3166: Wi-Fi boot task failed to start: %d\n", ret);
    }

run_afterboot:
  if (home_ready)
    {
      ret = az3166_afterboot_start();
      if (ret < 0)
        {
          syslog(LOG_ERR, "AZ3166: afterboot task failed to start: %d\n", ret);
        }
    }
}
