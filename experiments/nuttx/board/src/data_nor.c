/* SPDX-License-Identifier: Apache-2.0 */
#include "data_nor.h"
#include <errno.h>
#include <string.h>

static int command(struct data_nor *nor, uint8_t opcode, bool addressed,
                   size_t offset, void *buffer, size_t length, bool read)
{
  if (!nor->healthy)
    {
      return -EIO;
    }
  int ret = nor->ops->command(opcode, addressed, DATA_NOR_BASE + offset,
                              buffer, length, read);
  if (ret < 0)
    {
      nor->healthy = false;
    }
  return ret;
}

static int ready(struct data_nor *nor, uint32_t timeout)
{
  uint32_t start = nor->ops->milliseconds();
  do
    {
      uint8_t status;
      int ret = command(nor, 0x05, false, 0, &status, 1, true);
      if (ret < 0)
        {
          return ret;
        }
      if (!(status & 1))
        {
          return 0;
        }
      nor->ops->pause();
    }
  while ((uint32_t)(nor->ops->milliseconds() - start) < timeout);
  nor->healthy = false;
  return -ETIMEDOUT;
}

static int enable_write(struct data_nor *nor)
{
  uint8_t status;
  int ret = ready(nor, 1000);
  if (ret == 0)
    {
      ret = command(nor, 0x06, false, 0, NULL, 0, false);
    }
  if (ret == 0)
    {
      ret = command(nor, 0x05, false, 0, &status, 1, true);
    }
  if (ret == 0 && (!(status & 2) || (status & 0x3c)))
    {
      nor->healthy = false;
      ret = -EROFS;
    }
  return ret;
}

int data_nor_init(struct data_nor *nor, const struct data_nor_ops *ops)
{
  uint8_t id[3];
  uint8_t status;
  nor->ops = ops;
  nor->healthy = true;
  int ret = command(nor, 0xab, false, 0, NULL, 0, false);
  ops->pause();
  if (ret == 0)
    {
      ret = ready(nor, 1000);
    }
  if (ret == 0)
    {
      ret = command(nor, 0x9f, false, 0, id, sizeof(id), true);
    }
  if (ret == 0 && memcmp(id, "\xc2\x23\x15", 3) != 0)
    {
      ret = -ENODEV;
    }
  if (ret == 0)
    {
      ret = command(nor, 0x05, false, 0, &status, 1, true);
      if (ret == 0 && (status & 0x3c))
        {
          ret = -EROFS;
        }
    }
  if (ret < 0)
    {
      nor->healthy = false;
    }
  return ret;
}

int data_nor_read(struct data_nor *nor, size_t offset, void *buffer, size_t size)
{
  if (offset > DATA_NOR_SIZE || size > DATA_NOR_SIZE - offset ||
      (size > 0 && buffer == NULL))
    {
      return -EINVAL;
    }
  while (size > 0)
    {
      size_t count = size < DATA_NOR_PAGE ? size : DATA_NOR_PAGE;
      int ret = command(nor, 0x03, true, offset, buffer, count, true);
      if (ret < 0)
        {
          return ret;
        }
      offset += count;
      buffer = (uint8_t *)buffer + count;
      size -= count;
    }
  return 0;
}

int data_nor_write(struct data_nor *nor, size_t offset,
                   const void *buffer, size_t size)
{
  uint8_t verify[DATA_NOR_PAGE];
  if (offset > DATA_NOR_SIZE || size > DATA_NOR_SIZE - offset ||
      (size > 0 && buffer == NULL))
    {
      return -EINVAL;
    }
  while (size > 0)
    {
      const uint8_t *data = buffer;
      size_t count = DATA_NOR_PAGE - offset % DATA_NOR_PAGE;
      if (count > size)
        {
          count = size;
        }
      int ret = data_nor_read(nor, offset, verify, count);
      if (ret < 0)
        {
          return ret;
        }
      for (size_t i = 0; i < count; i++)
        {
          if ((verify[i] & data[i]) != data[i])
            {
              return -EINVAL;
            }
        }
      ret = enable_write(nor);
      if (ret == 0)
        {
          ret = command(nor, 0x02, true, offset, (void *)data, count, false);
        }
      if (ret == 0)
        {
          ret = ready(nor, 25);
        }
      if (ret == 0)
        {
          ret = data_nor_read(nor, offset, verify, count);
        }
      if (ret < 0)
        {
          return ret;
        }
      if (memcmp(data, verify, count) != 0)
        {
          nor->healthy = false;
          return -EIO;
        }
      offset += count;
      buffer = data + count;
      size -= count;
    }
  return 0;
}

static int blank(struct data_nor *nor, size_t offset, size_t size)
{
  uint8_t buffer[DATA_NOR_PAGE];
  while (size > 0)
    {
      size_t count = size < sizeof(buffer) ? size : sizeof(buffer);
      int ret = data_nor_read(nor, offset, buffer, count);
      if (ret < 0)
        {
          return ret;
        }
      for (size_t i = 0; i < count; i++)
        {
          if (buffer[i] != 0xff)
            {
              return 0;
            }
        }
      offset += count;
      size -= count;
    }
  return 1;
}

int data_nor_erase(struct data_nor *nor, size_t offset)
{
  if (offset % DATA_NOR_SECTOR != 0 || offset >= DATA_NOR_SIZE)
    {
      return -EINVAL;
    }
  int ret = enable_write(nor);
  if (ret == 0)
    {
      ret = command(nor, 0x20, true, offset, NULL, 0, false);
    }
  if (ret == 0)
    {
      ret = ready(nor, 1000);
    }
  if (ret == 0)
    {
      ret = blank(nor, offset, DATA_NOR_SECTOR);
      if (ret == 0)
        {
          nor->healthy = false;
          return -EIO;
        }
      return ret < 0 ? ret : 0;
    }
  return ret;
}

static void put32(uint8_t *data, uint32_t value)
{
  for (int i = 0; i < 4; i++)
    {
      data[i] = value >> (i * 8);
    }
}

int data_nor_prepare(struct data_nor *nor)
{
  uint8_t header[DATA_NOR_HEADER];
  uint8_t expected[DATA_NOR_HEADER];
  memset(expected, 0xff, sizeof(expected));
  memcpy(expected, "AZDATA01", 8);
  put32(expected + 8, DATA_NOR_BASE);
  put32(expected + 12, DATA_NOR_SIZE);
  put32(expected + 16, DATA_NOR_SECTOR);
  put32(expected + 20, DATA_NOR_PAGE);
  put32(expected + 24, 0x00020000); /* littlefs v2 on-disk format */
  put32(expected + 124, 0);
  int ret = data_nor_read(nor, 0, header, sizeof(header));
  if (ret < 0)
    {
      return ret;
    }
  if (memcmp(header, expected, sizeof(header)) == 0)
    {
      ret = blank(nor, DATA_NOR_HEADER, DATA_NOR_SECTOR - DATA_NOR_HEADER);
      if (ret != 1)
        {
          return ret < 0 ? ret : -EBADMSG;
        }
      return blank(nor, DATA_NOR_SECTOR, DATA_NOR_FILES_SIZE);
    }
  ret = blank(nor, 0, DATA_NOR_SIZE);
  if (ret != 1)
    {
      return ret < 0 ? ret : -EBADMSG;
    }
  ret = data_nor_write(nor, 0, expected, 124);
  if (ret == 0)
    {
      ret = data_nor_write(nor, 124, expected + 124, 4);
    }
  if (ret < 0)
    {
      return ret;
    }
  ret = data_nor_read(nor, 0, header, sizeof(header));
  return ret < 0 ? ret : (memcmp(header, expected, sizeof(header)) == 0 ?
                          1 : -EIO);
}
