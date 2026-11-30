#include "types.h"
#include "param.h"
#include "memlayout.h"
#include "riscv.h"
#include "spinlock.h"
#include "defs.h"
#include "net.h"
#include "week4_ip.h"

extern uint ticks;

struct week3_arp_cache week3_arpc;
struct spinlock week3_arp_lock;
static int week3_arp_ready;

static void
dispose(struct week3_arp_pkts *p)
{
  int i;

  for (i = 0; i < p->n; i++)
    kfree(p->buf[i]);
}

static void
transmit(struct week3_arp_pkts *p)
{
  int i;

  for (i = 0; i < p->n; i++)
    week2_net_tx(p->buf[i], p->len[i]);
}

void
week3_arp_init(void)
{
  initlock(&week3_arp_lock, "week3_arp");
  week3_arp_cache_init(&week3_arpc);
  week3_arp_hook = week3_arp_rx;
  week3_arp_ready = 1;
}

// Runs in interrupt context: holds the spinlock only while touching the cache, never sleeps.
void
week3_arp_rx(const uint8 *buf, int len)
{
  uint8 rep[ETH_MIN_FRAME];
  struct week3_arp_pkts send, drop;
  uint8 *out;
  int n;

  send.n = 0;
  drop.n = 0;
  acquire(&week3_arp_lock);
  n = week3_arp_process(&week3_arpc, buf, len, week2_my_mac, week2_my_ip, ticks,
                        rep, sizeof(rep), &send, &drop);
  release(&week3_arp_lock);

  dispose(&drop);
  transmit(&send);
  if (n > 0) {
    out = kalloc();
    if (out) {
      memmove(out, rep, n);
      week2_net_tx(out, n);
    }
  }
}

int
week3_arp_send(uint32 ip, uint8 *frame, int len)
{
  struct week3_arp_pkts drop;
  uint8 mac[ETHADDR_LEN];
  int r, i, started;

  if (frame == 0 || len < ETH_HDR_LEN)
    return -1;

  started = 0;
  drop.n = 0;
  acquire(&week3_arp_lock);
  r = week3_arp_lookup(&week3_arpc, ip, ticks, mac);
  if (r == WEEK3_ARP_HIT) {
    release(&week3_arp_lock);
    for (i = 0; i < ETHADDR_LEN; i++)
      frame[i] = mac[i];
    // week2_net_tx() frees the frame even when the NIC fails, so the frame is consumed either
    // way. Return 0 ("stack owns it"); a TX failure is already counted (week4_tx_err) and logged.
    // Returning its error here made callers kfree() a frame that was already freed.
    week2_net_tx(frame, len);
    return 0;
  }
  if (r == WEEK3_ARP_MISS)
    started = week3_arp_begin(&week3_arpc, ip, ticks, &drop);
  r = week3_arp_enqueue(&week3_arpc, ip, frame, len);
  release(&week3_arp_lock);

  dispose(&drop);
  if (started == 1)
    week2_arp_send_request(ip);
  return r < 0 ? -1 : 0;
}

// Called from clockintr on EVERY hart (interrupt context): must not sleep. Safe because the
// cache is only touched under week3_arp_lock and retries are paced by last_req.
void
week3_arp_tick(void)
{
  struct week3_arp_timer_out out;
  int i;

  if (!week3_arp_ready)
    return;
  acquire(&week3_arp_lock);
  week3_arp_timer(&week3_arpc, ticks, &out);
  release(&week3_arp_lock);

  for (i = 0; i < out.ndrop; i++)
    kfree(out.drop_buf[i]);
  if (out.ndrop > 0) {
    printk("week3: ARP gave up, %d queued frame(s) dropped\n", out.ndrop);
    week3_arp_dump_stats();      // counters: hit/miss, evictions, retries (no lock held here)
  }
  for (i = 0; i < out.nreq; i++)
    week2_arp_send_request(out.req_ip[i]);
}


void
week3_arp_dump_stats(void)
{
  struct week3_arp_stats st;
  int valid, incomplete, i;

  valid = incomplete = 0;
  acquire(&week3_arp_lock);
  st = week3_arpc.st;
  for (i = 0; i < WEEK3_ARP_ENTRIES; i++) {
    if (week3_arpc.e[i].state == WEEK3_ARP_VALID)
      valid++;
    else if (week3_arpc.e[i].state == WEEK3_ARP_INCOMPLETE)
      incomplete++;
  }
  release(&week3_arp_lock);
  printk("week3: arp valid=%d incomplete=%d hit=%d wait=%d miss=%d\n", valid, incomplete, st.hit, st.wait, st.miss);
  printk("week3: arp evict_valid=%d evict_incomplete=%d qfull=%d retries=%d giveup=%d\n",
         st.evict_valid, st.evict_incomplete, st.qfull, st.retries, st.giveup);
}

void
week3_arp_selftest(void)
{
  uint32 gateway_ip;
  uint8 *f;
  int i;

  // Gateway cua mang hien tai: QEMU user-mode (10.0.2.2) hoac host tap0 (-DNET_TAP).
  gateway_ip = WEEK4_GATEWAY;

  f = kalloc();
  if (f == 0) {
    printk("week3: ARP selftest allocation failed\n");
    return;
  }

  // Tao Ethernet frame gia lap can gui den gateway.
  for (i = 0; i < ETH_MIN_FRAME; i++)
    f[i] = 0;

  // Source MAC = MAC cua xv6.
  for (i = 0; i < ETHADDR_LEN; i++)
    f[ETHADDR_LEN + i] = week2_my_mac[i];

  // EtherType 0x88b5 (IEEE local experimental): a harmless marker frame, not IPv4.
  f[12] = 0x88;
  f[13] = 0xb5;

  // Payload danh dau de kiem tra.
  f[14] = 0xde;
  f[15] = 0xad;
  f[16] = 0xbe;
  f[17] = 0xef;

  printk("week3: resolve gateway %d.%d.%d.%d\n", (gateway_ip >> 24) & 0xff,
         (gateway_ip >> 16) & 0xff, (gateway_ip >> 8) & 0xff, gateway_ip & 0xff);

  // Cache ban dau chua co MAC gateway:
  // week3_arp_send se enqueue frame va phat ARP request.
  if (week3_arp_send(gateway_ip, f, ETH_MIN_FRAME) < 0) {
    printk("week3: ARP send failed\n");
    kfree(f);
  }
}

