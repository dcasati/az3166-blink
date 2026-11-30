/* SPDX-License-Identifier: Apache-2.0 */
#include <arch/board/wifi_boot.h>
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>

static int stage;
static int failure;
static int called;
static struct wifi_profile *profile_address;

static void phase(enum wifi_boot_phase phase)
{
  if (phase <= WIFI_BOOT_DHCP)
    {
      assert((int)phase == called + 1);
    }
  if (phase >= WIFI_BOOT_WAIT)
    {
      const unsigned char *data = (const unsigned char *)profile_address;
      for (size_t i = 0; i < sizeof(*profile_address); i++)
        {
          assert(data[i] == 0);
        }
    }
  if (phase == WIFI_BOOT_READY)
    {
      assert(failure == 0 && called == 5);
    }
}

static int step(void)
{
  called++;
  assert(called == ++stage);
  return failure == called ? -EIO : 0;
}

static int load(struct wifi_profile *profile)
{
  profile_address = profile;
  strcpy(profile->ssid, "test-network");
  strcpy(profile->passphrase, "test-passphrase");
  return step();
}

static int associate(const char *ssid, const char *secret)
{
  assert(strcmp(ssid, "test-network") == 0);
  assert(strcmp(secret, "test-passphrase") == 0);
  return step();
}

int main(void)
{
  struct wifi_boot_ops ops = {load, step, associate, step, step, phase};
  for (failure = 0; failure <= 5; failure++)
    {
      stage = 0;
      called = 0;
      assert(wifi_boot_connect(&ops) == (failure ? -EIO : 0));
      assert(called == (failure ? failure : 5));
    }
  puts("Boot Wi-Fi ordering, fail-fast stages and credential wiping pass");
  return 0;
}
