/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#include <stdbool.h>
#include <ctype.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>

#define CONFIG_LINE_MAX 160
struct rl_common_s { int unused; };
static const char *g_readline_prompt = "nsh> ";
static char output[32768];
static size_t output_length;

static void capture(struct rl_common_s *vtbl, const char *text, size_t length)
{
  (void)vtbl;
  assert(output_length + length < sizeof(output));
  memcpy(output + output_length, text, length);
  output_length += length;
  output[output_length] = 0;
}

#define RL_WRITE(v, s, n) capture(v, s, n)
#define RL_PUTC(v, c) do { char ch_ = c; capture(v, &ch_, 1); } while (0)
#include "readline/az3166_paths.h"

static void complete(const char *input, const char *expected, int capacity)
{
  struct rl_common_s vtbl;
  char line[CONFIG_LINE_MAX] = {0};
  int length = strlen(input);
  assert(length < capacity);
  strcpy(line, input);
  output_length = 0;
  int ret = az3166_path_completion(&vtbl, line, capacity, &length);
  assert(ret >= 0);
  if (strcmp(line, expected) != 0)
    {
      fprintf(stderr, "completion '%s' -> '%s', wanted '%s'\n", input,
              line, expected);
      assert(false);
    }
  assert(length == (int)strlen(line));
}

int main(void)
{
  struct rl_common_s vtbl;
  char command[] = "hel";
  int length = 3;
  assert(az3166_path_completion(&vtbl, command, sizeof(command), &length) == -1);
  assert(mkdir("folder", 0700) == 0);
  assert(mkdir("folder/deeper", 0700) == 0);
  assert(mkdir("foxtrot", 0700) == 0);
  FILE *file = fopen("folder/document.txt", "w");
  assert(file != NULL && fclose(file) == 0);
  file = fopen("folder/dot other", "w");
  assert(file != NULL && fclose(file) == 0);
  file = fopen("folder/quote'$;.txt", "w");
  assert(file != NULL && fclose(file) == 0);
  complete("cd fol", "cd folder/", 160);
  complete("cat folder/doc", "cat folder/document.txt", 160);
  complete("cat folder/do", "cat folder/do", 160);
  assert(strstr(output, "document.txt") != NULL);
  assert(strstr(output, "dot\\ other") != NULL);
  complete("cat folder/dot\\ o", "cat folder/dot\\ other", 160);
  complete("cat \"folder/dot o", "cat folder/dot\\ other", 160);
  complete("cat folder/quo", "cat folder/quote\\'\\$\\;.txt", 160);
  complete("cd folder/d", "cd folder/deeper/", 160);
  complete("ls ./fol", "ls ./folder/", 160);
  complete("cat folder/nope", "cat folder/nope", 160);
  complete("cat folder/doc", "cat folder/doc", 16);
  char directory[PATH_MAX];
  assert(getcwd(directory, sizeof(directory)) != NULL);
  char input[PATH_MAX];
  char expected[PATH_MAX];
  assert(snprintf(input, sizeof(input), "cd %s/fol", directory) < 160);
  assert(snprintf(expected, sizeof(expected), "cd %s/folder/", directory) < 160);
  complete(input, expected, 160);
  for (int i = 0; i < 20; i++)
    {
      char name[32];
      snprintf(name, sizeof(name), "many%02d", i);
      file = fopen(name, "w");
      assert(file != NULL && fclose(file) == 0);
    }
  complete("cat many", "cat many", 160);
  assert(strstr(output, "more matches omitted") != NULL);
  char longname[180];
  memset(longname, 'x', sizeof(longname));
  memcpy(longname, "grow", 4);
  longname[sizeof(longname) - 1] = 0;
  file = fopen(longname, "w");
  assert(file != NULL && fclose(file) == 0);
  file = fopen("growup", "w");
  assert(file != NULL && fclose(file) == 0);
  complete("cat grow", "cat grow", 160);
  assert(strstr(output, "match exceeds line limit") != NULL);
  puts("Filesystem completion: relative/absolute paths, directories, quoting, ambiguity and bounds pass");
  return 0;
}
