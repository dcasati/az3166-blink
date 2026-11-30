/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#define LPWORK 0
typedef void (*worker_t)(void *);
struct work_s { int unused; };
int work_queue(int queue, struct work_s *work, worker_t worker, void *arg,
               uint32_t delay);
