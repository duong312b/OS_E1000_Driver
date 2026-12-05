#include "dns.h"

#define MAX_ANSWERS 32
#define MAX_HOPS    16
#define MAX_NAMELEN 255

static int
rd16(const unsigned char *b, int p)
{
  return (b[p] << 8) | b[p + 1];
}

int
dns_build_query(unsigned char *buf, int buflen, unsigned short id, const char *name)
{
  int n, i, start, l, pos, need;

  if (buf == 0 || name == 0)
    return -1;
  n = 0;
  while (name[n])
    n++;
  if (n > 0 && name[n - 1] == '.')
    n--;                                  // one trailing dot = root
  if (n == 0 || n > 253)
    return -1;
  need = DNS_HDR_LEN + (n + 2) + 4;       // header + QNAME + QTYPE/QCLASS
  if (buflen < need)
    return -1;

  for (i = 0; i < DNS_HDR_LEN; i++)
    buf[i] = 0;
  buf[0] = id >> 8;
  buf[1] = id & 0xff;
  buf[2] = 0x01;                          // flags 0x0100: RD
  buf[5] = 1;                             // QDCOUNT = 1

  pos = DNS_HDR_LEN;
  i = 0;
  while (i < n) {
    start = i;
    while (i < n && name[i] != '.')
      i++;
    l = i - start;
    if (l == 0 || l > 63)
      return -1;
    buf[pos++] = l;
    while (start < i)
      buf[pos++] = (unsigned char)name[start++];
    if (i < n) {
      i++;                                // skip '.'
      if (i == n)
        return -1;                        // name ended with ".." (empty last label)
    }
  }
  buf[pos++] = 0;
  buf[pos++] = 0; buf[pos++] = 1;         // QTYPE  = A
  buf[pos++] = 0; buf[pos++] = 1;         // QCLASS = IN
  return pos;
}

// Walks a (possibly compressed) name that starts at `start`. Sets *end to the offset just
// after the name AS IT APPEARS AT `start` (a pointer ends the in-place part: 2 bytes).
// Every byte read is bounds-checked. Compression pointers must point strictly backwards and
// at most MAX_HOPS are followed, so loops cannot hang.
static int
name_walk(const unsigned char *b, int len, int start, int *end)
{
  int pos = start, hops = 0, total = 0, c, target;

  *end = -1;
  for (;;) {
    if (pos < 0 || pos >= len)
      return DNS_E_SHORT;
    c = b[pos];
    if (c == 0) {
      if (*end < 0)
        *end = pos + 1;
      return DNS_OK;
    }
    if ((c & 0xC0) == 0xC0) {
      if (pos + 2 > len)
        return DNS_E_SHORT;
      target = ((c & 0x3F) << 8) | b[pos + 1];
      if (*end < 0)
        *end = pos + 2;
      if (target >= pos || ++hops > MAX_HOPS)
        return DNS_E_FORMAT;              // forward / self pointer, or a loop
      pos = target;
      continue;
    }
    if (c & 0xC0)
      return DNS_E_FORMAT;                // 01xxxxxx / 10xxxxxx: reserved
    if (pos + 1 + c > len)
      return DNS_E_SHORT;
    total += c + 1;
    if (total > MAX_NAMELEN)
      return DNS_E_FORMAT;
    pos += 1 + c;
  }
}

int
dns_parse_reply(const unsigned char *buf, int len, unsigned short id, unsigned int *ip)
{
  int flags, rcode, qd, an, pos, i, r, type, cls, rdlen;

  if (buf == 0 || ip == 0 || len < DNS_HDR_LEN)
    return DNS_E_SHORT;
  if (rd16(buf, 0) != id)
    return DNS_E_ID;
  flags = rd16(buf, 2);
  if (!(flags & 0x8000))
    return DNS_E_ID;                      // QR = 0: a query, not a reply
  if (((flags >> 11) & 0xF) != 0)
    return DNS_E_FORMAT;                  // opcode != QUERY
  rcode = flags & 0xF;
  if (rcode == 3)
    return DNS_E_NXDOMAIN;
  if (rcode != 0)
    return DNS_E_SERVER;

  qd = rd16(buf, 4);
  an = rd16(buf, 6);
  if (qd != 1)
    return DNS_E_FORMAT;
  if (an > MAX_ANSWERS)
    an = MAX_ANSWERS;

  r = name_walk(buf, len, DNS_HDR_LEN, &pos);   // skip question name
  if (r != DNS_OK)
    return r;
  if (pos + 4 > len)
    return DNS_E_SHORT;
  pos += 4;                                     // QTYPE + QCLASS

  for (i = 0; i < an; i++) {
    r = name_walk(buf, len, pos, &pos);
    if (r != DNS_OK)
      return r;
    if (pos + 10 > len)
      return DNS_E_SHORT;
    type = rd16(buf, pos);
    cls = rd16(buf, pos + 2);
    rdlen = rd16(buf, pos + 8);
    pos += 10;
    if (rdlen > len - pos)
      return DNS_E_SHORT;
    if (type == 1 && cls == 1 && rdlen == 4) {
      *ip = ((unsigned int)buf[pos] << 24) | ((unsigned int)buf[pos + 1] << 16) |
            ((unsigned int)buf[pos + 2] << 8) | (unsigned int)buf[pos + 3];
      return DNS_OK;
    }
    pos += rdlen;                               // CNAME etc.: skip
  }
  return DNS_E_NOANSWER;
}
