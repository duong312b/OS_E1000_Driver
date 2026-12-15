
import socket
import time
import sys

TARGET = ("127.0.0.1", int(__import__("os").environ.get("FWDPORT", "26000")))
COUNT = 50
TIMEOUT = 3.0

def main():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    ready = False
    deadline = time.monotonic() + 20.0

    while time.monotonic() < deadline and not ready:
        s.settimeout(1.0)
        try:
            s.sendto(b"rx-warmup", TARGET)
            data, _ = s.recvfrom(2048)
            ready = (data == b"rx-warmup")
        except socket.timeout:
            continue

    if not ready:
        print("FAIL: xv6 UDP echo chua san sang: timed out")
        s.close()
        return 1

    expected = {
        ("rx-full-ring-%02d" % i).encode()
        for i in range(COUNT)
    }

    start = time.monotonic()

    # Gửi liên tục 50 datagram, vượt 8 RX descriptor
    for payload in expected:
        s.sendto(payload, TARGET)

    received = set()
    wrong = []

    deadline = time.monotonic() + TIMEOUT
    while time.monotonic() < deadline and len(received) < COUNT:
        try:
            data, _ = s.recvfrom(2048)
            if data in expected:
                received.add(data)
            else:
                wrong.append(data)
        except socket.timeout:
            continue

    elapsed = time.monotonic() - start

    print("INFO: sent=%d received=%d wrong=%d time=%.3fs" %
          (COUNT, len(received), len(wrong), elapsed))

    ok = len(received) >= 8 and not wrong and elapsed < 5.0
    print(("PASS" if ok else "FAIL") + ": live_rx_ring_full")

    # Kiểm tra xv6 vẫn echo sau burst
    s.settimeout(1.0)
    try:
        s.sendto(b"rx-after-burst", TARGET)
        data, _ = s.recvfrom(2048)
        alive = data == b"rx-after-burst"
    except socket.timeout:
        alive = False

    print(("PASS" if alive else "FAIL") + ": xv6_alive_after_burst")
    s.close()

    return 0 if ok and alive else 1

if __name__ == "__main__":
    sys.exit(main())
