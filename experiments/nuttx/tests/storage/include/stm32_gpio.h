/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#define GPIO_ALT (1 << 16)
#define GPIO_AF9 (9 << 8)
#define GPIO_AF10 (10 << 8)
#define GPIO_SPEED_50MHz (1 << 20)
#define GPIO_PULLUP (1 << 24)
#define GPIO_OUTPUT (1 << 25)
#define GPIO_OUTPUT_SET (1 << 26)
#define GPIO_PORTA 0
#define GPIO_PORTB (1 << 4)
#define GPIO_PORTC (2 << 4)
#define GPIO_PIN1 1
#define GPIO_PIN4 4
#define GPIO_PIN5 5
#define GPIO_PIN6 6
#define GPIO_PIN7 7
#define GPIO_PIN11 11
int stm32_configgpio(uint32_t pin);
