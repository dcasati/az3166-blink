/* SPDX-License-Identifier: Apache-2.0 */
#include <stdatomic.h>

static atomic_flag g_toybox_busy = ATOMIC_FLAG_INIT;
void *az3166_toybox_optargs;
static int run_task(int argc, char **argv);

int main(int argc, char **argv)
{
  int ret;

  if (atomic_flag_test_and_set(&g_toybox_busy))
    {
      fprintf(stderr, "toybox: busy or previously interrupted; "
              "finish the active invocation, or reset after forced termination\n");
      return 1;
    }

  ret = run_task(argc, argv);
  atomic_flag_clear(&g_toybox_busy);
  return ret;
}
