#include <stdint.h>
#define BOARDIOC_USER 0x19
int boardctl(unsigned int command, uintptr_t argument);
