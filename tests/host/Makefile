CC ?= gcc
CFLAGS = -Wall -Wextra -Werror -O1 -I../../kernel -I.
TESTS = test_net_headers week3_arp_test week3_arp_ownership_test week4_ip_test week4_udp_test test_dns

test: $(TESTS)
	@for t in $(TESTS); do echo "== $$t =="; ./$$t || exit 1; done

vectors.h: gen_vectors.py
	python3 gen_vectors.py > /dev/null

test_net_headers: test_net_headers.c ../../kernel/net.c ../../kernel/net.h vectors.h
	$(CC) $(CFLAGS) -o $@ test_net_headers.c ../../kernel/net.c

week3_arp_test: week3_arp_test.c ../../kernel/net.c ../../kernel/week3_arp.c ../../kernel/net.h vectors.h
	$(CC) $(CFLAGS) -o $@ week3_arp_test.c ../../kernel/net.c ../../kernel/week3_arp.c

week3_arp_ownership_test: week3_arp_ownership_test.c ../../kernel/net.c ../../kernel/week3_arp.c ../../kernel/net.h
	$(CC) $(CFLAGS) -o $@ week3_arp_ownership_test.c ../../kernel/net.c ../../kernel/week3_arp.c

week4_ip_test: week4_ip_test.c ../../kernel/net.c ../../kernel/week4_ip.c ../../kernel/net.h ../../kernel/week4_ip.h vectors.h
	$(CC) $(CFLAGS) -o $@ week4_ip_test.c ../../kernel/net.c ../../kernel/week4_ip.c

week4_udp_test: week4_udp_test.c ../../kernel/net.c ../../kernel/udp.c ../../kernel/week4_ip.c ../../kernel/net.h ../../kernel/week4_ip.h
	$(CC) $(CFLAGS) -o $@ week4_udp_test.c ../../kernel/net.c ../../kernel/udp.c ../../kernel/week4_ip.c

# --- week 5 additions: nothing above this line was changed ---------------------------
# Same unit tests under AddressSanitizer + UBSan (catches out-of-bounds reads in the parsers).
week4_ip_asan: week4_ip_test.c ../../kernel/net.c ../../kernel/week4_ip.c ../../kernel/net.h ../../kernel/week4_ip.h
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ week4_ip_test.c ../../kernel/net.c ../../kernel/week4_ip.c
	./$@

# Week 6: ARP cache tests under AddressSanitizer + UBSan (leak / double free / out-of-bounds)
week3_arp_asan: week3_arp_test.c week3_arp_ownership_test.c ../../kernel/net.c ../../kernel/week3_arp.c ../../kernel/net.h vectors.h
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover=all -o $@ week3_arp_test.c ../../kernel/net.c ../../kernel/week3_arp.c
	$(CC) $(CFLAGS) -g -fsanitize=address,undefined -fno-sanitize-recover=all -o week3_arp_ownership_asan week3_arp_ownership_test.c ../../kernel/net.c ../../kernel/week3_arp.c
	./$@ | tail -1 && ./week3_arp_ownership_asan
test_dns: test_dns.c ../../user/dns.c ../../user/dns.h
	$(CC) -Wall -Werror -g -fsanitize=address,undefined -I../../user -o $@ test_dns.c ../../user/dns.c

# Live ARP tests on tap0 (root, xv6 running with NET=tap). tap-arp-retry: then type in xv6: ping 192.168.100.77 1 56 40
tap-arp:
	sudo python3 tap_arp_check.py $(LIVE_ARGS)
tap-arp-retry:
	sudo python3 tap_arp_check.py --retry $(LIVE_ARGS)

# Live ICMP/IPv4 tests against xv6 on tap0 (needs root, xv6 already running with NET=tap).
tap-icmp:
	sudo python3 tap_icmp_errors.py $(LIVE_ARGS)

# One command: host ping + malformed-packet tests + capture audit (xv6 running with NET=tap).
tap-check:
	bash tap_ping_check.sh

# Audit a capture (default: the packets.pcap QEMU writes in the repo root): make pcap-check [PCAP=file]
PCAP ?= ../../packets.pcap
pcap-check:
	python3 pcap_icmp_check.py $(PCAP)

# OPTIONAL stress tests (flood + tai keo dai), KHONG nam trong `make test` / run_all.sh.
# Can xv6 dang chay (make qemu, slirp) va trong xv6: udp_echo 2000 0 -q &
#   make -C tests/host stress [FWDPORT=26000] [FLOOD_N=2000] [SUSTAIN_SECS=10]
FWDPORT ?= 26000
stress:
	FWDPORT=$(FWDPORT) python3 stress_udp_flood.py
	FWDPORT=$(FWDPORT) python3 stress_udp_sustained.py

clean:
	rm -f $(TESTS) week4_ip_asan week3_arp_asan week3_arp_ownership_asan
.PHONY: test clean week4_ip_asan week3_arp_asan tap-icmp tap-arp tap-arp-retry tap-check pcap-check stress
