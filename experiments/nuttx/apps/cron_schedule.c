/* SPDX-License-Identifier: Apache-2.0 */
#include "cron_schedule.h"

#include <ctype.h>
#include <errno.h>
#include <stddef.h>
#include <string.h>

static int number(const char **cursor, int maximum)
{
  int value = 0;
  const char *p = *cursor;

  if (!isdigit((unsigned char)*p))
    {
      return -EINVAL;
    }

  while (isdigit((unsigned char)*p))
    {
      value = value * 10 + *p++ - '0';
      if (value > maximum)
        {
          return -EINVAL;
        }
    }

  *cursor = p;
  return value;
}

static int field(const char **cursor, int low, int high, bool sunday,
                 uint64_t *bits)
{
  const char *p = *cursor;
  uint64_t mask = 0;
  int first;
  int last;
  int step;
  int value;
  bool range;

  for (;;)
    {
      range = *p == '*';
      if (range)
        {
          p++;
          first = low;
          last = high;
        }
      else
        {
          first = number(&p, high);
          if (first < low)
            {
              return -EINVAL;
            }

          last = first;
          if (*p == '-')
            {
              p++;
              last = number(&p, high);
              if (last < first)
                {
                  return -EINVAL;
                }

              range = true;
            }
        }

      step = 1;
      if (*p == '/')
        {
          if (!range)
            {
              return -EINVAL;
            }

          p++;
          step = number(&p, 64);
          if (step <= 0)
            {
              return -EINVAL;
            }
        }

      for (value = first; value <= last; value += step)
        {
          mask |= UINT64_C(1) << (sunday && value == 7 ? 0 : value);
        }

      if (*p != ',')
        {
          break;
        }

      p++;
    }

  if (!isspace((unsigned char)*p))
    {
      return -EINVAL;
    }

  while (isspace((unsigned char)*p))
    {
      p++;
    }

  *cursor = p;
  *bits = mask;
  return 0;
}

int cron_parse_line(const char *line, struct cron_job *job)
{
  static const int lows[5] = {0, 0, 1, 1, 0};
  static const int highs[5] = {59, 23, 31, 12, 7};
  struct cron_job parsed = {0};
  const char *p = line;
  size_t length;
  int ret;
  int i;

  while (isspace((unsigned char)*p))
    {
      p++;
    }

  if (*p == '\0' || *p == '#')
    {
      return 1;
    }

  for (i = 0; i < 5; i++)
    {
      if (i == 2)
        {
          parsed.dom_star = *p == '*';
        }

      if (i == 4)
        {
          parsed.dow_star = *p == '*';
        }

      ret = field(&p, lows[i], highs[i], i == 4, &parsed.fields[i]);
      if (ret < 0)
        {
          return ret;
        }
    }

  length = strlen(p);
  while (length > 0 && isspace((unsigned char)p[length - 1]))
    {
      length--;
    }

  if (length == 0)
    {
      return -EINVAL;
    }

  if (length >= sizeof(parsed.command))
    {
      return -E2BIG;
    }

  memcpy(parsed.command, p, length);
  parsed.command[length] = '\0';
  *job = parsed;
  return 0;
}

bool cron_matches(const struct cron_job *job, const struct tm *utc)
{
  bool dom;
  bool dow;

  if (utc->tm_min < 0 || utc->tm_min > 59 ||
      utc->tm_hour < 0 || utc->tm_hour > 23 ||
      utc->tm_mday < 1 || utc->tm_mday > 31 ||
      utc->tm_mon < 0 || utc->tm_mon > 11 ||
      utc->tm_wday < 0 || utc->tm_wday > 6)
    {
      return false;
    }

  dom = (job->fields[2] & (UINT64_C(1) << utc->tm_mday)) != 0;
  dow = (job->fields[4] & (UINT64_C(1) << utc->tm_wday)) != 0;
  return (job->fields[0] & (UINT64_C(1) << utc->tm_min)) != 0 &&
         (job->fields[1] & (UINT64_C(1) << utc->tm_hour)) != 0 &&
         (job->fields[3] & (UINT64_C(1) << (utc->tm_mon + 1))) != 0 &&
         (job->dom_star || job->dow_star ? dom && dow : dom || dow);
}

bool cron_new_minute(time_t now, time_t *last)
{
  time_t minute;

  /* Do not execute jobs against an unset 1970 clock. */
  if (now < (time_t)1577836800)
    {
      return false;
    }

  minute = now / 60;
  if (minute <= *last)
    {
      return false;
    }

  *last = minute;
  return true;
}
