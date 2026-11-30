/* SPDX-License-Identifier: Apache-2.0 */
#ifndef AZ3166_CRON_RUNTIME_H
#define AZ3166_CRON_RUNTIME_H

int cron_install(const char *path);
int cron_remove(void);
int cron_list(void);
int cron_control(const char *action);

#endif
