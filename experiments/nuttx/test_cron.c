/* SPDX-License-Identifier: Apache-2.0 */
#include "apps/cron_schedule.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

int main(void)
{
  struct cron_job job;
  struct tm utc = {.tm_min = 15, .tm_hour = 9, .tm_mday = 26,
                   .tm_mon = 10, .tm_wday = 4};
  time_t last = -1;
  char oversized[CRON_LINE_MAX];
  const char *invalid[] =
  {
    "60 * * * * echo bad", "* 24 * * * echo bad",
    "* * 0 * * echo bad", "* * * 13 * echo bad",
    "* * * * 8 echo bad", "*/0 * * * * echo bad",
    "5-2 * * * * echo bad", "1,,2 * * * * echo bad",
    "* * * * *", "@reboot echo unsupported", "PATH=/bin",
    "999999999999999999999999 * * * * echo bad"
  };
  size_t i;

  assert(cron_parse_line("*/15 9-17 * 1,11 1-5 echo \"hello world\"\n",
                         &job) == 0);
  assert(strcmp(job.command, "echo \"hello world\"") == 0);
  assert(cron_matches(&job, &utc));
  utc.tm_min = 16;
  assert(!cron_matches(&job, &utc));
  utc.tm_min = 15;
  utc.tm_hour = 18;
  assert(!cron_matches(&job, &utc));
  utc.tm_hour = 9;
  utc.tm_wday = 0;
  assert(!cron_matches(&job, &utc));

  assert(cron_parse_line("15 9 26 11 7 echo sunday-or-26th", &job) == 0);
  assert(cron_matches(&job, &utc));
  utc.tm_mday = 25;
  assert(cron_matches(&job, &utc));
  utc.tm_wday = 4;
  assert(!cron_matches(&job, &utc));
  assert(cron_parse_line("15 9 * 11 4 echo thursday", &job) == 0);
  assert(cron_matches(&job, &utc));
  utc.tm_wday = 3;
  assert(!cron_matches(&job, &utc));
  utc.tm_min = -1;
  assert(!cron_matches(&job, &utc));

  for (i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
    {
      assert(cron_parse_line(invalid[i], &job) < 0);
    }

  memset(oversized, 'x', sizeof(oversized));
  memcpy(oversized, "* * * * * ", 10);
  oversized[sizeof(oversized) - 1] = '\0';
  assert(cron_parse_line(oversized, &job) == -E2BIG);
  assert(cron_parse_line(" \t# a comment\n", &job) == 1);
  assert(cron_parse_line("\n", &job) == 1);

  assert(!cron_new_minute(0, &last));
  assert(cron_new_minute(1795746600, &last));
  assert(!cron_new_minute(1795746659, &last));
  assert(!cron_new_minute(1795746540, &last));
  assert(cron_new_minute(1795750200, &last));
  assert(!cron_new_minute(1795746660, &last));
  puts("Cron parsing, matching, bounds and clock-jump regressions passed");
  return 0;
}
