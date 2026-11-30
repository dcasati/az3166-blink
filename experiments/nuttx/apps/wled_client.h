/* SPDX-License-Identifier: Apache-2.0 */
#ifndef WLED_CLIENT_H
#define WLED_CLIENT_H

#include <netinet/in.h>
#include <stdbool.h>
#include <stddef.h>

#define WLED_DEFAULT_HOST "172.16.5.173"
#define WLED_RESPONSE_MAX 2048

struct wled_debounce
{
  int stable;
  int candidate;
  int count;
};

int wled_parse_endpoint(const char *text, struct sockaddr_in *address);
int wled_next_brightness(int current);
int wled_parse_state(const char *response, size_t length, bool *on, int *bri);
bool wled_debounce_press(struct wled_debounce *state, int sample);
int wled_post_state(const struct sockaddr_in *address, const char *json,
                    bool *on, int *bri);
int wled_toggle(const struct sockaddr_in *address, bool *on, int *bri);
/* With known set, known_on/known_bri (the state from a recent response) are
 * used instead of an extra state read, so a press needs one request.
 */
int wled_step_brightness(const struct sockaddr_in *address, bool known,
                         bool known_on, int known_bri, bool *on, int *bri);

#endif
