/* SPDX-License-Identifier: Apache-2.0 */
#include "cron_runtime.h"
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
  int ret;

  if (argc != 2)
    {
      fprintf(stderr, "Usage: cron start | stop | status\n");
      return 1;
    }

  ret = cron_control(argv[1]);
  if (ret < 0)
    {
      fprintf(stderr, "cron: %s\n", strerror(-ret));
    }

  return ret < 0 ? 1 : 0;
}
