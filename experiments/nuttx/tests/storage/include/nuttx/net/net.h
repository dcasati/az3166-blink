/* SPDX-License-Identifier: Apache-2.0 */
int net_trylock(void);
void net_unlock(void);
struct net_driver_s *netdev_findbyname(const char *name);
