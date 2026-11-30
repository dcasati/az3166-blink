/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_PERIPHERAL_DRIVER_H
#define AZ3166_PERIPHERAL_DRIVER_H

#include <stddef.h>
#include <stdint.h>
#include "../include/peripherals.h"

/* Private transport, not an arbitrary-address user API. Called under one lock. */
struct az3166_peripheral_io
{
  int (*read)(uint8_t address, uint8_t reg, uint8_t *data, size_t length);
  int (*write)(uint8_t address, const uint8_t *data, size_t length);
  int (*sleep)(unsigned int usec);
  int (*led)(unsigned int target, unsigned int on);
  int (*buttons)(int32_t *pressed); /* Writes AZ3166_BUTTON_COUNT values. */
};

int az3166_peripheral_validate(const struct az3166_peripheral *request);
int az3166_peripheral_run(const struct az3166_peripheral_io *io,
                         struct az3166_peripheral *request);
int az3166_screen_blank(const struct az3166_peripheral_io *io);

#endif
