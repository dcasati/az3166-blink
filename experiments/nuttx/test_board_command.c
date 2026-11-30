/* SPDX-License-Identifier: Apache-2.0 */
#include <assert.h>
#define main board_command_main
#include "apps/board_main.c"
#undef main

static unsigned int calls;
static int board_error;
static struct az3166_peripheral saved;

int boardctl(unsigned int command, uintptr_t arg)
{
  struct az3166_peripheral *request = (struct az3166_peripheral *)arg;
  assert(command == AZ3166_PERIPHERAL);
  assert(request != NULL);
  calls++;
  saved = *request;
  if (board_error)
    {
      errno = board_error;
      return -1;
    }
  for (unsigned int i = 0; i < 6; i++)
    {
      request->reading[i] = i == 0 ? -1234 : i * 1000;
    }
  return 0;
}

int main(void)
{
  char *led[] = {"board", "led", "red", "on"};
  char *clear[] = {"board", "screen", "clear"};
  char *text[] = {"board", "screen", "text", "7", "ABCDEFGHIJKLMNOPQRSTU"};
  char *sensor[] = {"board", "sensors", "hts221"};
  char *big[] = {"board", "screen", "big", "3", "ABCDEFGHIJ"};
  char *medium[] = {"board", "screen", "medium", "2", "IP 255.255.255.255"};
  char *buttons[] = {"board", "buttons"};
  const char *names[] = {"hts221", "lps22hb", "lsm6dsl", "lis2mdl"};
  unsigned int before;

  assert(board_command_main(4, led) == 0);
  assert(saved.operation == AZ3166_LED && saved.target == AZ3166_LED_RED &&
         saved.value == 1);
  led[2] = "blue";
  led[3] = "off";
  assert(board_command_main(4, led) == 0);
  assert(saved.target == AZ3166_LED_BLUE && saved.value == 0);
  assert(board_command_main(3, clear) == 0);
  assert(saved.operation == AZ3166_SCREEN_CLEAR);
  assert(board_command_main(5, text) == 0);
  assert(saved.operation == AZ3166_SCREEN_TEXT && saved.value == 7 &&
         strcmp(saved.text, text[4]) == 0);
  text[3] = "0";
  text[4] = "";
  assert(board_command_main(5, text) == 0);
  assert(board_command_main(5, big) == 0);
  assert(saved.operation == AZ3166_SCREEN_LARGE && saved.value == 3 &&
         strcmp(saved.text, big[4]) == 0);
  assert(board_command_main(5, medium) == 0);
  assert(saved.operation == AZ3166_SCREEN_MEDIUM && saved.value == 2 &&
         strcmp(saved.text, medium[4]) == 0);
  assert(board_command_main(2, buttons) == 0);
  assert(saved.operation == AZ3166_BUTTONS);
  for (unsigned int i = 0; i < 4; i++)
    {
      sensor[2] = (char *)names[i];
      assert(board_command_main(3, sensor) == 0);
      assert(saved.operation == AZ3166_SENSOR && saved.target == i);
    }

  before = calls;
  led[2] = "PA9";
  assert(board_command_main(4, led) == 1);
  led[2] = "red";
  led[3] = "1";
  assert(board_command_main(4, led) == 1);
  sensor[2] = "0x6a";
  assert(board_command_main(3, sensor) == 1);
  assert(board_command_main(2, sensor) == 1);
  assert(board_command_main(4, text) == 1);
  text[3] = "8";
  assert(board_command_main(5, text) == 1);
  text[3] = "-1";
  assert(board_command_main(5, text) == 1);
  text[3] = "00";
  assert(board_command_main(5, text) == 1);
  text[3] = "0";
  text[4] = "ABCDEFGHIJKLMNOPQRSTUV";
  assert(board_command_main(5, text) == 1);
  text[4] = "\n";
  assert(board_command_main(5, text) == 1);
  text[4] = "\xff";
  assert(board_command_main(5, text) == 1);
  big[3] = "4";
  assert(board_command_main(5, big) == 1);
  big[3] = "0";
  big[4] = "ABCDEFGHIJK";
  assert(board_command_main(5, big) == 1);
  big[4] = "\t";
  assert(board_command_main(5, big) == 1);
  medium[3] = "4";
  assert(board_command_main(5, medium) == 1);
  medium[3] = "0";
  medium[4] = "IP 255.255.255.255X";
  assert(board_command_main(5, medium) == 1);
  assert(board_command_main(3, buttons) == 1);
  assert(calls == before);

  puts("EXPECTED_ERROR_BEGIN");
  board_error = EIO;
  sensor[2] = "hts221";
  assert(board_command_main(3, sensor) == 1);
  puts("EXPECTED_ERROR_END");
  puts("board command tests passed");
  return 0;
}
