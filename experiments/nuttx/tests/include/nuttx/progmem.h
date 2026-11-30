#include <stddef.h>
#include <sys/types.h>
size_t up_progmem_getaddress(size_t page);
size_t up_progmem_erasesize(size_t page);
ssize_t up_progmem_write(size_t address, const void *data, size_t length);
