/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <errno.h>

#ifdef CONFIG_IEEE80211_BROADCOM_FWFILES
#include <nuttx/fs/fs.h>
#include <crypto/sha2.h>
#include <fcntl.h>
#include <string.h>
#include <arch/board/radio_firmware.h>

int az3166_radio_verify(void)
{
  struct file file;
  SHA2_CTX hash;
  uint8_t buffer[512];
  uint8_t digest[SHA256_DIGEST_LENGTH];
  const uint8_t expected[] = AZ3166_RADIO_SHA256;
  size_t total = 0;
  int ret = file_open(&file, CONFIG_IEEE80211_BROADCOM_FWFILENAME, O_RDONLY);
  if (ret < 0)
    {
      return ret;
    }
  sha256init(&hash);
  for (;;)
    {
      ssize_t n = file_read(&file, buffer, sizeof(buffer));
      if (n < 0)
        {
          ret = n;
          break;
        }
      if (n == 0)
        {
          sha256final(digest, &hash);
          ret = total == AZ3166_RADIO_BYTES &&
                memcmp(digest, expected, sizeof(digest)) == 0 ? 0 : -EBADMSG;
          break;
        }
      if ((size_t)n > AZ3166_RADIO_BYTES - total)
        {
          ret = -EFBIG;
          break;
        }
      total += n;
      sha256update(&hash, buffer, n);
    }
  int closed = file_close(&file);
  return ret < 0 ? ret : closed;
}
#endif
