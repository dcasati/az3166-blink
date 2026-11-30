/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wp_common.h"
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int files_main(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  if (wp_enter() < 0)
    {
      wp_error(503, "Too many requests");
      return 1;
    }
  int result = 1;
  char action[16], name[64], path[256];
  int requested = wp_query(getenv("QUERY_STRING"), "action", action, sizeof(action));
  if (requested < 0)
    {
      wp_error(400, "Invalid action query");
      goto done;
    }
  if (requested)
    {
      if (strcmp(action, "delete") != 0 || !wp_mutation() ||
          wp_query(getenv("QUERY_STRING"), "name", name, sizeof(name)) != 1 ||
          !wp_name(name))
        {
          wp_error(403, "Invalid filename, method or page origin");
          goto done;
        }
      if (wp_lock() < 0)
        {
          wp_error(409, "Filesystem busy");
          goto done;
        }
      snprintf(path, sizeof(path), WP_HOME "/%s", name);
      if (unlink(path) < 0)
        {
          wp_error(errno == ENOENT ? 404 : 500, "File deletion failed");
        }
      else
        {
          puts("Content-Type: application/json\r\nCache-Control: no-store\r\n\r\n"
               "{\"ok\":true}");
          result = 0;
        }
      wp_unlock();
      goto done;
    }
  DIR *dir = opendir(WP_HOME);
  if (!dir)
    {
      wp_error(500, "Persistent user home unavailable");
      goto done;
    }
  puts("Content-Type: application/json\r\nCache-Control: no-store\r\n\r\n");
  printf("{\"files\":[");
  int first = 1;
  int incomplete = 0;
  struct dirent *entry;
  for (;;)
    {
      errno = 0;
      entry = readdir(dir);
      if (!entry)
        {
          if (errno) incomplete = 1;
          break;
        }
      if (entry->d_name[0] == '.') continue;
      struct stat st;
      int n = snprintf(path, sizeof(path), WP_HOME "/%s", entry->d_name);
      if (n < 0 || (size_t)n >= sizeof(path) || stat(path, &st) < 0)
        {
          incomplete = 1;
          continue;
        }
      if (!S_ISREG(st.st_mode)) continue;
      if (!first) putchar(',');
      first = 0;
      printf("{\"name\":");
      wp_json(entry->d_name);
      printf(",\"size\":%ld}", (long)st.st_size);
    }
  if (closedir(dir) < 0) incomplete = 1;
  puts(incomplete ? "],\"error\":\"Directory enumeration incomplete\"}" : "]}");
  if (incomplete) fprintf(stderr, "WebPanel: directory enumeration failed\n");
  result = incomplete ? 1 : 0;
done:
  wp_leave();
  return result;
}
