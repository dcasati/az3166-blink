#include <assert.h>
#include <errno.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#define FAR
#define aligned_data(n) __attribute__((aligned(n)))
#define begin_packed_struct
#define end_packed_struct __attribute__((packed))
#define CONFIG_IEEE80211_BROADCOM_DMABUF_ALIGNMENT 16
#define CONFIG_NET_GUARDSIZE 2
#define HEADER_SIZE 18
#define FIRST_WORD_SIZE 4
#define MAX_NETDEV_PKTSIZE 1518
#define SDPCM_CONTROL_CHANNEL 0
#define SDPCM_DATA_CHANNEL 2
#define OK 0
#define DEBUGPANIC() assert(false)
#define wlerr(...) ((void)0)
#define NETDEV_TXPACKETS(dev) ((void)(dev))

struct list_node
{
  struct list_node *prev;
  struct list_node *next;
};

#include "driver_types.h"

struct bcmf_dev_s;
typedef struct
{
  int queue_lock;
  int thread_signal;
  struct list_node tx_queue;
  void (*free_frame)(struct bcmf_dev_s *, struct bcmf_frame_s *);
} bcmf_interface_dev_t;

struct bcmf_dev_s
{
  bcmf_interface_dev_t *bus;
  struct
  {
    unsigned int d_len;
  } bc_dev;
};

static bcmf_interface_frame_t pool[8];
static unsigned int selected;
static bool allocation_fails;
static struct list_node *queued;
static unsigned int released;

int bcmf_sdpcm_queue_frame(struct bcmf_dev_s *priv,
                          struct bcmf_frame_s *frame, bool control);

static int bcmf_bdc_transmit_frame(struct bcmf_dev_s *priv,
                                   struct bcmf_frame_s *frame)
{
  return bcmf_sdpcm_queue_frame(priv, frame, false);
}

static void release_frame(struct bcmf_dev_s *priv,
                          struct bcmf_frame_s *frame)
{
  (void)priv;
  assert(frame == &pool[selected].header);
  ++released;
}

static int nxmutex_lock(int *lock)
{
  (void)lock;
  return 0;
}

static void nxmutex_unlock(int *lock)
{
  (void)lock;
}

static void list_add_tail(struct list_node *head, struct list_node *node)
{
  (void)head;
  queued = node;
}

static void nxsem_get_value(int *sem, int *value)
{
  *value = *sem;
}

static void nxsem_post(int *sem)
{
  ++*sem;
}

static bcmf_interface_frame_t *
bcmf_interface_allocate_frame(struct bcmf_dev_s *priv, bool block, bool tx)
{
  bcmf_interface_frame_t *frame = &pool[selected];

  (void)priv;
  (void)block;
  if (allocation_fails)
    {
      return NULL;
    }

  memset(frame, 0xa5, sizeof(*frame));
  frame->header.base = frame->data;
  frame->header.data = frame->data;
  frame->tx = tx;
  return frame;
}

#include "driver_functions.h"

int main(void)
{
  bcmf_interface_dev_t bus = {0};
  struct bcmf_dev_s priv = {.bus = &bus};
  unsigned int control;
  unsigned int length;
  bus.free_frame = release_frame;

  for (selected = 0; selected < 8; ++selected)
    {
      /* Receive DMA starts after the separately-read first word. */

      assert(((uintptr_t)(pool[selected].data + FIRST_WORD_SIZE) & 15) == 0);
      for (control = 0; control <= 1; ++control)
        {
          unsigned int overhead = sizeof(struct bcmf_sdpcm_header) +
                                  (control ? 0 : 2);
          unsigned int maximum = MAX_NETDEV_PKTSIZE + HEADER_SIZE - overhead;
          for (length = 1; length <= maximum; ++length)
            {
              struct bcmf_frame_s *frame =
                bcmf_sdpcm_alloc_frame(&priv, length, false, control);
              struct bcmf_sdpcm_header *header;
              size_t transfer;

              assert(frame != NULL);
#ifdef CONFIG_IEEE80211_BROADCOM_FULLMAC_SDIO
              assert(frame->base == pool[selected].data + FIRST_WORD_SIZE);
              assert(((uintptr_t)frame->base & 15) == 0);
#else
              assert(frame->base == pool[selected].data);
#endif
              assert(frame->data == frame->base + overhead);
              assert(frame->len == length + overhead);
              memset(frame->data, 0x5a, length);
              assert(bcmf_sdpcm_queue_frame(&priv, frame, control) == OK);
              header = (struct bcmf_sdpcm_header *)frame->base;
              assert(header->size == frame->len);
              assert(header->checksum == (uint16_t)(frame->len ^ 0xffff));
              assert(header->data_offset == overhead);
              assert(header->channel == (control ? 0 : 2));
              assert(frame->data[0] == 0x5a &&
                     frame->data[length - 1] == 0x5a);
              assert(queued == &pool[selected].list_entry);
              transfer = (frame->len + 63u) & ~63u;
              assert(frame->base + transfer <=
                     pool[selected].data + sizeof(pool[selected].data));
            }

          assert(bcmf_sdpcm_alloc_frame(&priv, maximum + 1,
                                       false, control) == NULL);
        }

      /* Native receive reuses its original buffer for ARP/IP responses. */

      for (length = 42; length <= MAX_NETDEV_PKTSIZE; ++length)
        {
          bcmf_interface_frame_t *rx =
            bcmf_interface_allocate_frame(&priv, false, false);
          struct bcmf_frame_s *reply = &rx->header;
          unsigned int overhead = HEADER_SIZE;
          struct bcmf_sdpcm_header *header;

          reply->data += overhead;
          reply->len = length + overhead;
          memset(reply->data, 0x5a, length);
          assert(bcmf_sdpcm_queue_frame(&priv, reply, false) == OK);
#ifdef CONFIG_IEEE80211_BROADCOM_FULLMAC_SDIO
          assert(reply->base == rx->data + FIRST_WORD_SIZE);
          assert(((uintptr_t)reply->base & 15) == 0);
#else
          assert(reply->base == rx->data);
#endif
          header = (struct bcmf_sdpcm_header *)reply->base;
          assert(header->size == length + overhead);
          assert(header->data_offset == overhead);
          assert(header->channel == SDPCM_DATA_CHANNEL);
          for (unsigned int i = 0; i < length; ++i)
            {
              assert(reply->data[i] == 0x5a);
            }
          assert(reply->base + ((reply->len + 63u) & ~63u) <=
                 rx->data + sizeof(rx->data));
        }
    }

#ifdef CONFIG_IEEE80211_BROADCOM_FULLMAC_SDIO
  selected = 0;
  struct bcmf_frame_s *oversized =
    &bcmf_interface_allocate_frame(&priv, false, false)->header;
  oversized->len = sizeof(pool[0].data) - FIRST_WORD_SIZE + 1;
  queued = NULL;
  assert(bcmf_sdpcm_queue_frame(&priv, oversized, false) == -EINVAL);
  assert(queued == NULL && oversized->base == pool[0].data);
  oversized->len = sizeof(pool[0].data) - FIRST_WORD_SIZE;
  assert(bcmf_sdpcm_queue_frame(&priv, oversized, false) == -EINVAL);
  assert(queued == NULL && oversized->base == pool[0].data);
  oversized->data = oversized->base + HEADER_SIZE;
  priv.bc_dev.d_len = sizeof(pool[0].data) - FIRST_WORD_SIZE - HEADER_SIZE;
  assert(bcmf_transmit(&priv, oversized) == -EIO);
  assert(released == 1 && queued == NULL);
#endif

  selected = 0;
  struct bcmf_frame_s *valid =
    &bcmf_interface_allocate_frame(&priv, false, false)->header;
  valid->data += HEADER_SIZE;
  priv.bc_dev.d_len = 42;
  released = 0;
  assert(bcmf_transmit(&priv, valid) == OK && released == 0);

  allocation_fails = true;
  assert(bcmf_sdpcm_alloc_frame(&priv, 32, false, false) == NULL);
  puts("BCM frame alignment, bounds and wire-header regression passed");
  return 0;
}
