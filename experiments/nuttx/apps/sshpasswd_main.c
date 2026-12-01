/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "fsutils/passwd.h"
#include "secure_input.h"

#include <ctype.h>
#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  char password[128] = {0};
  char confirm[128] = {0};
  bool in_passwd = false;
  size_t i;
  int ret;

  if (argc != 2 || strlen(argv[1]) == 0 || strlen(argv[1]) > 31)
    {
      fprintf(stderr, "Usage: sshpasswd USER (password entered without echo)\n");
      return 1;
    }

  for (i = 0; argv[1][i] != '\0'; i++)
    {
      if (!isalnum((unsigned char)argv[1][i]) &&
          argv[1][i] != '_' && argv[1][i] != '-')
        {
          fprintf(stderr, "sshpasswd: invalid username\n");
          return 1;
        }
    }

  ret = read_secret("New SSH password: ", password, sizeof(password));
  if (ret == 0)
    {
      ret = read_secret("Confirm SSH password: ", confirm, sizeof(confirm));
    }

  if (ret == 0 && strcmp(password, confirm) != 0)
    {
      clear_secret(password, sizeof(password));
      clear_secret(confirm, sizeof(confirm));
      fprintf(stderr, "sshpasswd: passwords do not match\n");
      return 1;
    }

  if (ret == 0)
    {
      ret = seed_password_entropy();
    }

  if (ret == 0)
    {
      in_passwd = true;
      ret = passwd_adduser(argv[1], password);
      if (ret == -EEXIST)
        {
          ret = passwd_update(argv[1], password);
        }
    }

  clear_secret(password, sizeof(password));
  clear_secret(confirm, sizeof(confirm));
  if (in_passwd && ret == -EINVAL)
    {
      /* passwd_encrypt() enforces this policy; keep the text in sync. */

      fprintf(stderr, "sshpasswd: password rejected: needs 8+ characters "
              "with an uppercase letter, a lowercase letter, a digit and "
              "one of !@#$%%^&*()_+-=[]{}|;:,.<>? "
              "(or " CONFIG_FSUTILS_PASSWD_PATH " is malformed)\n");
      return 1;
    }

  if (ret < 0)
    {
      fprintf(stderr, "sshpasswd: failed: %s\n", strerror(-ret));
      return 1;
    }

  puts("SSH account saved to " CONFIG_FSUTILS_PASSWD_PATH);
  return 0;
}
