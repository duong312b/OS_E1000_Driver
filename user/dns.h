// DNS client: pure functions (no syscalls, no libc), unit-tested on the host.
// Self-contained on purpose: only builtin C types, so it compiles both in the xv6
// user build and in tests/host without types.h.
#ifndef DNS_H
#define DNS_H

#define DNS_OK            0
#define DNS_E_SHORT      -1   // truncated packet / read past the end
#define DNS_E_ID         -2   // ID mismatch or QR != 1 (not our reply)
#define DNS_E_NXDOMAIN   -3
#define DNS_E_SERVER     -4   // RCODE other than 0 and 3
#define DNS_E_FORMAT     -5   // bad label, bad/looping compression pointer, bad header
#define DNS_E_NOANSWER   -6   // no usable A record

#define DNS_HDR_LEN      12
#define DNS_MAX_MSG      512  // classic UDP limit (no EDNS)

// Builds a standard query (RD=1, QDCOUNT=1, QTYPE=A, QCLASS=IN) into buf.
// Returns the packet length, or -1 (empty name, empty label, label > 63, name > 253,
// buffer too small). One trailing dot is accepted ("google.com.").
int dns_build_query(unsigned char *buf, int buflen, unsigned short id, const char *name);

// Parses a reply. On DNS_OK, *ip holds the FIRST A record, host byte order
// (same convention as MAKE_IP_ADDR). Never reads outside buf[0..len).
int dns_parse_reply(const unsigned char *buf, int len, unsigned short id, unsigned int *ip);

#endif
