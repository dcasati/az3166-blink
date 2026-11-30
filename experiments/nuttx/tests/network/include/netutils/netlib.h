#include <netinet/in.h>
int netlib_ifup(const char *);
int netlib_obtain_ipv4addr(const char *);
int netlib_get_ipv4addr(const char *, struct in_addr *);
