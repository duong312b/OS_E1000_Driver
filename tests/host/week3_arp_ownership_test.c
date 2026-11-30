// Leak / double-free check for the ARP cache (pure layer, week 6).
// Every buffer handed to week3_arp_enqueue() must come back EXACTLY once: in a `send` list, in a
// `drop` list (eviction, give-up) or by being refused (enqueue < 0). A buffer that never comes back is
// a leaked kalloc page, one that comes back twice is a double free. Random operations + invariants
// checked after every step, several seeds, with the tick counter wrapping around.
//   gcc -Wall -Werror -Ikernel -o /tmp/own tests/host/week3_arp_ownership_test.c kernel/net.c kernel/week3_arp.c
#include <stdio.h>
#include <string.h>
#include "types.h"
#include "net.h"

#define NBUF 64
#define NIP  40
static uint8 bufs[NBUF][64];
static int where[NBUF];                 // 0 = caller/pool, 1 = inside the cache
static struct week3_arp_cache C;
static unsigned long long rs;
static int fails;

static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 11); }
static int idx_of(const uint8 *p) { return (int)((p - &bufs[0][0]) / 64); }
#define BAD(...) do { if (fails++ < 10) { printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

static void
give_back(uint8 *p, const char *who)
{
  int i = idx_of(p);

  if (i < 0 || i >= NBUF || p != bufs[i]) { BAD("%s returned a pointer that was never queued", who); return; }
  if (where[i] != 1) BAD("%s returned buffer %d that is not in the cache (double free)", who, i);
  where[i] = 0;
}

static void
take_list(const struct week3_arp_pkts *l, const char *who)
{
  int i;
  for (i = 0; i < l->n; i++) give_back(l->buf[i], who);
}

static void
check_invariants(void)
{
  int seen[NBUF], i, j, n, held = 0, inc = 0, k;

  memset(seen, 0, sizeof seen);
  for (i = 0; i < WEEK3_ARP_ENTRIES; i++) {
    struct week3_arp_entry *e = &C.e[i];
    if (e->state == WEEK3_ARP_FREE) { if (e->nq) BAD("free entry holds frames"); continue; }
    if (e->state == WEEK3_ARP_INCOMPLETE) inc++;
    if (e->state == WEEK3_ARP_VALID && e->nq) BAD("VALID entry with queued frames (they would never be sent)");
    if (e->nq > WEEK3_ARP_QUEUE) BAD("nq %d > queue size", e->nq);
    for (j = i + 1; j < WEEK3_ARP_ENTRIES; j++)
      if (C.e[j].state != WEEK3_ARP_FREE && C.e[j].ip == e->ip) BAD("duplicate entry for one IP");
    for (k = 0; k < e->nq; k++) {
      n = idx_of(e->q[k]);
      if (n < 0 || n >= NBUF || e->q[k] != bufs[n]) { BAD("queue holds a foreign pointer"); continue; }
      if (seen[n]++) BAD("buffer %d queued twice", n);
      if (where[n] != 1) BAD("buffer %d queued but caller thinks it owns it", n);
      held++;
    }
  }
  n = 0;
  for (i = 0; i < NBUF; i++) n += where[i];
  if (n != held) BAD("leak: %d buffers marked in-cache but only %d are in queues", n, held);
  if (inc > WEEK3_ARP_MAX_INCOMPLETE) BAD("%d INCOMPLETE entries > cap", inc);
}

// What week3_arp_kernel.c:week3_arp_send does, step by step.
static void
op_send(uint32 ip, uint32 now)
{
  struct week3_arp_pkts drop;
  uint8 mac[ETHADDR_LEN];
  int r, i, started = 0;

  for (i = 0; i < NBUF && where[i]; i++) ;
  if (i == NBUF) return;                                  // all buffers busy
  drop.n = 0;
  r = week3_arp_lookup(&C, ip, now, mac);
  if (r == WEEK3_ARP_HIT) return;                         // sent at once, buffer consumed (not tracked)
  if (r == WEEK3_ARP_MISS) started = week3_arp_begin(&C, ip, now, &drop);
  take_list(&drop, "begin/drop");
  (void)started;
  r = week3_arp_enqueue(&C, ip, bufs[i], 60);
  if (r == 0) where[i] = 1;                               // else: caller keeps it
}

static void
run(unsigned long long seed, uint32 t0)
{
  struct week3_arp_pkts send, drop;
  struct week3_arp_timer_out out;
  uint8 mac[ETHADDR_LEN] = {2, 0, 0, 0, 0, 1};
  uint32 now = t0;
  int step, k, i;

  rs = seed;
  memset(where, 0, sizeof where);
  week3_arp_cache_init(&C);
  for (step = 0; step < 200000 && fails == 0; step++) {
    uint32 ip = MAKE_IP_ADDR(10, 0, 0, 1 + rnd() % NIP);
    now += rnd() % 16;
    k = rnd() % 10;
    if (k < 5) {
      op_send(ip, now);
    } else if (k < 7) {
      week3_arp_learn(&C, ip, mac, now, &send, &drop);
      take_list(&send, "learn/send");
      take_list(&drop, "learn/drop");
      for (i = 0; i < send.n; i++)
        if (memcmp(send.buf[i], mac, 6) != 0) BAD("queued frame was not given the learned MAC");
    } else if (k < 9) {
      week3_arp_timer(&C, now, &out);
      for (i = 0; i < out.ndrop; i++) give_back(out.drop_buf[i], "timer/drop");
    } else {
      now += 700;                                         // let VALID entries expire
      week3_arp_timer(&C, now, &out);
      for (i = 0; i < out.ndrop; i++) give_back(out.drop_buf[i], "timer/drop");
    }
    check_invariants();
  }
  // Drain: after enough timer rounds nothing may remain queued (give-up path frees everything).
  for (step = 0; step < 6; step++) {
    now += WEEK3_ARP_RETRY;
    week3_arp_timer(&C, now, &out);
    for (i = 0; i < out.ndrop; i++) give_back(out.drop_buf[i], "drain/drop");
  }
  check_invariants();
  for (i = 0; i < NBUF; i++)
    if (where[i]) BAD("seed %llu: buffer %d still owned by the cache after give-up (leak)", seed, i);
}

int
main(void)
{
  static const unsigned long long seeds[] = {1, 2, 3, 0x9e3779b97f4a7c15ULL, 12345, 777};
  unsigned i;

  for (i = 0; i < sizeof seeds / sizeof seeds[0]; i++) {
    run(seeds[i], 1000);
    run(seeds[i], 0xffffff00u);                           // tick counter wraps during the run
  }
  if (fails == 0)
    printf("PASS  week3_arp_ownership: 12 runs x 200000 random ops, no leak / double free / cap violation\n");
  return fails != 0;
}
