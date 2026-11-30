/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_WP_COMMON_H
#define AZ3166_WP_COMMON_H
#include <stddef.h>
#ifndef WP_HOME
#define WP_HOME "/home/operator"
#endif
#define WP_MAX_BODY 32768
int wp_enter(void);
void wp_leave(void);
int wp_lock(void);
void wp_unlock(void);
int wp_origin(const char *origin);
int wp_mutation(void);
int wp_name(const char *name);
int wp_query(const char *query, const char *key, char *out, size_t capacity);
int wp_read_body(void *buffer, size_t length);
void wp_error(int status, const char *message);
void wp_json(const char *text);
#endif
