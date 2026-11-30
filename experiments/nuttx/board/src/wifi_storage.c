/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_storage.h>
#include <errno.h>
#include <stdbool.h>
#include <string.h>

#define RECORD_CRC 120
#define RECORD_COMMIT 124

union record
{
  uint32_t aligned[WIFI_STORAGE_RECORD_SIZE / 4];
  uint8_t bytes[WIFI_STORAGE_RECORD_SIZE];
};

static void wipe(void *data, size_t length)
{
  volatile uint8_t *p = data;
  while (length-- > 0)
    {
      *p++ = 0;
    }
}

void wifi_profile_clear(struct wifi_profile *profile)
{
  wipe(profile, sizeof(*profile));
}

static uint32_t crc32(const uint8_t *data, size_t length)
{
  uint32_t crc = UINT32_MAX;
  unsigned int bit;
  while (length-- > 0)
    {
      crc ^= *data++;
      for (bit = 0; bit < 8; bit++)
        {
          crc = (crc >> 1) ^ ((crc & 1) ? UINT32_C(0xedb88320) : 0);
        }
    }
  return ~crc;
}

static void put32(uint8_t *p, uint32_t value)
{
  unsigned int i;
  for (i = 0; i < 4; i++)
    {
      p[i] = value >> (8 * i);
    }
}

static uint32_t get32(const uint8_t *p)
{
  return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
         (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static bool blank(const union record *record)
{
  size_t i;
  for (i = 0; i < sizeof(record->bytes); i++)
    {
      if (record->bytes[i] != 0xff)
        {
          return false;
        }
    }
  return true;
}

static void header(union record *record)
{
  memset(record, 0, sizeof(*record));
  memcpy(record->bytes, "AZWREG01", 8);
  put32(record->bytes + 8, WIFI_STORAGE_BASE);
  put32(record->bytes + 12, WIFI_STORAGE_SIZE);
  put32(record->bytes + 16, WIFI_STORAGE_RECORD_SIZE);
  put32(record->bytes + RECORD_CRC, crc32(record->bytes, RECORD_CRC));
}

static int scan(const struct wifi_storage *storage, struct wifi_profile *profile,
                size_t *next, bool *owned)
{
  union record expected;
  union record record;
  bool found = false;
  size_t offset;
  int ret;

  wifi_profile_clear(profile);
  header(&expected);
  ret = storage->read(storage->arg, 0, &record, sizeof(record));
  if (ret < 0)
    {
      goto out;
    }

  *owned = memcmp(&record, &expected, sizeof(record)) == 0;
  if (!*owned && !blank(&record))
    {
      ret = -EBADMSG;
      goto out;
    }

  *next = WIFI_STORAGE_RECORD_SIZE;
  for (offset = WIFI_STORAGE_RECORD_SIZE; offset < WIFI_STORAGE_SIZE;
       offset += WIFI_STORAGE_RECORD_SIZE)
    {
      ret = storage->read(storage->arg, offset, &record, sizeof(record));
      if (ret < 0)
        {
          goto out;
        }

      if (blank(&record))
        {
          continue;
        }

      if (!*owned)
        {
          ret = -EBUSY;
          goto out;
        }

      *next = offset + WIFI_STORAGE_RECORD_SIZE;
      if (get32(record.bytes + RECORD_COMMIT) != 0)
        {
          continue; /* A torn append consumes its slot, never the old record. */
        }

      if (memcmp(record.bytes, "AZWIFI01", 8) != 0 ||
          record.bytes[8] == 0 || record.bytes[8] > 32 ||
          record.bytes[9] < 8 || record.bytes[9] > 63 ||
          get32(record.bytes + RECORD_CRC) != crc32(record.bytes, RECORD_CRC) ||
          memchr(record.bytes + 16, 0, record.bytes[8]) != NULL ||
          memchr(record.bytes + 48, 0, record.bytes[9]) != NULL)
        {
          ret = -EBADMSG;
          goto out;
        }

      wifi_profile_clear(profile);
      memcpy(profile->ssid, record.bytes + 16, record.bytes[8]);
      memcpy(profile->passphrase, record.bytes + 48, record.bytes[9]);
      found = true;
    }

  ret = found ? 0 : -ENOENT;
out:
  wipe(&record, sizeof(record));
  wipe(&expected, sizeof(expected));
  if (ret < 0)
    {
      wifi_profile_clear(profile);
    }
  return ret;
}

static int commit(const struct wifi_storage *storage, size_t offset,
                  const union record *record)
{
  union record verify;
  int ret;

  ret = storage->write(storage->arg, offset, record, RECORD_COMMIT);
  if (ret == 0)
    {
      ret = storage->read(storage->arg, offset, &verify, RECORD_COMMIT);
      if (ret == 0 && memcmp(record, &verify, RECORD_COMMIT) != 0)
        {
          ret = -EIO;
        }
    }

  if (ret == 0)
    {
      ret = storage->write(storage->arg, offset + RECORD_COMMIT,
                           record->bytes + RECORD_COMMIT, 4);
    }

  if (ret == 0)
    {
      ret = storage->read(storage->arg, offset, &verify, sizeof(verify));
      if (ret == 0 && memcmp(record, &verify, sizeof(verify)) != 0)
        {
          ret = -EIO;
        }
    }

  wipe(&verify, sizeof(verify));
  return ret;
}

int wifi_storage_load(const struct wifi_storage *storage,
                      struct wifi_profile *profile)
{
  size_t next;
  bool owned;
  return scan(storage, profile, &next, &owned);
}

int wifi_storage_save(const struct wifi_storage *storage,
                      const struct wifi_profile *profile)
{
  struct wifi_profile previous;
  union record record;
  size_t ssidlen = strnlen(profile->ssid, sizeof(profile->ssid));
  size_t keylen = strnlen(profile->passphrase, sizeof(profile->passphrase));
  size_t next;
  bool owned;
  int ret;

  if (ssidlen == 0 || ssidlen > 32 || keylen < 8 || keylen > 63)
    {
      return -EINVAL;
    }

  ret = scan(storage, &previous, &next, &owned);
  if (ret < 0 && ret != -ENOENT)
    {
      goto out;
    }

  if (ret == 0 && strcmp(profile->ssid, previous.ssid) == 0 &&
      strcmp(profile->passphrase, previous.passphrase) == 0)
    {
      goto out;
    }

  if (next >= WIFI_STORAGE_SIZE)
    {
      ret = -ENOSPC;
      goto out;
    }

  if (!owned)
    {
      header(&record);
      ret = commit(storage, 0, &record);
      if (ret < 0)
        {
          goto out;
        }
    }

  memset(&record, 0, sizeof(record));
  memcpy(record.bytes, "AZWIFI01", 8);
  record.bytes[8] = ssidlen;
  record.bytes[9] = keylen;
  memcpy(record.bytes + 16, profile->ssid, ssidlen);
  memcpy(record.bytes + 48, profile->passphrase, keylen);
  put32(record.bytes + RECORD_CRC, crc32(record.bytes, RECORD_CRC));
  ret = commit(storage, next, &record);
out:
  wifi_profile_clear(&previous);
  wipe(&record, sizeof(record));
  return ret;
}
