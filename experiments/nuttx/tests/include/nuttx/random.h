/* SPDX-License-Identifier: Apache-2.0 */
#include <stdint.h>
#define RND_SRC_HW 0
void up_rngaddentropy(int source, const uint32_t *buffer, unsigned int count);
void up_rngreseed(void);
