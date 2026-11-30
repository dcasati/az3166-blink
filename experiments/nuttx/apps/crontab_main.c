/* SPDX-License-Identifier: Apache-2.0 */
#include "cron_runtime.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  int ret;

  if (argc != 2)
    {
      fprintf(stderr, "Usage: crontab FILE | -l | -r\n");
      return 1;
    }

  if (strcmp(argv[1], "-l") == 0)
    {
      ret = cron_list();
    }
  else if (strcmp(argv[1], "-r") == 0)
    {
      ret = cron_remove();
    }
  else
    {
      ret = cron_install(argv[1]);
    }

  if (ret < 0)
    {
      fprintf(stderr, "crontab: %s\n", strerror(-ret));
    }

  return ret < 0 ? 1 : 0;
}
