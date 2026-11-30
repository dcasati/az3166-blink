/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_PERIPHERALS_H
#define AZ3166_PERIPHERALS_H

#include <stdint.h>
#include <sys/boardctl.h>

/* +0 and +1 belong to the append-only Wi-Fi journal. */
#define AZ3166_PERIPHERAL (BOARDIOC_USER + 2)
#define AZ3166_SCREEN_COLUMNS 21
#define AZ3166_SCREEN_ROWS 8
/* Double-size text: each row spans two OLED pages (16 pixels tall). */
#define AZ3166_SCREEN_LARGE_COLUMNS 10
#define AZ3166_SCREEN_LARGE_ROWS 4
/* 7x13 text: same 16-pixel rows as large text, 7-pixel pitch. */
#define AZ3166_SCREEN_MEDIUM_COLUMNS 18
#define AZ3166_SCREEN_MEDIUM_ROWS 4

enum az3166_operation
{
  AZ3166_LED,
  AZ3166_SCREEN_CLEAR,
  AZ3166_SCREEN_TEXT,
  AZ3166_SENSOR,
  AZ3166_SCREEN_LARGE,
  AZ3166_BUTTONS,
  AZ3166_SCREEN_MEDIUM
};

enum az3166_button
{
  AZ3166_BUTTON_A,
  AZ3166_BUTTON_B,
  AZ3166_BUTTON_COUNT
};

enum az3166_led
{
  AZ3166_LED_WIFI,
  AZ3166_LED_AZURE,
  AZ3166_LED_USER,
  AZ3166_LED_RED,
  AZ3166_LED_GREEN,
  AZ3166_LED_BLUE,
  AZ3166_LED_COUNT
};

enum az3166_sensor
{
  AZ3166_HTS221,
  AZ3166_LPS22HB,
  AZ3166_LSM6DSL,
  AZ3166_LIS2MDL,
  AZ3166_SENSOR_COUNT
};

struct az3166_peripheral
{
  uint8_t operation;
  uint8_t target;
  uint8_t value; /* LED boolean, OLED row or large/medium OLED row. */
  char text[AZ3166_SCREEN_COLUMNS + 1]; /* Printable ASCII, NUL required. */
  /* HTS221: mC, milli-%RH; LPS22HB: mPa, mC;
   * LSM6DSL: XYZ micro-g, XYZ micro-degrees/s; LIS2MDL: XYZ nT;
   * buttons: [A, B], 1 while pressed.
   * Only valid after success; unused elements are zero.
   */
  int32_t reading[6];
};

int az3166_peripheral_ioctl(uintptr_t arg);
int az3166_peripheral_initialize(void);

#endif
