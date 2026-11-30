/* SPDX-License-Identifier: Apache-2.0 */
#include "apps/secure_input.h"

#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

void up_rngaddentropy(int source, const uint32_t *buffer, unsigned int count)
{
  (void)source;
  (void)buffer;
  (void)count;
}

void up_rngreseed(void)
{
}

int main(void)
{
  struct termios before;
  struct termios after;
  unsigned char secret[8];
  int available = tcgetattr(STDIN_FILENO, &before) == 0;
  int restored;
  int ret;
  size_t i;

  memset(secret, 0xa5, sizeof(secret));
  ret = read_secret("SECRET> ", (char *)secret, sizeof(secret));
  restored = available && tcgetattr(STDIN_FILENO, &after) == 0 &&
    before.c_iflag == after.c_iflag && before.c_oflag == after.c_oflag &&
    before.c_cflag == after.c_cflag && before.c_lflag == after.c_lflag &&
    memcmp(before.c_cc, after.c_cc, sizeof(before.c_cc)) == 0;

  printf("RESULT %d ", ret);
  for (i = 0; i < sizeof(secret); i++)
    {
      printf("%02x", secret[i]);
    }

  printf("\nRESTORED %d\n", restored);
  return 0;
}
