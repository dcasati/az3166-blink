/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include <nuttx/random.h>
#include "secure_input.h"

#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <termios.h>
#include <unistd.h>

void clear_secret(void *buffer, size_t size)
{
  volatile unsigned char *p = buffer;

  while (size-- > 0)
    {
      *p++ = 0;
    }
}

int read_secret(const char *prompt, char *buffer, size_t size)
{
  struct termios saved;
  struct termios hidden;
  size_t used = 0;
  bool overflow = false;
  unsigned char c;
  ssize_t amount;
  int ret = 0;

  clear_secret(buffer, size);
  if (size < 2 || tcgetattr(STDIN_FILENO, &saved) < 0)
    {
      return size < 2 ? -EINVAL : -errno;
    }

  hidden = saved;
  hidden.c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG);
  hidden.c_cc[VMIN] = 1;
  hidden.c_cc[VTIME] = 0;
  if (tcsetattr(STDIN_FILENO, TCSANOW, &hidden) < 0)
    {
      return -errno;
    }

  if (fputs(prompt, stdout) == EOF || fflush(stdout) == EOF)
    {
      ret = -EIO;
    }

  while (ret == 0)
    {
      amount = read(STDIN_FILENO, &c, 1);
      if (amount < 0 && errno == EINTR)
        {
          continue;
        }

      if (amount != 1)
        {
          ret = amount < 0 ? -errno : -EIO;
          break;
        }

      if (c == '\n' || c == '\r')
        {
          ret = overflow ? -E2BIG : 0;
          break;
        }

      if (c == '\b' || c == 127)
        {
          if (used > 0)
            {
              buffer[--used] = '\0';
            }
        }
      else if (c < 32)
        {
          ret = -EINVAL;
        }
      else if (used + 1 < size)
        {
          buffer[used++] = c;
        }
      else
        {
          overflow = true;
        }
    }

  buffer[used] = '\0';
  if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved) < 0)
    {
      ret = -errno;
    }

  putchar('\n');
  if (ret < 0)
    {
      clear_secret(buffer, size);
    }

  return ret;
}

int seed_password_entropy(void)
{
  uint32_t entropy[16];
  size_t used = 0;
  ssize_t amount;
  int fd = open("/dev/urandom", O_RDONLY);
  int ret = 0;

  if (fd < 0)
    {
      return -errno;
    }

  while (used < sizeof(entropy))
    {
      amount = read(fd, (char *)entropy + used, sizeof(entropy) - used);
      if (amount < 0 && errno == EINTR)
        {
          continue;
        }

      if (amount <= 0)
        {
          ret = amount < 0 ? -errno : -EIO;
          break;
        }

      used += amount;
    }

  if (ret == 0)
    {
      up_rngaddentropy(RND_SRC_HW, entropy, 16);
      up_rngreseed();
    }

  if (close(fd) < 0 && ret == 0)
    {
      ret = -errno;
    }

  clear_secret(entropy, sizeof(entropy));
  return ret;
}
