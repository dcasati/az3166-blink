#include <bsp.h>
#include <bsp/io.h>
#include <bsp/start.h>
#include <stdint.h>

const stm32f4_gpio_config stm32f4_start_config_gpio[] = {
  STM32F4_PIN_USART(0, 11, STM32F4_GPIO_AF_USART6),
  STM32F4_PIN_USART(0, 12, STM32F4_GPIO_AF_USART6),
  STM32F4_GPIO_CONFIG_TERMINAL
};

void BSP_START_TEXT_SECTION bsp_start_hook_1(void)
{
  volatile uint32_t *scr = (volatile uint32_t *)0xe000ed10;

  /* The retained vendor bootloader leaves deep sleep selected. */
  *scr &= ~UINT32_C(6);
  bsp_start_copy_sections();
  bsp_start_clear_bss();
}
