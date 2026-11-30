/* SPDX-License-Identifier: Apache-2.0 */
#include "board/src/data_nor.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

#ifdef TEST_LITTLEFS
#include "lfs.h"
#endif

static uint8_t flash[0x200000];
static uint32_t now;
static bool wel;
static int writes;
static int erases;
static int cut;
static int written;
static bool bad_id;
static bool protected;
static bool busy;
static bool discard_write;
static struct data_nor nor;

static int fake_command(uint8_t opcode, bool addressed, uint32_t address,
                        void *buffer, size_t length, bool read)
{
  uint8_t *data = buffer;
  if (addressed)
    {
      assert(address >= DATA_NOR_BASE);
      assert(address < sizeof(flash));
      assert(length <= sizeof(flash) - address);
    }
  switch (opcode)
    {
      case 0xab:
        return 0;
      case 0x9f:
        assert(read && length == 3);
        memcpy(data, bad_id ? "\xc2\x20\x15" : "\xc2\x23\x15", 3);
        return 0;
      case 0x05:
        assert(read && length == 1);
        data[0] = (wel ? 2 : 0) | (protected ? 4 : 0) | (busy ? 1 : 0);
        return 0;
      case 0x06:
        wel = !protected;
        writes++;
        return 0;
      case 0x03:
        assert(read && addressed);
        memcpy(data, flash + address, length);
        return 0;
      case 0x02:
        assert(!read && addressed && wel);
        assert(length <= DATA_NOR_PAGE - address % DATA_NOR_PAGE);
        for (size_t i = 0; i < length; i++)
          {
            if (cut >= 0 && written == cut)
              {
                wel = false;
                return -EIO;
              }
            if (!discard_write)
              {
                flash[address + i] &= data[i];
              }
            written++;
          }
        wel = false;
        return 0;
      case 0x20:
        assert(!read && addressed && wel && length == 0);
        assert(address % DATA_NOR_SECTOR == 0);
        memset(flash + address, 0xff, DATA_NOR_SECTOR);
        erases++;
        wel = false;
        return 0;
      default:
        assert(false);
        return -ENOTTY;
    }
}

static uint32_t fake_time(void)
{
  return now;
}

static void fake_pause(void)
{
  now++;
}

static const struct data_nor_ops ops = {fake_command, fake_time, fake_pause};

static void reset_fixture(void)
{
  memset(flash, 0xa5, DATA_NOR_BASE);
  memset(flash + DATA_NOR_BASE, 0xff, DATA_NOR_SIZE);
  now = UINT32_MAX - 5;
  wel = false;
  writes = erases = written = 0;
  cut = -1;
  bad_id = protected = busy = discard_write = false;
  assert(data_nor_init(&nor, &ops) == 0);
}

static void preserved(void)
{
  for (size_t i = 0; i < DATA_NOR_BASE; i++)
    {
      assert(flash[i] == 0xa5);
    }
}

static void ownership_tests(void)
{
  reset_fixture();
  flash[sizeof(flash) - 1] = 0;
  assert(data_nor_prepare(&nor) == -EBADMSG);
  assert(writes == 0 && erases == 0);
  reset_fixture();
  assert(data_nor_prepare(&nor) == 1);
  int prior = writes;
  assert(data_nor_prepare(&nor) == 1);
  assert(writes == prior);
  flash[DATA_NOR_BASE + DATA_NOR_SECTOR] = 0;
  assert(data_nor_prepare(&nor) == 0);
  flash[DATA_NOR_BASE + 8] ^= 1;
  assert(data_nor_prepare(&nor) == -EBADMSG);
  assert(writes == prior && erases == 0);
  preserved();
  for (int interruption = 0; interruption <= DATA_NOR_HEADER; interruption++)
    {
      reset_fixture();
      cut = interruption;
      int ret = data_nor_prepare(&nor);
      assert(ret == (interruption < DATA_NOR_HEADER ? -EIO : 1));
      cut = -1;
      assert(data_nor_init(&nor, &ops) == 0);
      prior = writes;
      ret = data_nor_prepare(&nor);
      if (interruption == 0 || interruption == DATA_NOR_HEADER)
        {
          assert(ret == 1);
        }
      else
        {
          assert(ret == -EBADMSG && writes == prior && erases == 0);
        }
      preserved();
    }
}

static void operation_tests(void)
{
  uint8_t data[600];
  uint8_t check[600];
  memset(data, 0x5a, sizeof(data));
  reset_fixture();
  assert(data_nor_prepare(&nor) == 1);
  size_t offset = DATA_NOR_SECTOR + 237;
  assert(data_nor_write(&nor, offset, data, sizeof(data)) == 0);
  assert(data_nor_read(&nor, offset, check, sizeof(check)) == 0);
  assert(memcmp(data, check, sizeof(data)) == 0);
  memset(check, 0xff, sizeof(check));
  assert(data_nor_write(&nor, offset, check, sizeof(check)) == -EINVAL);
  assert(data_nor_erase(&nor, DATA_NOR_SECTOR) == 0);
  assert(data_nor_read(&nor, offset, data, sizeof(data)) == 0);
  assert(memcmp(data, check, sizeof(data)) == 0);
  int prior = writes;
  assert(data_nor_read(&nor, SIZE_MAX, data, 1) == -EINVAL);
  assert(data_nor_write(&nor, DATA_NOR_SIZE, data, 1) == -EINVAL);
  assert(data_nor_write(&nor, DATA_NOR_SIZE - 2, data, 3) == -EINVAL);
  assert(data_nor_erase(&nor, DATA_NOR_SIZE) == -EINVAL);
  assert(data_nor_erase(&nor, 1) == -EINVAL);
  assert(writes == prior);
  discard_write = true;
  assert(data_nor_write(&nor, DATA_NOR_SECTOR, "\0", 1) == -EIO);
  assert(data_nor_write(&nor, DATA_NOR_SECTOR, "\0", 1) == -EIO);
  preserved();
  reset_fixture();
  bad_id = true;
  assert(data_nor_init(&nor, &ops) == -ENODEV);
  assert(writes == 0);
  reset_fixture();
  protected = true;
  assert(data_nor_init(&nor, &ops) == -EROFS);
  assert(writes == 0);
  reset_fixture();
  busy = true;
  assert(data_nor_init(&nor, &ops) == -ETIMEDOUT);
  assert(writes == 0 && !nor.healthy);
}

#ifdef TEST_LITTLEFS
static int fs_read(const struct lfs_config *cfg, lfs_block_t block,
                   lfs_off_t off, void *buffer, lfs_size_t size)
{
  (void)cfg;
  return data_nor_read(&nor, DATA_NOR_SECTOR + block * DATA_NOR_SECTOR + off,
                       buffer, size);
}

static int fs_prog(const struct lfs_config *cfg, lfs_block_t block,
                   lfs_off_t off, const void *buffer, lfs_size_t size)
{
  (void)cfg;
  return data_nor_write(&nor, DATA_NOR_SECTOR + block * DATA_NOR_SECTOR + off,
                        buffer, size);
}

static int fs_erase(const struct lfs_config *cfg, lfs_block_t block)
{
  (void)cfg;
  return data_nor_erase(&nor, DATA_NOR_SECTOR + block * DATA_NOR_SECTOR);
}

static int fs_sync(const struct lfs_config *cfg)
{
  (void)cfg;
  return nor.healthy ? 0 : -EIO;
}

static void filesystem_tests(void)
{
  const struct lfs_config config =
    {
      .read = fs_read, .prog = fs_prog, .erase = fs_erase, .sync = fs_sync,
      .read_size = DATA_NOR_PAGE, .prog_size = DATA_NOR_PAGE,
      .block_size = DATA_NOR_SECTOR,
      .block_count = DATA_NOR_FILES_SIZE / DATA_NOR_SECTOR,
      .cache_size = DATA_NOR_PAGE, .lookahead_size = 32, .block_cycles = 200
    };
  lfs_t fs;
  lfs_file_t file;
  const char text[] = "echo persistent NSH script\n";
  char check[sizeof(text)];
  reset_fixture();
  assert(data_nor_prepare(&nor) == 1);
  assert(lfs_format(&fs, &config) == 0);
  assert(lfs_mount(&fs, &config) == 0);
  assert(lfs_mkdir(&fs, "operator") == 0);
  assert(lfs_file_open(&fs, &file, "operator/hello.nsh",
                       LFS_O_WRONLY | LFS_O_CREAT) == 0);
  assert(lfs_file_write(&fs, &file, text, sizeof(text)) == sizeof(text));
  assert(lfs_file_close(&fs, &file) == 0);
  assert(lfs_unmount(&fs) == 0);
  assert(data_nor_init(&nor, &ops) == 0);
  assert(data_nor_prepare(&nor) == 0);
  assert(lfs_mount(&fs, &config) == 0);
  assert(lfs_file_open(&fs, &file, "operator/hello.nsh", LFS_O_RDONLY) == 0);
  assert(lfs_file_read(&fs, &file, check, sizeof(check)) == sizeof(check));
  assert(memcmp(text, check, sizeof(text)) == 0);
  assert(lfs_file_close(&fs, &file) == 0);
  assert(lfs_unmount(&fs) == 0);
  preserved();
}
#endif

int main(void)
{
  ownership_tests();
  operation_tests();
#ifdef TEST_LITTLEFS
  filesystem_tests();
#endif
  puts("NOR ownership, interrupted claim, bounds, readback and persistence passed");
  return 0;
}
