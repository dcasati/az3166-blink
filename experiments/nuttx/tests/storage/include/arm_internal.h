/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
uint32_t getreg32(uint32_t address);
uint8_t getreg8(uint32_t address);
void putreg32(uint32_t value, uint32_t address);
void putreg8(uint8_t value, uint32_t address);
void modifyreg32(uint32_t address, uint32_t clear, uint32_t set);
