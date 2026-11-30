/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_storage.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned char flash[WIFI_STORAGE_SIZE];
static unsigned char baseline[WIFI_STORAGE_SIZE];
static int budget = -1;
static int reads = -1;
static int writes;
static int lie;

static int read_flash(void *arg, size_t offset, void *data, size_t length)
{
  (void)arg;
  assert(offset <= sizeof(flash) && length <= sizeof(flash) - offset);
  if (reads == 0)
    {
      return -EIO;
    }
  if (reads > 0)
    {
      reads--;
    }
  memcpy(data, flash + offset, length);
  return 0;
}

static int write_flash(void *arg, size_t offset, const void *data, size_t length)
{
  const unsigned char *p = data;
  (void)arg;
  assert(offset <= sizeof(flash) && length <= sizeof(flash) - offset);
  assert(offset % 4 == 0 && length % 4 == 0);
  assert((uintptr_t)data % 2 == 0);
  writes++;
  if (lie)
    {
      return 0;
    }
  for (size_t i = 0; i < length; i++)
    {
      if (budget == 0)
        {
          return -EIO;
        }
      assert((flash[offset + i] & p[i]) == p[i]);
      flash[offset + i] &= p[i];
      if (budget > 0)
        {
          budget--;
        }
    }
  return 0;
}

static const struct wifi_storage storage = {read_flash, write_flash, NULL};

int main(void)
{
  struct wifi_profile first = {"test network", "not-a-real-password"};
  struct wifi_profile second = {"next network", "another-fake-password"};
  struct wifi_profile loaded;
  int before;
  int ret;

  memset(flash, 0xff, sizeof(flash));
  assert(wifi_storage_load(&storage, &loaded) == -ENOENT);
  assert(wifi_storage_save(&storage, &first) == 0);
  assert(wifi_storage_load(&storage, &loaded) == 0);
  assert(strcmp(loaded.ssid, first.ssid) == 0);
  assert(strcmp(loaded.passphrase, first.passphrase) == 0);
  before = writes;
  assert(wifi_storage_save(&storage, &first) == 0 && writes == before);
  memcpy(baseline, flash, sizeof(flash));

  /* Reset at every byte prefix, including the final commit word. */
  for (int cut = 0; cut <= WIFI_STORAGE_RECORD_SIZE; cut++)
    {
      memcpy(flash, baseline, sizeof(flash));
      budget = cut;
      ret = wifi_storage_save(&storage, &second);
      assert(ret == (cut < WIFI_STORAGE_RECORD_SIZE ? -EIO : 0));
      budget = -1;
      assert(wifi_storage_load(&storage, &loaded) == 0);
      assert(strcmp(loaded.ssid, cut < WIFI_STORAGE_RECORD_SIZE ?
                    first.ssid : second.ssid) == 0);
      assert(wifi_storage_save(&storage, &second) == 0);
      assert(wifi_storage_load(&storage, &loaded) == 0);
      assert(strcmp(loaded.ssid, second.ssid) == 0);
    }

  /* First ownership claim interrupted: no unrelated bytes may be erased. */
  for (int cut = 0; cut < WIFI_STORAGE_RECORD_SIZE; cut++)
    {
      memset(flash, 0xff, sizeof(flash));
      budget = cut;
      assert(wifi_storage_save(&storage, &first) == -EIO);
      budget = -1;
      if (cut > 0)
        {
          before = writes;
          assert(wifi_storage_save(&storage, &first) == -EBADMSG);
          assert(writes == before);
        }
    }

  memcpy(flash, baseline, sizeof(flash));
  reads = 0;
  memset(&loaded, 0x55, sizeof(loaded));
  assert(wifi_storage_load(&storage, &loaded) == -EIO);
  for (size_t i = 0; i < sizeof(loaded); i++)
    {
      assert(((unsigned char *)&loaded)[i] == 0);
    }
  assert(wifi_storage_save(&storage, &second) == -EIO);
  reads = -1;
  lie = 1;
  assert(wifi_storage_save(&storage, &second) == -EIO);
  lie = 0;
  assert(wifi_storage_load(&storage, &loaded) == 0);
  assert(strcmp(loaded.ssid, first.ssid) == 0);

  flash[128 + 16] ^= 1;
  assert(wifi_storage_load(&storage, &loaded) == -EBADMSG);
  before = writes;
  assert(wifi_storage_save(&storage, &second) == -EBADMSG && writes == before);

  memset(flash, 0xff, sizeof(flash));
  flash[sizeof(flash) - 1] = 0x12;
  assert(wifi_storage_save(&storage, &first) == -EBUSY);
  assert(flash[0] == 0xff && flash[sizeof(flash) - 1] == 0x12);
  flash[0] = 0x42;
  assert(wifi_storage_save(&storage, &first) == -EBADMSG);

  memset(flash, 0xff, sizeof(flash));
  first.ssid[0] = 0;
  assert(wifi_storage_save(&storage, &first) == -EINVAL);
  memset(&first, 'x', sizeof(first));
  assert(wifi_storage_save(&storage, &first) == -EINVAL);
  memset(&first, 0, sizeof(first));
  strcpy(first.ssid, "valid-ssid");
  strcpy(first.passphrase, "short");
  assert(wifi_storage_save(&storage, &first) == -EINVAL);
  memset(first.passphrase, 'x', sizeof(first.passphrase));
  assert(wifi_storage_save(&storage, &first) == -EINVAL);
  memset(&first, 0, sizeof(first));
  memset(first.ssid, 's', 32);
  memset(first.passphrase, 'p', 63);
  assert(wifi_storage_save(&storage, &first) == 0);
  assert(wifi_storage_load(&storage, &loaded) == 0);
  assert(memcmp(&first, &loaded, sizeof(first)) == 0);
  for (size_t offset = 256; offset < sizeof(flash); offset += 128)
    {
      flash[offset] = 1; /* Torn slots cannot be reclaimed without erase. */
    }
  before = writes;
  assert(wifi_storage_save(&storage, &second) == -ENOSPC && writes == before);
  assert(wifi_storage_save(&storage, &first) == 0 && writes == before);
  assert(wifi_storage_load(&storage, &loaded) == 0);
  assert(memcmp(&loaded, &first, sizeof(first)) == 0);
  puts("Wi-Fi journal: round trip, 257 interruption cuts, bounds, corruption, full and I/O failures pass");
  return 0;
}
