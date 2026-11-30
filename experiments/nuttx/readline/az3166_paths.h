/* SPDX-License-Identifier: Apache-2.0 */
#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <sys/stat.h>

static void path_message(struct rl_common_s *vtbl, const char *message)
{
  RL_WRITE(vtbl, message, strlen(message));
}

static int path_redraw(struct rl_common_s *vtbl, const char *buf, int length)
{
  RL_WRITE(vtbl, "\r\033[K", 4);
  if (g_readline_prompt != NULL)
    {
      path_message(vtbl, g_readline_prompt);
    }
  RL_WRITE(vtbl, buf, length);
  return 1;
}

static bool path_encode(const char *path, char *encoded, size_t capacity)
{
  size_t used = 0;
  unsigned char ch;
  while ((ch = *path++) != 0)
    {
      if (ch < 32 || ch == 127)
        {
          return false;
        }
      if (!isalnum(ch) && strchr("/._-", ch) == NULL)
        {
          if (used + 1 >= capacity)
            {
              return false;
            }
          encoded[used++] = '\\';
        }
      if (used + 1 >= capacity)
        {
          return false;
        }
      encoded[used++] = ch;
    }
  encoded[used] = '\0';
  return true;
}

/* -1 leaves command-name completion in charge; 0 means no filesystem match. */
static int az3166_path_completion(struct rl_common_s *vtbl, char *buf,
                                  int buflen, int *nch)
{
  char token[PATH_MAX];
  char directory[PATH_MAX];
  char candidate[PATH_MAX];
  char common[NAME_MAX + 2];
  char encoded[CONFIG_LINE_MAX];
  struct dirent *entry;
  struct stat info;
  DIR *dir;
  const char *slash;
  const char *prefix;
  size_t used = 0;
  size_t parentlen;
  size_t prefixlen;
  size_t commonlen = 0;
  size_t namelen;
  size_t i;
  int start = 0;
  int count = 0;
  int quote = 0;
  int length = *nch;
  int pass;
  bool escaped = false;
  bool directories;

  if (length < 0 || length >= buflen)
    {
      return 0;
    }
  for (i = 0; i < (size_t)length; i++)
    {
      unsigned char ch = buf[i];
      if (escaped)
        {
          escaped = false;
        }
      else if (ch == '\\' && quote != '\'')
        {
          escaped = true;
          continue;
        }
      else if ((ch == '\'' || ch == '"') && (quote == 0 || quote == ch))
        {
          quote = quote == 0 ? ch : 0;
          continue;
        }
      else if (quote == 0 && (ch == ' ' || ch == '\t'))
        {
          start = i + 1;
          used = 0;
          continue;
        }
      else if (ch == '$' || ch == '`')
        {
          return 0; /* Do not evaluate shell substitutions during completion. */
        }
      if (used + 1 >= sizeof(token))
        {
          return 0;
        }
      token[used++] = ch;
    }
  token[used] = '\0';
  if (escaped)
    {
      return 0;
    }
  if (start == 0 && strchr(token, '/') == NULL)
    {
      return -1;
    }

  slash = strrchr(token, '/');
  parentlen = slash == NULL ? 0 : (size_t)(slash - token + 1);
  prefix = token + parentlen;
  prefixlen = strlen(prefix);
  directories = start >= 3 && strncmp(buf, "cd ", 3) == 0;
  if (parentlen == 0)
    {
      strcpy(directory, ".");
    }
  else
    {
      memcpy(directory, token, parentlen);
      directory[parentlen] = '\0';
    }

  dir = opendir(directory);
  if (dir == NULL)
    {
      if (errno != ENOENT && errno != ENOTDIR)
        {
          path_message(vtbl, "\ncompletion: cannot open directory\n");
          return path_redraw(vtbl, buf, *nch);
        }
      return 0;
    }

  /* Scan all matches for the common prefix; never complete a truncated list. */
  for (pass = 0; pass < 2; pass++)
    {
      int shown = 0;
      if (pass == 1)
        {
          if (count < 2)
            {
              break;
            }
          RL_PUTC(vtbl, '\n');
          rewinddir(dir);
        }
      for (;;)
        {
          errno = 0;
          entry = readdir(dir);
          if (entry == NULL)
            {
              if (errno != 0)
                {
                  path_message(vtbl, "\ncompletion: directory read failed\n");
                  closedir(dir);
                  return path_redraw(vtbl, buf, *nch);
                }
              break;
            }
          if (strncmp(entry->d_name, prefix, prefixlen) != 0 ||
              (entry->d_name[0] == '.' && prefix[0] != '.') ||
              strcmp(entry->d_name, ".") == 0 ||
              strcmp(entry->d_name, "..") == 0)
            {
              continue;
            }
          if (snprintf(candidate, sizeof(candidate), "%s%s%s", directory,
                       directory[strlen(directory) - 1] == '/' ? "" : "/",
                       entry->d_name) >= (int)sizeof(candidate))
            {
              continue;
            }
          bool isdir = stat(candidate, &info) == 0 && S_ISDIR(info.st_mode);
          if (directories && !isdir)
            {
              continue;
            }
          namelen = strlen(entry->d_name);
          if (namelen + (isdir ? 1 : 0) >= sizeof(common))
            {
              continue;
            }
          memcpy(candidate, entry->d_name, namelen);
          if (isdir)
            {
              candidate[namelen++] = '/';
            }
          candidate[namelen] = '\0';
          for (i = 0; i < namelen; i++)
            {
              if ((unsigned char)candidate[i] < 32 || candidate[i] == 127)
                {
                  break;
                }
            }
          if (i != namelen)
            {
              continue;
            }
          if (pass == 1)
            {
              if (shown++ < 16)
                {
                  if (path_encode(candidate, encoded, sizeof(encoded)))
                    {
                      path_message(vtbl, encoded);
                    }
                  else
                    {
                      path_message(vtbl, "(match exceeds line limit)");
                    }
                  RL_PUTC(vtbl, '\n');
                }
              continue;
            }
          if (count++ == 0)
            {
              memcpy(common, candidate, namelen + 1);
              commonlen = namelen;
            }
          else
            {
              for (i = 0; i < commonlen && common[i] == candidate[i]; i++)
                {
                }
              commonlen = i;
              common[i] = '\0';
            }
        }
      if (pass == 1 && count > 16)
        {
          path_message(vtbl, "(more matches omitted)\n");
        }
    }
  if (closedir(dir) < 0)
    {
      path_message(vtbl, "\ncompletion: directory close failed\n");
      return path_redraw(vtbl, buf, *nch);
    }
  if (count == 0)
    {
      return 0;
    }
  if (parentlen + commonlen < sizeof(candidate))
    {
      memcpy(candidate, token, parentlen);
      memcpy(candidate + parentlen, common, commonlen + 1);
      if (path_encode(candidate, encoded, sizeof(encoded)) &&
          start + strlen(encoded) < (size_t)buflen)
        {
          strcpy(buf + start, encoded);
          *nch = start + strlen(encoded);
        }
    }
  return path_redraw(vtbl, buf, *nch);
}
