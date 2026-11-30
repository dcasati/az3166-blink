/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_DATA_NOR_H
#define AZ3166_DATA_NOR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define DATA_NOR_BASE UINT32_C(0x168000)
#define DATA_NOR_SIZE UINT32_C(0x98000)
#define DATA_NOR_SECTOR 4096
#define DATA_NOR_PAGE 256
#define DATA_NOR_HEADER 128
#define DATA_NOR_FILES_SIZE (DATA_NOR_SIZE - DATA_NOR_SECTOR)

struct data_nor_ops
{
  int (*command)(uint8_t opcode, bool addressed, uint32_t address,
                 void *buffer, size_t length, bool read);
  uint32_t (*milliseconds)(void);
  void (*pause)(void);
};

struct data_nor
{
  const struct data_nor_ops *ops;
  bool healthy;
};

int data_nor_init(struct data_nor *nor, const struct data_nor_ops *ops);
int data_nor_read(struct data_nor *nor, size_t offset, void *buffer, size_t size);
int data_nor_write(struct data_nor *nor, size_t offset,
                   const void *buffer, size_t size);
int data_nor_erase(struct data_nor *nor, size_t offset);
/* Returns 1 only when owned filesystem data is entirely blank, 0 otherwise. */
int data_nor_prepare(struct data_nor *nor);
const struct data_nor_ops *az3166_data_qspi_initialize(void);
int az3166_data_mount(void);

#endif
