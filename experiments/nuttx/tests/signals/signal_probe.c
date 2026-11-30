#include <unistd.h>

int main(int argc, char *argv[])
{
  (void)argc;
  (void)argv;

  /* An ignored signal must not look like termination just by waking sleep. */

  for (;;)
    {
      sleep(60);
    }

  return 0;
}
