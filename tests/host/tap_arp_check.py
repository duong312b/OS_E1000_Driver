#!/usr/bin/env python3
import argparse, os, select, socket, struct, sys, time

ETH_P_ALL = 0x0003
QUIET_S = 0.7
REPLY_S = 1.5
cfg = argparse.Namespace()
sock = None
host_mac = b""
xv6_mac = b""


def ip2b(a):
    return socket.inet_aton(a)


def eth(dst, src, etype, payload, pad=True):
    f = dst + src + struct.pack("!H", etype) + payload
    if pad and len(f) < 60:
        f += b"\0" * (60 - len(f))
    return f


def arp(op, sha, sip, tha, tip, hrd=1, pro=0x0800, hln=6, pln=4):
    return struct.pack("!HHBBH6s4s6s4s", hrd, pro, hln, pln, op, sha, ip2b(sip), tha, ip2b(tip))


def request(sha, sip, tip, dst=b"\xff" * 6, **kw):
    return eth(dst, sha, 0x0806, arp(1, sha, sip, b"\0" * 6, tip, **kw))


def drain():
    while select.select([sock], [], [], 0)[0]:
        sock.recv(4096)


def sniff(pred, timeout):
    end = time.time() + timeout
    while True:
        left = end - time.time()
        if left <= 0 or not select.select([sock], [], [], left)[0]:
            return None
        f = sock.recv(4096)
        if len(f) >= 14 and (not xv6_mac or f[6:12] == xv6_mac) and pred(f):   # MAC unknown yet: no filter
            return f


def is_arp_reply_to(mac):
    return lambda f: f[12:14] == b"\x08\x06" and len(f) >= 42 and f[20:22] == b"\x00\x02" and f[32:38] == mac


def silent(frame, mac):
    drain()
    sock.send(frame)
    return sniff(is_arp_reply_to(mac), QUIET_S) is None


def expect_reply(frame, mac):
    drain()
    sock.send(frame)
    return sniff(is_arp_reply_to(mac), REPLY_S)


def frames():
    """(name, verdict, frame) for mode 1; verdict = 'reply' or 'silent'."""
    me, x = host_mac, cfg.xv6_ip
    other = b"\x02\x00\x00\x00\x00\x09"
    return [
        ("req_for_xv6", "reply", request(me, cfg.host_ip, x)),
        ("req_for_xv6_unicast", "reply", request(me, cfg.host_ip, x, dst=xv6_mac)),
        ("probe_sip0", "reply", request(me, "0.0.0.0", x)),
        ("req_other_ip", "silent", request(me, cfg.host_ip, "192.168.100.99")),
        ("sha_broadcast", "silent", request(b"\xff" * 6, cfg.host_ip, x)),
        ("sha_multicast", "silent", request(b"\x01\x00\x5e\x00\x00\xfb", cfg.host_ip, x)),
        ("sha_zero", "silent", request(b"\0" * 6, cfg.host_ip, x)),
        ("sip_is_xv6", "silent", request(me, x, x)),
        ("hrd_6", "silent", request(me, cfg.host_ip, x, hrd=6)),
        ("pro_ipv6", "silent", request(me, cfg.host_ip, x, pro=0x86DD)),
        ("hln_8", "silent", request(me, cfg.host_ip, x, hln=8)),
        ("pln_16", "silent", request(me, cfg.host_ip, x, pln=16)),
        ("op_3", "silent", eth(b"\xff" * 6, me, 0x0806, arp(3, me, cfg.host_ip, b"\0" * 6, x))),
        ("short_41", "silent", request(me, cfg.host_ip, x)[:0] or (b"\xff" * 6 + me + b"\x08\x06" + arp(1, me, cfg.host_ip, b"\0" * 6, x)[:27])),
        ("wrong_l2_dst", "silent", request(me, cfg.host_ip, x, dst=other)),
    ]


def dump_frames():
    global host_mac, xv6_mac
    host_mac, xv6_mac = b"\xaa" * 6, b"\x52\x54\x00\x12\x34\x56"
    cfg.xv6_ip = cfg.xv6_ip or "192.168.100.2"
    for n, v, f in frames():
        print(n, v, f.hex())


def check_reply(f, mac, ip_to):
    if f[0:6] != mac or f[6:12] != xv6_mac:
        return "L2 addresses wrong"
    hrd, pro, hln, pln, op = struct.unpack("!HHBBH", f[14:22])
    if (hrd, pro, hln, pln, op) != (1, 0x0800, 6, 4, 2):
        return "ARP header fields wrong"
    if f[22:28] != xv6_mac or f[28:32] != ip2b(cfg.xv6_ip):
        return "sender MAC/IP of the reply is not xv6"
    if f[32:38] != mac or f[38:42] != ip2b(ip_to):
        return "target MAC/IP of the reply wrong"
    return None


def arp_resolve():
    """Ask who has xv6_ip and learn xv6's MAC from the reply (no source-MAC filter: it is not known yet)."""
    global xv6_mac
    for _ in range(5):
        drain()
        sock.send(request(host_mac, cfg.host_ip, cfg.xv6_ip))
        end = time.time() + 1.0
        while time.time() < end:
            if not select.select([sock], [], [], max(0, end - time.time()))[0]:
                break
            f = sock.recv(4096)
            if len(f) >= 42 and f[12:14] == b"\x08\x06" and f[20:22] == b"\x00\x02" \
                    and f[28:32] == ip2b(cfg.xv6_ip) and f[32:38] == host_mac:
                xv6_mac = f[22:28]
                return True
    return False


def ping_alive():
    """One ICMP echo through the kernel path; True if xv6 answered."""
    def cksum(b):
        s = sum(struct.unpack("!%dH" % (len(b) // 2), b + (b"\0" if len(b) & 1 else b"")))
        while s >> 16:
            s = (s & 0xFFFF) + (s >> 16)
        return (~s) & 0xFFFF
    ic = struct.pack("!BBHHH", 8, 0, 0, 0x5151, 1) + bytes(range(16))
    ic = ic[:2] + struct.pack("!H", cksum(ic)) + ic[4:]
    h = struct.pack("!BBHHHBBH4s4s", 0x45, 0, 20 + len(ic), 1, 0, 64, 1, 0, ip2b(cfg.host_ip), ip2b(cfg.xv6_ip))
    h = h[:10] + struct.pack("!H", cksum(h)) + h[12:]
    drain()
    sock.send(eth(xv6_mac, host_mac, 0x0800, h + ic))
    return sniff(lambda f: f[12:14] == b"\x08\x00" and f[23] == 1 and f[34] == 0, REPLY_S) is not None


def run_checks():
    fails = 0
    def report(name, why):
        nonlocal fails
        print(("FAIL %s: %s" % (name, why)) if why else "PASS %s" % name)
        fails += bool(why)
    for name, verdict, f in frames():
        if verdict == "reply":
            r = expect_reply(f, host_mac if f[6:12] == host_mac else f[6:12])
            report("arp_" + name, "no reply" if r is None else check_reply(r, host_mac, cfg.host_ip if name != "probe_sip0" else "0.0.0.0"))
        else:
            report("arp_silent_" + name, None if silent(f, f[6:12]) else "xv6 answered a frame it must ignore")
    # cache pressure: 80 spoofed hosts ask for xv6; every one gets a reply, the stack survives
    got = 0
    for i in range(80):
        mac = b"\x02\x00\x00\x00" + struct.pack("!H", i)
        ip = "192.168.100.%d" % (100 + i % 100)
        drain()
        sock.send(request(mac, ip, cfg.xv6_ip))
        got += sniff(is_arp_reply_to(mac), 0.4) is not None
        time.sleep(0.01)
    report("arp_flood_80_spoofed_senders_all_answered", None if got >= 70 else "only %d/80 replies (loss under flood is tolerated down to 70)" % got)
    time.sleep(0.3)
    report("arp_flood_then_arp_alive", None if arp_resolve() else "no ARP reply after the flood")
    report("arp_flood_then_ping_alive", None if ping_alive() else "no ICMP reply after the flood")
    return fails


def retry_mode():
    tgt = ip2b(cfg.target)
    print("Waiting up to 60 s for ARP requests from xv6 for %s.\nIn xv6 now run:  ping %s 1 56 40" % (cfg.target, cfg.target))
    seen, end_all, first = [], time.time() + 60, None
    while time.time() < end_all:
        f = sniff(lambda f: f[12:14] == b"\x08\x06" and len(f) >= 42 and f[20:22] == b"\x00\x01"
                  and f[38:42] == tgt and f[28:32] == ip2b(cfg.xv6_ip), 1.0)
        if f is not None:
            seen.append(time.time())
            first = first or seen[-1]
            print("  request #%d at +%.2f s" % (len(seen), seen[-1] - first))
        if first and time.time() - seen[-1] > 4.0:
            break
    if not seen:
        print("FAIL arp_retry: no ARP request for %s from %s within 60 s.\n"
              "  Checklist: xv6 running with NET=tap in ANOTHER terminal; you typed  ping %s 1 56 40  in the xv6 console\n"
              "  AFTER this script printed \"Waiting\" (it listens only 60 s); `sudo tcpdump -ni tap0 arp` shows the requests." % (cfg.target, cfg.xv6_ip, cfg.target))
        return 1
    ok = len(seen) == 3
    gaps = [b - a for a, b in zip(seen, seen[1:])]
    ok = ok and all(0.8 <= g <= 1.6 for g in gaps)
    print(("PASS" if ok else "FAIL") + " arp_retry: %d request(s), gaps %s (expected 3, about 1.0 s apart)" %
          (len(seen), ", ".join("%.2f" % g for g in gaps) or "-"))
    return 0 if ok else 1


def main():
    global sock, host_mac
    ap = argparse.ArgumentParser()
    ap.add_argument("--iface", default=os.environ.get("TAP_IF", "tap0"))
    ap.add_argument("--host-ip", default="192.168.100.1")
    ap.add_argument("--xv6-ip", default="192.168.100.2")
    ap.add_argument("--target", default="192.168.100.77")
    ap.add_argument("--xv6-mac", default=None, help="only for --retry: filter on this source MAC (default: none)")
    ap.add_argument("--retry", action="store_true")
    ap.add_argument("--dump-frames", action="store_true")
    ap.parse_args(namespace=cfg)
    if cfg.dump_frames:
        dump_frames()
        return 0
    if os.geteuid() != 0:
        print("tap_arp_check.py needs root (AF_PACKET). Re-run with sudo.", file=sys.stderr)
        return 2
    try:
        sock = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(ETH_P_ALL))
        sock.bind((cfg.iface, 0))
        with open("/sys/class/net/%s/address" % cfg.iface) as fh:
            host_mac = bytes(int(x, 16) for x in fh.read().strip().split(":"))
    except OSError as e:
        print("cannot use interface %s: %s" % (cfg.iface, e), file=sys.stderr)
        return 2
    global xv6_mac
    if cfg.retry:
        xv6_mac = bytes(int(x, 16) for x in cfg.xv6_mac.split(":")) if cfg.xv6_mac else b""   # b"" = accept any source MAC
        return retry_mode()
    if not arp_resolve():
        print("FAIL arp_resolve: no ARP reply from %s on %s (xv6 running with make qemu NET=tap?)" % (cfg.xv6_ip, cfg.iface))
        return 1
    print("PASS arp_resolve (xv6 MAC %s)" % ":".join("%02x" % b for b in xv6_mac))
    fails = run_checks()
    print("\n%s" % ("ALL ARP CHECKS PASSED" if not fails else "%d ARP CHECK(S) FAILED" % fails))
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
