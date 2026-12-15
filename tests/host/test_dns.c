// Unit test for the DNS pure layer (week 7, Huy).
//   gcc -Wall -Werror -g -fsanitize=address,undefined -Iuser -o /tmp/test_dns tests/host/test_dns.c user/dns.c
// Replies are hand-assembled per RFC 1035. To add a real capture:
//   dig @8.8.8.8 +noedns example.com ; tcpdump -i any -X udp port 53   -> paste bytes into R_REAL.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dns.h"

static int nfail, ntotal;
#define CHECK(name, cond) do { ntotal++; \
  if (cond) printf("PASS  %s\n", name); \
  else { printf("FAIL  %s  (line %d)\n", name, __LINE__); nfail++; } } while (0)

#define IPV(a,b,c,d) (((unsigned)(a)<<24)|((unsigned)(b)<<16)|((unsigned)(c)<<8)|(unsigned)(d))
#define HDR(id_hi,id_lo,f_hi,f_lo,qd,an) id_hi,id_lo,f_hi,f_lo,0,qd,0,an,0,0,0,0
#define Q_GOOGLE 6,'g','o','o','g','l','e',3,'c','o','m',0, 0,1, 0,1

// google.com A, answer name compressed (C0 0C), RA set.
static const unsigned char R_GOOGLE[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  0xC0,0x0C, 0,1, 0,1, 0,0,1,0x2C, 0,4, 142,250,66,14 };

// CNAME first (rdata = "edge" + pointer), then the A record.
static const unsigned char R_CNAME[] = { HDR(0x12,0x34,0x81,0x80,1,2), Q_GOOGLE,
  0xC0,0x0C, 0,5, 0,1, 0,0,0,60, 0,7, 4,'e','d','g','e',0xC0,0x0C,
  0xC0,0x0C, 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };

// Same as R_GOOGLE but the answer name is spelled out, not compressed.
static const unsigned char R_PLAIN[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  6,'g','o','o','g','l','e',3,'c','o','m',0, 0,1, 0,1, 0,0,0,5, 0,4, 8,8,4,4 };

static const unsigned char R_NX[] = { HDR(0x12,0x34,0x81,0x83,1,0), Q_GOOGLE };
static const unsigned char R_SERVFAIL[] = { HDR(0x12,0x34,0x81,0x82,1,0), Q_GOOGLE };
static const unsigned char R_NOANS[] = { HDR(0x12,0x34,0x81,0x80,1,0), Q_GOOGLE };
static const unsigned char R_AAAA[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,   // TYPE 28, rdlen 16
  0xC0,0x0C, 0,28, 0,1, 0,0,0,60, 0,16, 0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,1 };
static const unsigned char R_RDLEN_BIG[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  0xC0,0x0C, 0,1, 0,1, 0,0,0,60, 0,200, 1,2,3,4 };
static const unsigned char R_PTR_OUT[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,   // pointer to 0x3FFF
  0xFF,0xFF, 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };
static const unsigned char R_PTR_FWD[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,   // forward pointer
  0xC0,0x28, 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };
// Answer name at offset 29: pointer to ITSELF.
static const unsigned char R_PTR_SELF[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  0xC0,29, 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };
// Answer name at 29: label "a" then pointer back to 29 -> loop through a label.
static const unsigned char R_PTR_LOOP[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  1,'a',0xC0,29, 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };
static const unsigned char R_BADLABEL[] = { HDR(0x12,0x34,0x81,0x80,1,1), Q_GOOGLE,
  0x41,'x', 0,1, 0,1, 0,0,0,60, 0,4, 1,2,3,4 };   // 01xxxxxx label type

static unsigned char *
dupn(const unsigned char *p, int n)   // exact-size heap copy: ASan flags any over-read
{
  unsigned char *q = malloc(n ? n : 1);
  memcpy(q, p, n);
  return q;
}

static int
parse(const unsigned char *p, int n, unsigned *ip)
{
  unsigned char *c = dupn(p, n);
  int r = dns_parse_reply(c, n, 0x1234, ip);
  free(c);
  return r;
}
#define PARSE(arr, ip) parse(arr, (int)sizeof(arr), ip)

static unsigned long long rs = 88172645463325252ULL;
static unsigned rnd(void) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (unsigned)(rs >> 11); }

static int
build_len(const char *name)
{
  unsigned char b[600];
  return dns_build_query(b, sizeof b, 0xBEEF, name);
}

int main(void)
{
  unsigned ip;
  int i, n;

  // ---------------- dns_build_query ----------------
  { static const unsigned char want[] = { 0xAB,0xCD, 0x01,0x00, 0,1, 0,0, 0,0, 0,0,
      3,'w','w','w',6,'g','o','o','g','l','e',3,'c','o','m',0, 0,1, 0,1 };
    unsigned char b[64];
    n = dns_build_query(b, sizeof b, 0xABCD, "www.google.com");
    CHECK("build: www.google.com -> do dai 32", n == (int)sizeof want);
    CHECK("build: www.google.com -> dung tung byte (ID, RD, QDCOUNT, labels, QTYPE/QCLASS)",
          n == (int)sizeof want && memcmp(b, want, sizeof want) == 0);
    n = dns_build_query(b, sizeof b, 0xABCD, "www.google.com.");
    CHECK("build: dau cham cuoi duoc chap nhan, ket qua giong het", n == (int)sizeof want && memcmp(b, want, sizeof want) == 0); }

  CHECK("build: ten rong -> -1", build_len("") == -1);
  CHECK("build: \".\" -> -1", build_len(".") == -1);
  CHECK("build: \"a..b\" (label rong) -> -1", build_len("a..b") == -1);
  CHECK("build: \"a..\" -> -1", build_len("a..") == -1);
  CHECK("build: \".a\" -> -1", build_len(".a") == -1);
  CHECK("build: NULL buf / NULL name -> -1", dns_build_query(0, 64, 1, "a") == -1 && ({ unsigned char b[64]; dns_build_query(b, 64, 1, 0); }) == -1);
  { char nm[300]; memset(nm, 'a', 63); nm[63] = 0;
    CHECK("build: label 63 ky tu OK", build_len(nm) > 0);
    memset(nm, 'a', 64); nm[64] = 0;
    CHECK("build: label 64 ky tu -> -1", build_len(nm) == -1);
    memset(nm, 0, sizeof nm);                  // 63.63.63.61 = 253 chars
    memset(nm, 'a', 63); nm[63] = '.'; memset(nm + 64, 'b', 63); nm[127] = '.';
    memset(nm + 128, 'c', 63); nm[191] = '.'; memset(nm + 192, 'd', 61);
    CHECK("build: ten dung 253 ky tu OK", strlen(nm) == 253 && build_len(nm) > 0);
    nm[253] = 'd';
    CHECK("build: ten 254 ky tu -> -1", strlen(nm) == 254 && build_len(nm) == -1); }
  { unsigned char b[64]; int need = 32;
    memset(b, 0xEE, sizeof b);
    n = dns_build_query(b, need, 1, "www.google.com");
    CHECK("build: buffer vua du -> OK, khong ghi qua canary", n == need && b[need] == 0xEE && b[need + 1] == 0xEE);
    memset(b, 0xEE, sizeof b);
    n = dns_build_query(b, need - 1, 1, "www.google.com");
    CHECK("build: thieu 1 byte -> -1, khong ghi tran", n == -1 && b[need - 1] == 0xEE && b[need] == 0xEE);
    memset(b, 0xEE, sizeof b);
    n = dns_build_query(b, 20, 1, "a..b.com");
    CHECK("build: ten loi giua chung -> -1, khong ghi tran", n == -1 && b[32] == 0xEE); }

  // ---------------- dns_parse_reply: dung ----------------
  ip = 0;
  CHECK("parse: google.com (ten nen C0 0C) -> OK, 142.250.66.14", PARSE(R_GOOGLE, &ip) == DNS_OK && ip == IPV(142,250,66,14));
  ip = 0;
  CHECK("parse: CNAME roi moi toi A -> OK, 1.2.3.4", PARSE(R_CNAME, &ip) == DNS_OK && ip == IPV(1,2,3,4));
  ip = 0;
  CHECK("parse: ten khong nen -> OK, 8.8.4.4", PARSE(R_PLAIN, &ip) == DNS_OK && ip == IPV(8,8,4,4));
  { unsigned char b[64]; unsigned char q[64]; int ql;
    ql = dns_build_query(q, sizeof q, 0x1234, "google.com");
    memcpy(b, q, ql);                          // reply = echo of query + answer
    b[2] = 0x81; b[3] = 0x80; b[7] = 1;
    b[ql++] = 0xC0; b[ql++] = 0x0C; b[ql++] = 0; b[ql++] = 1; b[ql++] = 0; b[ql++] = 1;
    b[ql++] = 0; b[ql++] = 0; b[ql++] = 0; b[ql++] = 9; b[ql++] = 0; b[ql++] = 4;
    b[ql++] = 9; b[ql++] = 9; b[ql++] = 9; b[ql++] = 9;
    ip = 0;
    CHECK("parse: reply ghep tu dns_build_query (round trip) -> OK", parse(b, ql, &ip) == DNS_OK && ip == IPV(9,9,9,9)); }

  // ---------------- dns_parse_reply: loi ----------------
  CHECK("parse: NXDOMAIN (RCODE 3)", PARSE(R_NX, &ip) == DNS_E_NXDOMAIN);
  CHECK("parse: SERVFAIL (RCODE 2)", PARSE(R_SERVFAIL, &ip) == DNS_E_SERVER);
  CHECK("parse: NOERROR nhung 0 answer -> NOANSWER", PARSE(R_NOANS, &ip) == DNS_E_NOANSWER);
  CHECK("parse: chi co AAAA (rdlen 16) -> NOANSWER", PARSE(R_AAAA, &ip) == DNS_E_NOANSWER);
  CHECK("parse: RDLENGTH vuot qua goi -> SHORT", PARSE(R_RDLEN_BIG, &ip) == DNS_E_SHORT);
  { unsigned char b[sizeof R_GOOGLE];
    memcpy(b, R_GOOGLE, sizeof b); b[0] = 0x99;
    CHECK("parse: ID sai -> E_ID", parse(b, sizeof b, &ip) == DNS_E_ID);
    memcpy(b, R_GOOGLE, sizeof b); b[2] &= 0x7F;
    CHECK("parse: QR = 0 -> E_ID", parse(b, sizeof b, &ip) == DNS_E_ID);
    memcpy(b, R_GOOGLE, sizeof b); b[2] |= 0x08;
    CHECK("parse: opcode != 0 -> FORMAT", parse(b, sizeof b, &ip) == DNS_E_FORMAT);
    memcpy(b, R_GOOGLE, sizeof b); b[5] = 0;
    CHECK("parse: QDCOUNT = 0 -> FORMAT", parse(b, sizeof b, &ip) == DNS_E_FORMAT);
    memcpy(b, R_GOOGLE, sizeof b); b[5] = 2;
    CHECK("parse: QDCOUNT = 2 -> khong crash, khong OK", parse(b, sizeof b, &ip) != DNS_OK); }
  CHECK("parse: do dai 0 / 11 -> SHORT", parse(R_GOOGLE, 0, &ip) == DNS_E_SHORT && parse(R_GOOGLE, 11, &ip) == DNS_E_SHORT);
  CHECK("parse: buf NULL / ip NULL -> SHORT", dns_parse_reply(0, 50, 1, &ip) == DNS_E_SHORT && dns_parse_reply(R_GOOGLE, 50, 1, 0) == DNS_E_SHORT);
  CHECK("parse: con tro nen tro ra ngoai goi -> FORMAT", PARSE(R_PTR_OUT, &ip) == DNS_E_FORMAT);
  CHECK("parse: con tro nen tro ve phia sau (forward) -> FORMAT", PARSE(R_PTR_FWD, &ip) == DNS_E_FORMAT);
  CHECK("parse: con tro tu tro vao chinh no -> FORMAT, khong treo", PARSE(R_PTR_SELF, &ip) == DNS_E_FORMAT);
  CHECK("parse: vong lap label + con tro -> FORMAT, khong treo", PARSE(R_PTR_LOOP, &ip) == DNS_E_FORMAT);
  CHECK("parse: label type 01xxxxxx -> FORMAT", PARSE(R_BADLABEL, &ip) == DNS_E_FORMAT);

  // ---------------- cat cut o moi do dai ----------------
  { const unsigned char *set[] = { R_GOOGLE, R_CNAME, R_PLAIN, R_AAAA, R_PTR_LOOP };
    int sz[] = { sizeof R_GOOGLE, sizeof R_CNAME, sizeof R_PLAIN, sizeof R_AAAA, sizeof R_PTR_LOOP };
    int s, bad = 0, ok_early = 0;
    for (s = 0; s < 5; s++)
      for (i = 0; i < sz[s]; i++) {            // moi do dai 0..n-1: ASan bat doc tran
        int r = parse(set[s], i, &ip);
        if (r == DNS_OK)
          ok_early++;                          // chi duoc OK neu A record da du byte
        if (r > 0)
          bad++;
      }
    CHECK("cat cut moi do dai 0..n-1 cua 5 goi: khong crash, ma tra ve hop le", bad == 0);
    CHECK("cat cut: goi thieu 1 byte cuoi RDATA khong bao OK", parse(R_GOOGLE, sizeof R_GOOGLE - 1, &ip) == DNS_E_SHORT);
    CHECK("cat cut: khong goi nao ngoai ban day du tra OK qua som", ok_early == 0); }

  // ---------------- fuzz nhe ----------------
  { const unsigned char *set[] = { R_GOOGLE, R_CNAME, R_PLAIN, R_NX };
    int sz[] = { sizeof R_GOOGLE, sizeof R_CNAME, sizeof R_PLAIN, sizeof R_NX };
    int it, k, bad = 0;
    for (it = 0; it < 50000; it++) {
      int s = rnd() % 4, len = sz[s];
      unsigned char *c = dupn(set[s], len);
      int flips = 1 + rnd() % 3, r;
      for (k = 0; k < flips; k++)
        c[rnd() % len] = (unsigned char)rnd();
      if (rnd() % 4 == 0)
        len = rnd() % (len + 1);               // + cat ngau nhien
      unsigned char *e = dupn(c, len);         // exact-size de ASan canh bien
      r = dns_parse_reply(e, len, 0x1234, &ip);
      if (r > 0 || r < DNS_E_NOANSWER)
        bad++;
      free(e); free(c);
    }
    CHECK("fuzz: 50000 goi dot bien ngau nhien, khong crash va ma tra ve luon hop le", bad == 0); }

  printf("\n== %d/%d PASS, %d FAIL ==\n", ntotal - nfail, ntotal, nfail);
  return nfail ? 1 : 0;
}
