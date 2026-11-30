#include <sys/types.h>
pid_t task_create(const char *, int, int, int (*)(int, char **), char *const []);
