/* SPDX-License-Identifier: Apache-2.0 */
#include <nuttx/config.h>
#include "wp_common.h"
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

int upload_main(int argc, char **argv)
{
  (void)argc;
  (void)argv;
  if (wp_enter() < 0)
    {
      wp_error(503, "Too many requests");
      return 1;
    }
  char *body = NULL;
  char temporary[] = WP_HOME "/.webpanel-upload-XXXXXX";
  int fd = -1, locked = 0, created = 0, result = 1;
  int status = 400;
  const char *message = "Invalid multipart request";
  const char *type = getenv("CONTENT_TYPE");
  const char *length = getenv("CONTENT_LENGTH");
  if (!wp_mutation())
    {
      status = 403;
      message = "POST from the device page is required";
      goto done;
    }
  if (!type || strncmp(type, "multipart/form-data; boundary=", 30) != 0 ||
      !length || !*length) goto done;
  for (const char *p = length; *p; p++)
    if (*p < '0' || *p > '9') goto done;
  char *end;
  errno = 0;
  unsigned long size = strtoul(length, &end, 10);
  if (errno || *end || length[0] == '-' || size == 0 || size > WP_MAX_BODY)
    {
      status = 413;
      message = "Upload request limit is 32 KiB";
      goto done;
    }
  const char *boundary = type + 30;
  size_t blen = strlen(boundary);
  if (blen < 1 || blen > 70) goto done;
  for (size_t i = 0; i < blen; i++)
    if (!((boundary[i] >= 'a' && boundary[i] <= 'z') ||
          (boundary[i] >= 'A' && boundary[i] <= 'Z') ||
          (boundary[i] >= '0' && boundary[i] <= '9') ||
          boundary[i] == '-' || boundary[i] == '_')) goto done;
  body = malloc(size + 1);
  if (!body)
    {
      status = 503;
      message = "Not enough memory";
      goto done;
    }
  if (wp_read_body(body, size) < 0)
    {
      message = "Incomplete or timed-out upload";
      goto done;
    }
  body[size] = 0;
  if (size < blen + 8 || memcmp(body, "--", 2) ||
      memcmp(body + 2, boundary, blen) || memcmp(body + 2 + blen, "\r\n", 2))
    goto done;
  char *headers = body + blen + 4;
  char *data = strstr(headers, "\r\n\r\n");
  if (!data || data - headers > 1024) goto done;
  *data = 0;
  char *field = strstr(headers, "Content-Disposition: form-data;");
  char *name = field ? strstr(field, "filename=\"") : NULL;
  if (!name) goto done;
  name += 10;
  char *quote = strchr(name, '"');
  if (!quote) goto done;
  *quote = 0;
  if (!wp_name(name)) goto done;
  data += 4;
  size_t footer = blen + 8;
  if ((size_t)(data - body) > size || footer > size - (size_t)(data - body))
    goto done;
  char *tail = body + size - footer;
  if (memcmp(tail, "\r\n--", 4) || memcmp(tail + 4, boundary, blen) ||
      memcmp(tail + 4 + blen, "--\r\n", 4)) goto done;
  char delimiter[76];
  snprintf(delimiter, sizeof(delimiter), "\r\n--%s", boundary);
  size_t dlen = strlen(delimiter);
  for (char *p = data; p + dlen <= tail; p++)
    if (memcmp(p, delimiter, dlen) == 0) goto done;
  if (wp_lock() < 0)
    {
      status = 409;
      message = "Filesystem busy";
      goto done;
    }
  locked = 1;
  char destination[128];
  snprintf(destination, sizeof(destination), WP_HOME "/%s", name);
  struct stat st;
  if (lstat(destination, &st) == 0)
    {
      status = 409;
      message = "File already exists; it was not overwritten";
      goto done;
    }
  if (errno != ENOENT) goto storage_error;
  fd = mkstemp(temporary);
  if (fd < 0) goto storage_error;
  created = 1;
  for (char *p = data; p < tail;)
    {
      ssize_t n = write(fd, p, tail - p);
      if (n < 0 && errno == EINTR) continue;
      if (n <= 0) goto storage_error;
      p += n;
    }
  if (fsync(fd) < 0) goto storage_error;
  int closed = close(fd);
  fd = -1;
  if (closed < 0) goto storage_error;
  if (rename(temporary, destination) < 0) goto storage_error;
  created = 0;
  puts("Content-Type: application/json\r\nCache-Control: no-store\r\n\r\n");
  printf("{\"ok\":true,\"name\":");
  wp_json(name);
  puts("}");
  result = 0;
  goto done;
storage_error:
  status = 500;
  message = "Persistent storage write failed";
done:
  if (fd >= 0 && close(fd) < 0)
    fprintf(stderr, "WebPanel: upload close failed: %d\n", errno);
  if (created && unlink(temporary) < 0)
    fprintf(stderr, "WebPanel: upload temporary cleanup failed: %d\n", errno);
  if (locked) wp_unlock();
  free(body);
  if (result) wp_error(status, message);
  wp_leave();
  return result;
}
