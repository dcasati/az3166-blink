/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_CRON_SCHEDULE_H
#define AZ3166_CRON_SCHEDULE_H

#include <stdbool.h>
#include <stdint.h>
#include <time.h>

#define CRON_MAX_JOBS 8
#define CRON_COMMAND_MAX 160
#define CRON_LINE_MAX 384
#define CRON_FILE_MAX 4096
#ifndef CRON_PATH
#  define CRON_PATH "/data/crontab"
#endif

struct cron_job
{
  uint64_t fields[5];
  bool dom_star;
  bool dow_star;
  char command[CRON_COMMAND_MAX];
};

/* 0: job; 1: blank/comment; negative errno: invalid. */
int cron_parse_line(const char *line, struct cron_job *job);
bool cron_matches(const struct cron_job *job, const struct tm *utc);
bool cron_new_minute(time_t now, time_t *last);

#endif
