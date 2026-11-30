struct ether_addr
{
  unsigned char ether_addr_octet[6];
};
int wapi_get_ap(int, const char *, struct ether_addr *);
