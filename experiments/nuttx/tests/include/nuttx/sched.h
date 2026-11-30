/* SPDX-License-Identifier: Apache-2.0 */
int task_create(const char *name, int priority, int stacksize,
                int (*entry)(int, char **), char * const *argv);
