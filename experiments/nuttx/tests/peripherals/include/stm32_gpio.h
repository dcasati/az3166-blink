#ifndef AZ_TEST_GPIO_H
#define AZ_TEST_GPIO_H
#include <stdbool.h>
#include <stdint.h>
#define GPIO_OUTPUT (1u << 16)
#define GPIO_PUSHPULL (1u << 17)
#define GPIO_OUTPUT_CLEAR (1u << 18)
#define GPIO_SPEED_2MHz (1u << 19)
#define GPIO_PORTA 0
#define GPIO_PORTB 0x10
#define GPIO_PORTC 0x20
#define GPIO_PIN2 2
#define GPIO_PIN3 3
#define GPIO_PIN4 4
#define GPIO_PIN7 7
#define GPIO_PIN13 13
#define GPIO_PIN15 15
#define GPIO_PIN10 10
#define GPIO_INPUT (1u << 20)
#define GPIO_PULLUP (1u << 21)
int stm32_configgpio(uint32_t pin);
void stm32_gpiowrite(uint32_t pin, bool on);
bool stm32_gpioread(uint32_t pin);
#endif
