// nslookup <name> [dns_server]  -- resolve an IPv4 address (A record) over UDP.
// Slirp mode only: QEMU's built-in DNS is at 10.0.2.3. TAP mode has no DNS server.
//
// recvfrom() has no timeout, so every attempt forks two children:
//   A: blocks in recvfrom, parses the reply, reports through a pipe
//   B: pause(DNS_TMO_TICKS) then exits
// The parent wait()s for whichever finishes first, kills the other, and retries on timeout.
#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "user/dns.h"
 
#define DNS_PORT       53
#define DNS_TMO_TICKS  30      // 3 s (1 tick = 100 ms)
#define DNS_TRIES      3       // first attempt + 2 retries
#define MAKE_IP(a,b,c,d) (((uint32)(a)<<24)|((uint32)(b)<<16)|((uint32)(c)<<8)|(uint32)(d))
#define DEFAULT_SERVER MAKE_IP(10, 0, 2, 3)
 
#define R_TIMEOUT  1           // internal result code, not a DNS_E_*
#define R_SYSERR   2
 
// ---------------------------------------------------------------------------
// ASSUMED socket API. sysnet.c / user.h were not available when this was written:
// check these two wrappers against the real prototypes and fix ONLY here.
//   int socket(void);  int bind(int fd, int port);
//   int sendto(int fd, const void *buf, int n, uint32 ip, int port); // confirmed (user.h:57); ip: host order
//   int recvfrom(int fd, char *buf, int max, uint32 *ip, int *port); // returns bytes
// ---------------------------------------------------------------------------
static int
net_send(int fd, uint32 ip, int port, uint8 *buf, int len)
{
  return sendto(fd, buf, len, ip, port);
}
 
static int
net_recv(int fd, uint8 *buf, int max)
{
  uint32 sip;
  int sport;
  return recvfrom(fd, (char *)buf, max, &sip, &sport);
}
 
// Local copy so this file builds before Duong's parseip() lands in ulib.
// After the merge: delete this function and call parseip() (same dotted-quad -> host order).
static int
ns_parseip(const char *s, uint32 *out)
{
  uint32 v = 0, part;
  int i, digits;
 
  for (i = 0; i < 4; i++) {
    part = 0;
    digits = 0;
    while (*s >= '0' && *s <= '9') {
      part = part * 10 + (*s - '0');
      if (++digits > 3 || part > 255)
        return -1;
      s++;
    }
    if (digits == 0)
      return -1;
    v = (v << 8) | part;
    if (i < 3) {
      if (*s != '.')
        return -1;
      s++;
    }
  }
  if (*s != 0)
    return -1;
  *out = v;
  return 0;
}
 
struct result {
  int code;
  uint32 ip;
};
 
static void
print_ip(uint32 ip)
{
  printf("%d.%d.%d.%d", (ip >> 24) & 0xff, (ip >> 16) & 0xff, (ip >> 8) & 0xff, ip & 0xff);
}
 
// One attempt: returns DNS_OK / DNS_E_* / R_TIMEOUT / R_SYSERR.
static int
await_reply(int fd, uint16 id, uint32 *ip)
{
  int p[2], a, b, first, other, r;
  struct result res;
 
  if (pipe(p) < 0)
    return R_SYSERR;
  a = fork();
  if (a < 0) {
    close(p[0]); close(p[1]);
    return R_SYSERR;
  }
  if (a == 0) {                          // child A: receiver
    uint8 buf[DNS_MAX_MSG];
    int n;
 
    close(p[0]);
    for (;;) {
      n = net_recv(fd, buf, sizeof buf);
      if (n < 0) {
        res.code = R_SYSERR;
        break;
      }
      res.code = dns_parse_reply(buf, n, id, &res.ip);
      if (res.code != DNS_E_ID)          // stray / foreign packet: keep waiting
        break;
    }
    write(p[1], &res, sizeof res);
    exit(0);
  }
  b = fork();
  if (b < 0) {
    kill(a); wait(0);
    close(p[0]); close(p[1]);
    return R_SYSERR;
  }
  if (b == 0) {                          // child B: timer
    close(p[0]); close(p[1]);
    pause(DNS_TMO_TICKS);
    exit(0);
  }
 
  first = wait(0);
  other = (first == a) ? b : a;
  kill(other);
  wait(0);
 
  if (first == a && read(p[0], &res, sizeof res) == sizeof res) {
    r = res.code;
    *ip = res.ip;
  } else {
    r = R_TIMEOUT;
  }
  close(p[0]);
  close(p[1]);
  return r;
}
 
static void
usage(void)
{
  fprintf(2, "usage: nslookup <name> [dns_server]\n");
  exit(1);
}
 
int
main(int argc, char *argv[])
{
  uint8 q[DNS_MAX_MSG];
  uint32 server = DEFAULT_SERVER, ip = 0;
  uint16 id;
  int fd, qlen, port, i, tries, r = R_TIMEOUT;
 
  if (argc < 2 || argc > 3)
    usage();
  if (argc == 3 && ns_parseip(argv[2], &server) < 0) {
    fprintf(2, "nslookup: bad server address '%s'\n", argv[2]);
    usage();
  }
#ifdef NET_TAP
  if (argc < 3) {
    fprintf(2, "nslookup: TAP mode has no DNS server; pass one explicitly\n");
    exit(1);
  }
#endif
 
  id = (uint16)(uptime() * 31 + getpid());
  qlen = dns_build_query(q, sizeof q, id, argv[1]);
  if (qlen < 0) {
    fprintf(2, "nslookup: invalid name '%s'\n", argv[1]);
    exit(1);
  }
 
  fd = socket();
  if (fd < 0) {
    fprintf(2, "nslookup: socket failed\n");
    exit(1);
  }
  // Source port: try a few until one is free (assumes sendto does not auto-bind).
  port = 40000 + (getpid() % 2000);
  for (i = 0; i < 8 && bind(fd, port + i) < 0; i++)
    ;
  if (i == 8) {
    fprintf(2, "nslookup: cannot bind a source port\n");
    close(fd);
    exit(1);
  }
 
  for (tries = 0; tries < DNS_TRIES; tries++) {
    if (net_send(fd, server, DNS_PORT, q, qlen) < 0) {
      fprintf(2, "nslookup: send failed\n");
      close(fd);
      exit(1);
    }
    r = await_reply(fd, id, &ip);      // same ID on retry: a late reply to try N still matches
    if (r != R_TIMEOUT)
      break;
    if (tries + 1 < DNS_TRIES)
      printf("nslookup: no reply, retrying (%d/%d)\n", tries + 1, DNS_TRIES - 1);
  }
  close(fd);
 
  switch (r) {
  case DNS_OK:
    printf("Server:  ");  print_ip(server);  printf("\n");
    printf("Name:    %s\n", argv[1]);
    printf("Address: ");  print_ip(ip);      printf("\n");
    exit(0);
  case DNS_E_NXDOMAIN:
    printf("** can't find %s: NXDOMAIN\n", argv[1]);
    exit(1);
  case DNS_E_SERVER:
    printf("** server failed to answer %s (SERVFAIL/REFUSED)\n", argv[1]);
    exit(1);
  case DNS_E_NOANSWER:
    printf("** no A record for %s\n", argv[1]);
    exit(1);
  case R_TIMEOUT:
    printf("nslookup: timeout, no reply from ");  print_ip(server);  printf("\n");
    exit(1);
  default:
    printf("nslookup: error (%d)\n", r);
    exit(1);
  }
}
 
