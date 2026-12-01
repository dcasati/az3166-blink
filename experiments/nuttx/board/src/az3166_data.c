/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/fs/fs.h>
#include <nuttx/mtd/mtd.h>
#include <nuttx/mutex.h>
#include "data_nor.h"
#include <errno.h>
#include <string.h>
#include <sys/stat.h>
#include <syslog.h>

static struct data_nor g_nor;
static mutex_t g_lock = NXMUTEX_INITIALIZER;

static bool valid_range(off_t start, size_t count, size_t unit)
{
  size_t maximum = DATA_NOR_FILES_SIZE / unit;
  return start >= 0 && (uintmax_t)start <= maximum &&
         count <= maximum - (size_t)start;
}

static ssize_t read_blocks(struct mtd_dev_s *dev, off_t start,
                           size_t count, uint8_t *buffer)
{
  (void)dev;
  if (!valid_range(start, count, DATA_NOR_PAGE))
    {
      return -EINVAL;
    }
  int ret = nxmutex_trylock(&g_lock);
  if (ret < 0)
    {
      return ret;
    }
  ret = data_nor_read(&g_nor, DATA_NOR_SECTOR + start * DATA_NOR_PAGE,
                      buffer, count * DATA_NOR_PAGE);
  nxmutex_unlock(&g_lock);
  return ret < 0 ? ret : (ssize_t)count;
}

static ssize_t write_blocks(struct mtd_dev_s *dev, off_t start,
                            size_t count, const uint8_t *buffer)
{
  (void)dev;
  if (!valid_range(start, count, DATA_NOR_PAGE))
    {
      return -EINVAL;
    }
  int ret = nxmutex_trylock(&g_lock);
  if (ret < 0)
    {
      return ret;
    }
  ret = data_nor_write(&g_nor, DATA_NOR_SECTOR + start * DATA_NOR_PAGE,
                       buffer, count * DATA_NOR_PAGE);
  nxmutex_unlock(&g_lock);
  return ret < 0 ? ret : (ssize_t)count;
}

static int erase_blocks(struct mtd_dev_s *dev, off_t start, size_t count)
{
  (void)dev;
  if (!valid_range(start, count, DATA_NOR_SECTOR))
    {
      return -EINVAL;
    }
  int ret = nxmutex_trylock(&g_lock);
  if (ret < 0)
    {
      return ret;
    }
  for (size_t i = 0; i < count && ret == 0; i++)
    {
      ret = data_nor_erase(&g_nor, DATA_NOR_SECTOR +
                           ((size_t)start + i) * DATA_NOR_SECTOR);
    }
  nxmutex_unlock(&g_lock);
  return ret < 0 ? ret : (int)count;
}

static int data_ioctl(struct mtd_dev_s *dev, int cmd, unsigned long arg)
{
  (void)dev;
  if (cmd == MTDIOC_GEOMETRY)
    {
      struct mtd_geometry_s *geo = (struct mtd_geometry_s *)arg;
      if (geo == NULL)
        {
          return -EINVAL;
        }
      memset(geo, 0, sizeof(*geo));
      geo->blocksize = DATA_NOR_PAGE;
      geo->erasesize = DATA_NOR_SECTOR;
      geo->neraseblocks = DATA_NOR_FILES_SIZE / DATA_NOR_SECTOR;
      memcpy(geo->model, "AZ3166-data", sizeof("AZ3166-data"));
      return 0;
    }
  if (cmd == BIOC_FLUSH)
    {
      return g_nor.healthy ? 0 : -EIO;
    }
  return -ENOTTY;
}

static struct mtd_dev_s g_mtd =
{
  .erase = erase_blocks,
  .bread = read_blocks,
  .bwrite = write_blocks,
  .ioctl = data_ioctl
};

static int data_private_dir(const char *path)
{
  if (mkdir(path, 0700) < 0)
    {
      if (errno != EEXIST)
        {
          return -errno;
        }
      struct stat st;
      if (stat(path, &st) < 0)
        {
          return -errno;
        }
      if (!S_ISDIR(st.st_mode))
        {
          return -ENOTDIR;
        }
    }
  return 0;
}

/* Dropbear refuses authorized_keys unless every directory from ~/.ssh up to
 * the account home (/home) is not group/other writable.  LittleFS entries
 * without stored attributes report 0777, so tighten once; an unchanged
 * mode costs no flash write.
 */

static void data_restrict_mode(const char *path, mode_t mode)
{
  struct stat st;
  if (stat(path, &st) < 0)
    {
      return;
    }
  if ((st.st_mode & (S_IWGRP | S_IWOTH)) != 0 && chmod(path, mode) < 0)
    {
      syslog(LOG_WARNING, "AZ3166: chmod %s failed: %d\n", path, -errno);
    }
}

int az3166_data_mount(void)
{
  const struct data_nor_ops *ops = az3166_data_qspi_initialize();
  if (ops == NULL)
    {
      return -ENODEV;
    }
  int ret = data_nor_init(&g_nor, ops);
  if (ret < 0)
    {
      return ret;
    }
  int fresh = data_nor_prepare(&g_nor);
  if (fresh < 0)
    {
      return fresh;
    }
  ret = register_mtddriver("/dev/operator-flash", &g_mtd, 0600, NULL);
  if (ret < 0)
    {
      return ret;
    }
  ret = nx_mount("/dev/operator-flash", "/home", "littlefs", 0,
                  fresh == 1 ? "forceformat" : NULL);
  if (ret < 0)
    {
      return ret;
    }
  ret = data_private_dir("/home/operator");
  if (ret < 0)
    {
      return ret;
    }
  /* SSH account file and host key; outside the WebPanel file root. */
  ret = data_private_dir("/home/.ssh");
  if (ret < 0)
    {
      syslog(LOG_WARNING, "AZ3166: /home/.ssh unavailable: %d\n", ret);
    }
  else
    {
      data_restrict_mode("/home", 0755);
      data_restrict_mode("/home/.ssh", 0700);
    }
  syslog(LOG_INFO, "AZ3166: persistent /home/operator mounted (%u bytes raw)\n",
          (unsigned int)DATA_NOR_FILES_SIZE);
  return 0;
}
