/* SPDX-License-Identifier: Apache-2.0 */
static int webpanel_cgi_route(const char *path)
{
  const char *name;
  const char *prefix = CONFIG_THTTPD_CGI_PATH "/";
  size_t length = strlen(prefix);
  if (strncmp(path, "cgi-bin/", 8) == 0)
    name = path + 8;
  else if (strncmp(path, prefix, length) == 0)
    name = path + length;
  else
    return 0;
  return strcmp(name, "sysinfo") == 0 || strcmp(name, "files") == 0 ||
         strcmp(name, "upload") == 0 || strcmp(name, "sensors") == 0 ? 1 : -1;
}
