// nettests.c – khung test mạng chạy trong xv6. Mỗi test tự kiểm tra, in PASS/FAIL.
#include "kernel/types.h"
#include "kernel/stat.h"
#include "user/user.h"
#include "kernel/netinfo.h"

static int npass, nfail, nskip;

// CHECK: chi kiem tra dieu kien, khong can biet wait() tra ve gia tri nao.
// Dung khi khong can biet gia tri tra ve -> tiet kiem tai nguyen
#define CHECK(cond) do { \
  if (!(cond)) { \
    printf("  check failed: %s (dòng %d)\n", #cond, __LINE__); \
    return -1; \
  } \
} while (0)

// CHECK_EQ: kiem tra dieu kien va tra ve gia tri cua wait().
#define CHECK_EQ(a, b) do { \
  int _a = (int)(a), _b = (int)(b); \
  if (_a != _b) { \
    printf("  check failed: %s == %s (%d != %d, dòng %d)\n", #a, #b, _a, _b, __LINE__); \
    return -1; \
  } \
} while(0)

#define SKIP(why) do { \
  printf("  skip: %s\n", why); \
  return 1; \
} while(0)

struct test { const char *name; int (*fn)(void); };

// ---- Các test ------

#ifdef HAVE_SOCKET
static int test_e1000_init(void) { // pass lhi MAC doc tu E1000 khop MAC cua stack
  struct netinfo st;
  CHECK_EQ(netinfo(&st), 0);
  CHECK(st.mac[0] == 0x52 && st.mac[1] == 0x54 && st.mac[2] == 0x00 &&
        st.mac[3] == 0x12 && st.mac[4] == 0x34 && st.mac[5] == 0x56);
  return 0;
}

static int test_arp_request_tx(void) { // pass khi tu luc boot gui >= 1 khung ARP request ra NIC
  struct netinfo st;
  CHECK_EQ(netinfo(&st), 0);
  CHECK(st.tx_frames >= 1);
  return 0;
}
#else
static int test_e1000_init(void) { SKIP("need HAVE_SOCKET"); }
static int test_arp_request_tx(void) { SKIP("need HAVE_SOCKET"); }
#endif

// chua co syscall van bien dich duoc
#ifdef HAVE_SOCKET
#define TPORT 4000

static int test_socket_open_close(void) {
  int fd = socket();
  CHECK(fd >= 0);
  CHECK_EQ(close(fd), 0);
  return 0;
}

static int test_bind_ok(void) {
  int fd = socket();
  CHECK(fd >= 0);
  CHECK_EQ(bind(fd, TPORT), 0);
  close(fd);
  return 0;
}

static int test_bind_bad_fd(void) {
  CHECK(bind(-1, TPORT) < 0);
  CHECK(bind(999, TPORT) < 0);
  CHECK(bind(0, TPORT) < 0);               // fd 0 là console, không phải socket
  return 0;
}

static int test_close_frees_port(void) {   // đóng socket thì bind lại cùng cổng được
  int a = socket();
  CHECK(a >= 0);
  CHECK_EQ(bind(a, TPORT), 0);
  CHECK_EQ(close(a), 0);
  int b = socket();
  CHECK(b >= 0);
  CHECK_EQ(bind(b, TPORT), 0);
  close(b);
  return 0;
}

// ---------------- Tuan 4/5 (NET-63): sendto / recvfrom / netinfo ----------------
// IP cua xv6 doc tu netinfo() trong main(): 10.0.2.15 (slirp) hoac 192.168.100.2 (TAP).
// Gui toi IP nay (hoac 127.x) la loopback trong kernel: khong ra day, khong can mang.
static uint32 myip;
#define MYIP   myip
#define SLIRP_IP 0x0a00020f          // 10.0.2.15
#define TAP_IP   0xc0a86402          // 192.168.100.2
#define MAXDG  1472
#define BADPTR ((char *)0x3fffff0000L)   // dia chi user chua map

static char big[MAXDG + 8], rbuf[MAXDG + 8];

static int test_netinfo_basic(void) {
  struct netinfo st;
  CHECK_EQ(netinfo(&st), 0);
  CHECK(st.ip == SLIRP_IP || st.ip == TAP_IP);
  CHECK(st.mac[0] == 0x52 && st.mac[1] == 0x54 && st.mac[5] == 0x56);
  CHECK(netinfo(0) < 0);
  CHECK(netinfo((struct netinfo *)BADPTR) < 0);
  return 0;
}

static int test_loopback_send_recv(void) {
  int a = socket(), b = socket();
  uint32 ip = 0; int port = 0;
  CHECK(a >= 0 && b >= 0);
  CHECK_EQ(bind(a, 4001), 0);
  CHECK_EQ(bind(b, 4002), 0);
  CHECK_EQ(sendto(b, "hello", 5, MYIP, 4001), 5);
  memset(rbuf, 0, 16);
  CHECK_EQ(recvfrom(a, rbuf, sizeof(rbuf), &ip, &port), 5);
  CHECK(memcmp(rbuf, "hello", 5) == 0);
  CHECK(ip == MYIP);
  CHECK_EQ(port, 4002);
  close(a); close(b);
  return 0;
}

static int test_zero_and_max_dgram(void) {
  int a = socket();
  CHECK(a >= 0);
  CHECK_EQ(bind(a, 4005), 0);
  CHECK_EQ(sendto(a, big, 0, MYIP, 4005), 0);
  CHECK_EQ(recvfrom(a, rbuf, sizeof(rbuf), 0, 0), 0);
  for (int i = 0; i < MAXDG; i++) big[i] = i * 7;
  CHECK_EQ(sendto(a, big, MAXDG, MYIP, 4005), MAXDG);
  CHECK_EQ(recvfrom(a, rbuf, sizeof(rbuf), 0, 0), MAXDG);
  CHECK(memcmp(rbuf, big, MAXDG) == 0);
  close(a);
  return 0;
}

static int test_sendto_bad_args(void) {
  int a = socket();
  CHECK(a >= 0);
  CHECK(sendto(a, big, -1, MYIP, 4006) < 0);
  CHECK(sendto(a, big, MAXDG + 1, MYIP, 4006) < 0);     // > 1472: can phan manh -> tu choi
  CHECK(sendto(a, big, 4, MYIP, 0) < 0);
  CHECK(sendto(a, big, 4, MYIP, 70000) < 0);
  CHECK(sendto(a, big, 4, 0, 4006) < 0);                // ip 0.0.0.0
  CHECK(sendto(a, 0, 4, MYIP, 4006) < 0);               // buf NULL
  CHECK(sendto(a, BADPTR, 4, MYIP, 4006) < 0);          // copyin loi -> -1, khong leak trang
  CHECK(sendto(-1, big, 4, MYIP, 4006) < 0);
  close(a);
  return 0;
}

static int test_recvfrom_bad_args(void) {
  int a = socket();
  CHECK(a >= 0);
  CHECK(recvfrom(-1, rbuf, 8, 0, 0) < 0);
  CHECK(recvfrom(1, rbuf, 8, 0, 0) < 0);                // console, khong phai socket
  CHECK(recvfrom(a, 0, 8, 0, 0) < 0);
  CHECK(recvfrom(a, rbuf, -1, 0, 0) < 0);
  CHECK_EQ(bind(a, 4007), 0);
  CHECK_EQ(sendto(a, "abc", 3, MYIP, 4007), 3);
  CHECK(recvfrom(a, BADPTR, 8, 0, 0) < 0);              // copyout loi -> -1, khong panic
  close(a);
  return 0;
}

static int test_close_frees_queue(void) {
  struct netinfo s0, s1;
  CHECK_EQ(netinfo(&s0), 0);
  int a = socket();
  CHECK(a >= 0);
  CHECK_EQ(bind(a, 4011), 0);
  for (int i = 0; i < 5; i++)
    CHECK_EQ(sendto(a, "old", 3, MYIP, 4011), 3);
  CHECK_EQ(close(a), 0);                               // 5 trang trong hang doi phai duoc kfree
  CHECK_EQ(netinfo(&s1), 0);
  CHECK_EQ(s1.nsock, s0.nsock);
  int b = socket();
  CHECK(b >= 0);
  CHECK_EQ(bind(b, 4011), 0);
  CHECK_EQ(sendto(b, "new", 3, MYIP, 4011), 3);
  CHECK_EQ(recvfrom(b, rbuf, 8, 0, 0), 3);
  CHECK(memcmp(rbuf, "new", 3) == 0);                  // khong nhan lai goi cu
  close(b);
  return 0;
}

// Con chay server echo (giong user/udp_echo.c) tren loopback.
static int test_fork_udp_echo(void) {
  int ready = socket();
  CHECK(ready >= 0);
  CHECK_EQ(bind(ready, 4012), 0);
  int pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    int s = socket(), sport; uint32 sip; char b[64];
    if (s < 0 || bind(s, 4013) < 0) exit(1);
    sendto(s, "r", 1, MYIP, 4012);                     // bao cho cha: server da san sang
    for (int i = 0; i < 3; i++) {
      int n = recvfrom(s, b, sizeof(b), &sip, &sport);
      if (n < 0 || sendto(s, b, n, sip, sport) != n) exit(2);
    }
    exit(0);
  }
  CHECK_EQ(recvfrom(ready, rbuf, 8, 0, 0), 1);
  int c = socket(), port = 0;
  CHECK(c >= 0);
  for (int i = 0; i < 3; i++) {
    char msg[8] = "ping-0";
    msg[5] = '0' + i;
    CHECK_EQ(sendto(c, msg, 6, MYIP, 4013), 6);
    CHECK_EQ(recvfrom(c, rbuf, sizeof(rbuf), 0, &port), 6);
    CHECK(memcmp(rbuf, msg, 6) == 0);
    CHECK_EQ(port, 4013);
  }
  int st = -1;
  CHECK_EQ(wait(&st), pid);
  CHECK_EQ(st, 0);
  close(c); close(ready);
  return 0;
}

// =====================================================================================
// Tuan 5: ICMP/ping, tai + dong thoi tren day that, quan ly bo nho.
// Khong can sua kernel: dung syscall san co (ping, sendto, netinfo, sbrk).
// =====================================================================================
#define DISCARD     9                // cong UDP "discard" cua host: goi ra day roi bi bo
static int res[3];                   // ping(): res[0] RTT (us), res[1] ttl, res[2] so byte ICMP

// Gateway: 10.0.2.2 (slirp) hoac 192.168.100.1 (TAP, host phia tap0).
static uint32 gwip(void) { return (myip & 0xffffff00) | (myip == TAP_IP ? 1 : 2); }
// .90 - .99 cung subnet nhung khong ai tra loi ARP -> ARP miss, goi nam trong hang doi ARP
// roi bi huy khi het luot thu (~3-4 s). Moi test dung mot dia chi rieng.
#define UNANS(n)  ((myip & 0xffffff00) | (n))

// So trang vat ly con trong (giong countfree() cua usertests): sbrk tung trang toi khi het
// bo nho roi tra lai. Trang bang trang (page-table) tao ra o lan goi dau duoc giu lai, nen tu
// lan goi thu hai tro di, hai lan do lien tiep chenh nhau dung bang so trang kernel bi mat.
static int countfree(void) {
  int n = 0;
  char *sz0 = sbrk(0);
  while (sbrk(4096) != SBRK_ERROR)
    n++;
  sbrk(-(int)(sbrk(0) - sz0));
  return n;
}

// 0 neu khong mat trang so voi moc `before`. Do lai toi 3 lan: mot ngat dang giu tam
// 1 trang (vd. dang tra loi ARP) dung luc dem se lam ket qua thap hon 1 mot cach gia.
static int leaked_since(int before) {
  int now = 0;
  for (int i = 0; i < 3; i++) {
    now = countfree();
    if (now >= before)
      return 0;
    pause(10);
  }
  printf("  leak: %d trang (truoc %d, sau %d)\n", before - now, before, now);
  return before - now;
}

// ---------------- ICMP / ping ----------------

static int test_ping_gateway(void) {          // xv6 ping host, nhieu kich thuoc
  int sizes[] = { 0, 56, 1000, 1472 };
  for (int i = 0; i < 4; i++) {
    CHECK_EQ(ping(gwip(), i + 1, sizes[i], 30, res), 0);
    CHECK(res[0] >= 0 && res[0] < 1000000);    // RTT < 1 s
    CHECK(res[1] > 0);                          // ttl cua goi tra loi
    CHECK_EQ(res[2], 8 + sizes[i]);             // header ICMP + du lieu echo ve du
  }
  return 0;
}

static int test_ping_timeout(void) {          // khong ai tra loi -> -1 dung han, khong treo
  int t0 = uptime();
  CHECK_EQ(ping(UNANS(99), 1, 56, 10, res), -1);
  int dt = uptime() - t0;
  CHECK(dt >= 9 && dt < 30);
  return 0;
}

static int test_ping_bad_args(void) {
  CHECK_EQ(ping(gwip(), 1, -1, 10, res), -2);
  CHECK_EQ(ping(gwip(), 1, 1473, 10, res), -2);           // > 1472: can phan manh
  CHECK_EQ(ping(gwip(), 1, 56, 0, res), -2);
  CHECK_EQ(ping(gwip(), 1, 56, 601, res), -2);            // > 60 s
  CHECK_EQ(ping(gwip(), 1, 56, 30, (int *)BADPTR), -2);   // co tra loi nhung copyout loi
  CHECK_EQ(ping(gwip(), 2, 56, 30, res), 0);              // slot da duoc tra lai
  return 0;
}

// ---------------- tai + dong thoi tren day that (TX ring, tx_lock, ngat RX) ----------------

#define NBURST 24                    // > so descriptor TX (8): ring phai quay vong nhieu lan
static int test_tx_ring_wrap(void) {
  struct netinfo s0, s1;
  int a = socket();
  CHECK(a >= 0);
  CHECK_EQ(ping(gwip(), 1, 0, 30, res), 0);   // dam bao ARP gateway dang HIT: burst khong
                                              // bi xep hang ARP (hang doi chi 2 khung)
  CHECK_EQ(netinfo(&s0), 0);
  for (int i = 0; i < NBURST; i++)
    CHECK_EQ(sendto(a, big, 1000, gwip(), DISCARD), 1000);
  CHECK_EQ(netinfo(&s1), 0);
  CHECK_EQ(s1.udp_tx - s0.udp_tx, NBURST);
  CHECK_EQ(s1.tx_frames - s0.tx_frames, NBURST);
  CHECK_EQ(s1.tx_err - s0.tx_err, 0);
  close(a);
  CHECK_EQ(ping(gwip(), 2, 56, 30, res), 0);  // NIC va RX van song sau burst
  return 0;
}

#define NWSEND 3
#define PERWSEND 20
static int test_concurrent_wire_mixed(void) { // 3 tien trinh gui UDP + 1 tien trinh ping
  struct netinfo s0, s1;
  CHECK_EQ(ping(gwip(), 1, 0, 30, res), 0);
  CHECK_EQ(netinfo(&s0), 0);
  for (int i = 0; i <= NWSEND; i++) {
    int pid = fork();
    CHECK(pid >= 0);
    if (pid == 0) {
      if (i == NWSEND) {                      // con cuoi: ping trong luc cac con khac gui
        for (int k = 1; k <= 5; k++)
          if (ping(gwip(), k, 56, 30, res) != 0)
            exit(1);
        exit(0);
      }
      int s = socket();
      if (s < 0) exit(2);
      for (int k = 0; k < PERWSEND; k++)
        if (sendto(s, big, 512, gwip(), DISCARD) != 512)
          exit(3);
      exit(0);
    }
  }
  for (int i = 0; i <= NWSEND; i++) {
    int st = -1;
    CHECK(wait(&st) > 0);
    CHECK_EQ(st, 0);
  }
  CHECK_EQ(netinfo(&s1), 0);
  CHECK(s1.udp_tx - s0.udp_tx >= NWSEND * PERWSEND);
  CHECK((s1.tx_frames - s0.tx_frames) + (s1.tx_err - s0.tx_err) >= NWSEND * PERWSEND + 5);
  return 0;
}

// ---------------- quan ly bo nho (dem trang trong tu user space) ----------------

// Hoi quy cho loi leak da sua o NET-65: hang doi ARP day -> week4_ip_send tra < 0 ->
// sys_sendto phai kfree khung. Cac khung da xep hang thi ARP kfree khi het luot thu.
static int test_no_leak_arp_queue_full(void) {
  int free0 = countfree();
  int a = socket(), ok = 0, refused = 0;
  CHECK(a >= 0);
  for (int i = 0; i < 6; i++) {
    int r = sendto(a, big, 512, UNANS(97), DISCARD);
    if (r == 512) ok++;
    else refused++;
  }
  CHECK(ok >= 1 && refused >= 1);             // vai khung xep hang, phan con lai bi tu choi
  close(a);
  pause(60);                                  // ARP bo cuoc sau ~3-4 s va kfree hang doi
  CHECK_EQ(leaked_since(free0), 0);
  return 0;
}

// Cung 1 IP khong tra loi: ping 1 timeout (-1); cac ping sau co the gap hang doi ARP day
// (2 khung) -> sys_ping tra -2 va phai tu kfree khung. Ca hai nhanh deu khong duoc leak.
static int test_no_leak_ping_timeout(void) {
  int free0 = countfree(), full = 0;
  CHECK_EQ(ping(UNANS(96), 1, 512, 5, res), -1);
  for (int i = 2; i <= 4; i++) {
    int r = ping(UNANS(96), i, 512, 5, res);
    CHECK(r == -1 || r == -2);
    full += (r == -2);
  }
  CHECK(full >= 1);                           // nhanh "hang doi ARP day" da thuc su chay
  pause(60);
  CHECK_EQ(leaked_since(free0), 0);
  return 0;
}

// Moc do o dau main() truoc khi chay test dau tien; test nay luon dung cuoi bang.
static int free_start;
static int test_no_leak_suite(void) {
  if (free_start == 0)
    SKIP("chi chay khi chay ca bo test");
  pause(60);                                  // cho ARP huy cac khung con xep hang
  CHECK_EQ(leaked_since(free_start), 0);
  return 0;
}
#endif

#ifdef HAVE_SOCKET
// =====================================================================================
// Tuan 7: nc -u. stdin/stdout cua nc la pipe, socket cua test dong vai peer.
// =====================================================================================
static char *ipstr(uint32 ip, char *b) {     // b >= 16 byte
  char *p = b;
  for (int i = 3; i >= 0; i--) {
    int v = (ip >> (8 * i)) & 0xff, d = 100;
    if (v == 0) *p++ = '0';
    for (int lead = 1; d; d /= 10) {
      if (v / d || !lead) { *p++ = '0' + v / d; lead = 0; }
      v %= d;
    }
    if (i) *p++ = '.';
  }
  *p = 0;
  return b;
}

static int test_nc_loopback(void) {
  int in[2], out[2], s, pid, port = 0, n, got = 0, st = -1;
  char ip[16];
  char *argv[] = { "nc", "-u", ipstr(MYIP, ip), "4500", 0 };

  s = socket();
  CHECK(s >= 0);
  CHECK_EQ(bind(s, 4500), 0);                // bind truoc khi nc gui
  CHECK_EQ(pipe(in), 0);
  CHECK_EQ(pipe(out), 0);
  pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(0); dup(in[0]);                    // stdin  <- in
    close(1); dup(out[1]);                   // stdout -> out
    close(in[0]); close(in[1]); close(out[0]); close(out[1]); close(s);
    exec("nc", argv);
    exit(99);
  }
  close(in[0]); close(out[1]);

  // stdin -> datagram
  CHECK_EQ(write(in[1], "hello\n", 6), 6);
  memset(rbuf, 0, 16);
  CHECK_EQ(recvfrom(s, rbuf, sizeof(rbuf), 0, &port), 6);
  CHECK(memcmp(rbuf, "hello\n", 6) == 0);
  CHECK(port > 0);

  // datagram -> stdout (con cua nc dung socket ke thua)
  CHECK_EQ(sendto(s, "world\n", 6, MYIP, port), 6);
  memset(rbuf, 0, 16);
  while (got < 6 && (n = read(out[0], rbuf + got, 6 - got)) > 0)
    got += n;
  CHECK_EQ(got, 6);
  CHECK(memcmp(rbuf, "world\n", 6) == 0);

  // EOF tren stdin -> nc kill con, wait, thoat 0
  close(in[1]);
  CHECK_EQ(wait(&st), pid);
  CHECK_EQ(st, 0);
  CHECK_EQ(read(out[0], rbuf, 1), 0);        // khong con ai giu dau ghi stdout
  close(out[0]); close(s);
  return 0;
}
#endif

static struct test tests[] = {
  { "e1000_init",      test_e1000_init },
  { "arp_request_tx",  test_arp_request_tx },

  #ifdef HAVE_SOCKET
    { "socket_open_close",     test_socket_open_close },
    { "bind_ok",               test_bind_ok },
    { "bind_bad_fd",           test_bind_bad_fd },
    { "close_frees_port",      test_close_frees_port },
    { "netinfo_basic",         test_netinfo_basic },
    { "loopback_send_recv",    test_loopback_send_recv },
    { "zero_and_max_dgram",    test_zero_and_max_dgram },
    { "sendto_bad_args",       test_sendto_bad_args },
    { "recvfrom_bad_args",     test_recvfrom_bad_args },
    { "close_frees_queue",     test_close_frees_queue },
    { "fork_udp_echo",         test_fork_udp_echo },
    { "nc_loopback",           test_nc_loopback },
    { "ping_gateway",          test_ping_gateway },
    { "ping_timeout",          test_ping_timeout },
    { "ping_bad_args",         test_ping_bad_args },
    { "tx_ring_wrap",         test_tx_ring_wrap },
    { "concurrent_wire_mixed", test_concurrent_wire_mixed },
    { "no_leak_arp_queue_full", test_no_leak_arp_queue_full },
    { "no_leak_ping_timeout",  test_no_leak_ping_timeout },
    { "no_leak_suite",         test_no_leak_suite },     // luon de cuoi
  #endif

};

static void run(struct test *t) {
  int r = t->fn();
  if (r == 0) {
    printf("PASS: %s\n", t->name);
    npass++;
  } else if (r == 1) { 
    printf("SKIP: %s\n", t->name); 
    nskip++; 
  } else { 
    printf("FAIL: %s\n", t->name); 
    nfail++; 
  }
}

// nettests        : chay ca bo test
// nettests <ten>  : chi chay 1 test
int main(int argc, char *argv[]) {
  int n = sizeof(tests) / sizeof(tests[0]);
#ifdef HAVE_SOCKET
  struct netinfo st;
  if (netinfo(&st) == 0)
    myip = st.ip;
#endif
  if (argc > 1) {
    int found = 0;
    for (int i = 0; i < n; i++) if (strcmp(tests[i].name, argv[1]) == 0) {
      run(&tests[i]);
      found = 1;
    }
    if (!found) {
      printf("FAIL: test not found '%s'\n", argv[1]);
      nfail++;
    }
  } else {
#ifdef HAVE_SOCKET
    free_start = countfree();                 // moc cho no_leak_suite (cuoi bang)
#endif
    for (int i = 0; i < n; i++) run(&tests[i]);
  }
  printf("NETTESTS: %d passed, %d failed, %d skipped\n", npass, nfail, nskip);
  printf("NETTESTS DONE\n");
  exit(nfail ? 1 : 0);
}
