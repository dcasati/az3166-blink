/* Drive the pinned driver's real SDIO persistent-failure tracker. */
#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>

#define FAR
#define BCMF_WEDGE_MIN_FAILURES 16

#include "wedge_types.h"
#include "wedge_functions.h"

static bool feed(struct bcmf_sdio_wedge_s *w, int count, clock_t start,
                 clock_t step, clock_t limit)
{
  bool reset = false;
  for (int i = 0; i < count; i++)
    {
      reset = bcmf_sdio_wedge_update(w, -ETIMEDOUT, start + i * step, limit);
      if (reset && i + 1 < count)
        {
          return true;
        }
    }

  return reset;
}

int main(void)
{
  struct bcmf_sdio_wedge_s w = {0};

  /* Unarmed (before the thread runs) and disabled never reset. */

  assert(!feed(&w, 1000, 0, 100, 30));
  w.armed = true;
  assert(!feed(&w, 1000, 0, 100, 0));
  w.failures = 0;

  /* Long-lasting but fewer than the minimum failures: no reset. */

  assert(!feed(&w, 15, 0, 100, 30));
  assert(w.failures == 15);

  /* The sixteenth failure after the time limit resets. */

  assert(bcmf_sdio_wedge_update(&w, -ETIMEDOUT, 2000, 30));

  /* Many quick failures inside the time limit do not reset. */

  w.failures = 0;
  assert(!feed(&w, 100, 1000, 0, 30));
  assert(!bcmf_sdio_wedge_update(&w, -EIO, 1029, 30));
  assert(bcmf_sdio_wedge_update(&w, -EIO, 1030, 30));

  /* A success ends the run; time restarts at the next failure. */

  w.failures = 0;
  assert(!feed(&w, 20, 0, 1, 30));
  assert(!bcmf_sdio_wedge_update(&w, OK_RESULT, 25, 30));
  assert(w.failures == 0);
  assert(!feed(&w, 20, 26, 1, 30));
  assert(feed(&w, 20, 46, 1, 30));

  /* Positive byte counts also count as success. */

  assert(!bcmf_sdio_wedge_update(&w, 4, 100, 30));
  assert(w.failures == 0);

  /* Tick counter wraparound uses modular elapsed time. */

  w.failures = 0;
  clock_t near = (clock_t)-10;
  assert(!feed(&w, 16, near, 0, 30));
  assert(!bcmf_sdio_wedge_update(&w, -ETIMEDOUT, near + 29, 30));
  assert(bcmf_sdio_wedge_update(&w, -ETIMEDOUT, near + 30, 30));

  /* The counter saturates instead of wrapping to zero. */

  w.failures = UINT32_MAX - 1;
  w.first_failure = 0;
  (void)bcmf_sdio_wedge_update(&w, -EIO, 1, 30);
  (void)bcmf_sdio_wedge_update(&w, -EIO, 2, 30);
  assert(w.failures == UINT32_MAX);
  assert(w.first_failure == 0);

  /* A dead function is detected even when another keeps succeeding. */

  struct bcmf_sdio_wedge_s f1 = {.armed = true};
  struct bcmf_sdio_wedge_s f2 = {.armed = true};
  bool fired = false;
  for (clock_t t = 0; t < 40 && !fired; t++)
    {
      assert(!bcmf_sdio_wedge_update(&f1, OK_RESULT, t, 30));
      fired = bcmf_sdio_wedge_update(&f2, -ETIMEDOUT, t, 30);
    }

  assert(fired);

  puts("bcmf wedge tracker: ok");
  return 0;
}
