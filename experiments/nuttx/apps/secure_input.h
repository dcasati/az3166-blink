/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_SECURE_INPUT_H
#define AZ3166_SECURE_INPUT_H
#include <stddef.h>

int read_secret(const char *prompt, char *buffer, size_t size);
void clear_secret(void *buffer, size_t size);
int seed_password_entropy(void);

#endif
