# Thống kê test case – OS_E1000_Driver

Tài liệu liệt kê các test case trong dự án, gồm **tên**, **mục đích** và **nguyên lý test**.
Phạm vi được giữ ở mức đề tài sinh viên: đã lược bỏ các test trùng lặp, quá chuyên sâu và các test stress
nặng (`ping -f`, burst 100 gói, mở/đóng socket 200 lần). Riêng test flood và tải kéo dài được giữ lại dưới dạng
**tùy chọn** (mục 3b): chỉ chạy khi gọi `make -C tests/host stress`, không chạy trong `make test`/`run_all.sh`.
Không bao gồm các test theo tuần (`tests/host/week2_eth_arp_test.c`, `week3_arp_test.c`,
`week4_ip_test.c`, `week4_udp_test.c`, target `week4_ip_asan`).

## Tổng quan

| Nhóm | Vị trí | Chạy ở đâu | Cách chạy |
|---|---|---|---|
| 1. Unit test header/checksum | [tests/host/test_net_headers.c](../tests/host/test_net_headers.c) | Host (gcc) | `make -C tests/host test` |
| 2. Test trong xv6 (nettests) | [user/nettests.c](../user/nettests.c) | Trong xv6 | `nettests` hoặc `nettests <tên>` |
| 3. Test live host ↔ xv6 (slirp) | [tests/host/live_*.py](../tests/host/) (arp_out, udp_in, udp_echo) | Host, xv6 đang chạy | Tự động qua `tests/run_all.sh` |
| 3b. Stress UDP (tùy chọn) | [tests/host/stress_udp_*.py](../tests/host/) (flood, sustained) | Host, xv6 đang chạy `udp_echo 2000` | Chỉ khi gọi `make -C tests/host stress` |
| 4. Test ICMP/IPv4 qua TAP | [tests/host/tap_icmp_errors.py](../tests/host/tap_icmp_errors.py) | Host (root), xv6 `NET=tap` | `make -C tests/host tap-icmp` |
| 5. Kiểm tra end-to-end TAP | [tests/host/tap_ping_check.sh](../tests/host/tap_ping_check.sh) | Host, xv6 `NET=tap` | `make -C tests/host tap-check` |
| 6. Kiểm tra file pcap | [tests/host/pcap_icmp_check.py](../tests/host/pcap_icmp_check.py) | Host (offline) | `make -C tests/host pcap-check` |
| 7. Test RX thủ công | `user/rx_test.c`, `user/rx_poll.c`, `send_rx.py` | xv6 + host | Chạy tay |

Script tổng [tests/run_all.sh](../tests/run_all.sh): boot xv6 (mặc định với `CPUS=1` và `CPUS=4`, lặp `REPEAT` lần),
gõ `udp_echo 2000 0 -q &`, chạy các `live_*.py` phía host, sau đó mới chạy `nettests` (để test đếm bộ nhớ
không chạy song song với lưu lượng từ host). Một lần chạy đạt khi không có dòng `FAIL:`, có `NETTESTS DONE` và mọi test
live đều pass. Cuối cùng chạy các unit test host (`MODE=host|xv6|all`).

---

## 1. Unit test header & checksum – `test_net_headers.c`

**Nguyên lý chung:** biên dịch `kernel/net.c` bằng gcc trên host và kiểm tra trực tiếp. Khung mẫu
(`vectors.h`) được sinh bởi [gen_vectors.py](../tests/host/gen_vectors.py), dùng một bản cài checksum **độc lập**
viết bằng Python, nên lỗi trong `net.c` không thể "tự khớp" với chính nó. Mỗi `CHECK` in PASS/FAIL; có FAIL thì
mã thoát ≠ 0.

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `sizeof(struct eth/arp/ip/icmp/udp)` | Struct header khớp đúng kích thước trên dây (14/28/20/8/8 byte) | So `sizeof` với hằng số; sai nghĩa là thiếu `packed` hoặc có padding |
| `htons(0x0800) -> bytes 08 00` | Đúng byte order mạng | Đọc từng byte trong bộ nhớ sau `htons`, không phụ thuộc endian của host |
| `ntohs(htons(x)) == x` | Hàm chuyển đổi khả nghịch | Chuyển đi rồi chuyển về |
| `htonl -> bytes 0a 00 02 0f` | `htonl` + `MAKE_IP_ADDR` đúng | So từng byte của 10.0.2.15 |
| `RFC1071 example -> 0x220d` | `in_cksum` đúng với vector chuẩn | Dùng ví dụ trong RFC 1071 §3 |
| `IP header example -> 0xb861` | Checksum IP header đúng | Header IP mẫu phổ biến có checksum đã biết |
| `IP header + sum dung -> verify == 0` | Đường kiểm tra (verify) hoạt động | Header có checksum đúng thì tổng phải bằng 0 |
| `len = 0 -> 0xffff` | Biên: dữ liệu rỗng | Tổng rỗng, lấy bù được 0xffff |
| `len = 1 (le) -> 0x54ff`, `len = 3 (le) -> 0x97cb` | Xử lý byte lẻ cuối | Byte lẻ được đệm 0 ở byte thấp; so với giá trị tính tay |
| `1500 byte 0xff, gan sum roi verify == 0` | Cộng dồn carry nhiều lần | Buffer toàn 0xff gây carry liên tục; nối checksum vào rồi verify |
| `cksum_partial noi 2 vung (chan) == in_cksum 1 lan` | Checksum tính từng phần (dùng cho pseudo-header UDP) | Tính 2 đoạn bằng `cksum_partial` rồi `cksum_finish`, so với 1 lần `in_cksum` |
| `PING: ethertype / version, IHL / total length / DF / ttl, proto / src, dst` | Parse đúng các trường khung ICMP echo | Ép kiểu struct lên `PING_FRAME` (sinh bởi Python) và so từng trường |
| `PING: IP checksum hop le`, `PING: ICMP checksum hop le` | Checksum trong khung mẫu verify được | `in_cksum` trên vùng có checksum phải bằng 0 |
| `PING: ICMP type 8 code 0 id 1 seq 1` | Parse header ICMP | So các trường |
| `PING: echo-reply tu dung lai checksum hop le` | Cách dựng echo reply từ request là đúng | Đổi type → 0, tính lại checksum, verify = 0 |
| `PING: lat 1 bit payload -> checksum phat hien` | Checksum phát hiện được lỗi | Lật 1 bit payload, verify phải ≠ 0 |
| `ARP: dest broadcast, ethertype ARP` … `ARP: tha toan 0` | Parse đúng ARP request | So các trường của `ARP_REQ_FRAME` (hrd, pro, hln, pln, op, sip, tip, tha) |
| `ARP: tong khung = 42 byte` | Nhắc khung ARP phải pad lên 60 byte khi gửi | Kiểm tra kích thước = 14 + 28 |

---

## 2. Test trong xv6 – `user/nettests.c`

**Nguyên lý chung:** chương trình user chạy trong xv6, gọi syscall thật (`socket`, `bind`, `sendto`,
`recvfrom`, `ping`, `netinfo`, `fork`, `kill`…). Mỗi test trả về 0 (PASS), 1 (SKIP) hoặc -1 (FAIL) qua macro
`CHECK`/`CHECK_EQ`, in `PASS: <tên>` / `FAIL: <tên>`, cuối cùng in `NETTESTS DONE`. Các test socket chỉ biên
dịch khi `HAVE_SOCKET=1` (mặc định trong Makefile), nếu không sẽ SKIP. IP của xv6 lấy từ `netinfo()`:
10.0.2.15 (slirp) hoặc 192.168.100.2 (TAP). Gửi tới IP của chính mình hoặc 127.x là loopback trong kernel.

### 2.1 Driver E1000 & ARP

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `e1000_init` | Driver đọc đúng MAC từ card | `netinfo()` trả MAC 52:54:00:12:34:56 (MAC QEMU) |
| `arp_request_tx` | Từ lúc boot, NIC đã gửi ít nhất một khung (ARP request) | Bộ đếm `tx_frames` trong `netinfo` ≥ 1 |

### 2.2 Socket: tạo / bind / đóng

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `socket_open_close` | Tạo và đóng socket | `socket()` ≥ 0, `close()` == 0 |
| `bind_ok` | Bind cổng hợp lệ | `bind(fd, 4000)` == 0 |
| `bind_bad_fd` | Từ chối fd không hợp lệ hoặc không phải socket | `bind(-1)`, `bind(999)`, `bind(0)` (console) đều < 0 |
| `close_frees_port` | Đóng socket thì cổng được giải phóng | Bind, close, rồi socket mới bind lại cùng cổng phải thành công |
| `netinfo_basic` | Syscall `netinfo` đúng và an toàn | IP là slirp/TAP, MAC đúng; con trỏ NULL hoặc chưa map phải trả < 0 |

### 2.3 UDP loopback: gửi / nhận

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `loopback_send_recv` | Gửi/nhận UDP qua IP của chính mình | b gửi "hello" tới a; a nhận đúng nội dung, IP nguồn và cổng nguồn 4002 |
| `zero_and_max_dgram` | Biên kích thước datagram | Gửi/nhận datagram 0 byte và 1472 byte (tối đa không phân mảnh), so từng byte |
| `sendto_bad_args` | Kiểm tra tham số `sendto` | len -1, len 1473, cổng 0/70000, IP 0.0.0.0, buf NULL, buf chưa map (copyin lỗi), fd -1 → tất cả < 0, không leak trang |
| `recvfrom_bad_args` | Kiểm tra tham số `recvfrom` | fd sai, fd console, buf NULL, len -1 → < 0; buf chưa map khi đã có gói → copyout lỗi trả -1, không panic |
| `close_frees_queue` | Đóng socket giải phóng gói còn trong hàng đợi | Gửi 5 gói rồi close; `nsock` trở về như cũ; socket mới cùng cổng không nhận lại gói cũ |

### 2.4 Tiến trình

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `fork_udp_echo` | Socket hoạt động qua `fork`: server echo ở tiến trình con | Con bind 4013, báo "ready", echo 3 lần; cha gửi `ping-0..2` và kiểm tra nội dung + cổng nguồn |
| `nc_loopback` | `nc -u` chạy đúng 2 chiều và thoát sạch khi stdin EOF; socket kế thừa qua `fork` | stdin/stdout của `nc -u <myip> 4500` là pipe. Ghi `hello\n` → socket test (bind 4500) nhận đúng; gửi `world\n` về cổng nguồn → đọc được từ stdout của nc (do tiến trình con của nc in ra); đóng stdin → nc thoát mã 0 và không còn tiến trình nào giữ stdout |

### 2.5 ICMP / ping

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `ping_gateway` | xv6 ping gateway với nhiều kích thước | `ping` gateway với 0/56/1000/1472 byte: RTT < 1 s, ttl > 0, số byte ICMP = 8 + size |
| `ping_timeout` | Không có trả lời thì trả -1 đúng hạn, không treo | Ping IP .99 không tồn tại với timeout 1 s; thời gian chờ trong [9, 30) tick |
| `ping_bad_args` | Kiểm tra tham số `ping` | size -1/1473, timeout 0/601, buffer kết quả chưa map → -2; slot được trả lại (ping tiếp theo OK) |

### 2.6 Tải & đồng thời trên dây thật

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `tx_burst_wire` | Vòng TX ring quay nhiều vòng không lỗi | Ping trước để ARP gateway đã có; gửi 64 gói 1000 B tới cổng discard; `udp_tx` tăng 64, `tx_frames + tx_err` ≥ 64; NIC còn sống (ping OK) |
| `concurrent_wire_mixed` | Kiểm tra `tx_lock` và ngắt RX khi gửi đồng thời | 3 con gửi UDP (20 × 512 B) cùng lúc 1 con ping 5 lần; tất cả thành công, bộ đếm đủ |

### 2.7 Rò rỉ bộ nhớ

Nguyên lý: `countfree()` cấp phát bằng `sbrk` từng trang cho đến khi hết bộ nhớ rồi trả lại, để đếm số trang
vật lý còn trống. `leaked_since()` so với mốc đo trước, đo lại tối đa 3 lần (tránh trường hợp ngắt đang giữ tạm
1 trang làm sai kết quả).

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `no_leak_arp_queue_full` | Kiểm tra hồi quy lỗi leak NET-65: hàng đợi ARP đầy thì `sys_sendto` phải `kfree` khung | Gửi 6 gói tới IP không trả lời ARP: có gói vào hàng đợi, có gói bị từ chối; chờ ARP bỏ cuộc; số trang không giảm |
| `no_leak_ping_timeout` | Ping timeout hoặc hàng đợi ARP đầy (-2) không leak | Ping 4 lần tới IP không tồn tại, ít nhất 1 lần rơi vào nhánh -2; số trang không giảm |
| `no_leak_suite` | Toàn bộ suite không leak | Mốc đo ở đầu `main()`, test này luôn chạy cuối; chạy lẻ thì SKIP |

---

## 3. Test live host ↔ xv6 (slirp) – `tests/host/live_*.py`

**Nguyên lý chung:** xv6 đang chạy với `udp_echo 2000`. Host gửi UDP tới `127.0.0.1:FWDPORT` (mặc định 26000),
slirp `hostfwd` chuyển vào 10.0.2.15:2000, và echo quay lại socket host. Một số test đọc `packets.pcap` (QEMU
`filter-dump`) qua [pcap_tool.py](../tests/host/pcap_tool.py) để xem khung thực sự trên dây.

### `live_arp_out.py`

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `arp_request_out` | xv6 tự gửi ARP request hỏi gateway sau khi boot | Đợi tối đa 15 s cho khung ARP op=1, 10.0.2.15 → hỏi 10.0.2.2 xuất hiện trong pcap |
| `arp_reply_from_gateway` | Gateway trả lời ARP (vòng ARP hoàn tất) | Tìm ARP op=2 từ 10.0.2.2 → 10.0.2.15 trong pcap. Đặt `REQUIRE_ARP_OUT=0` thì chuyển thành SKIP |

### `live_udp_in.py`

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `udp_host_to_card` | Gói UDP từ host tới được card E1000 | Gửi payload ngẫu nhiên (uuid) tới FWDPORT; tìm trong pcap gói UDP cổng 2000 mang đúng payload (hoặc ARP do slirp hỏi 10.0.2.15, trừ khi `REQUIRE_UDP_DELIVERED=1`) |

### `live_udp_echo.py`

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `udp_echo_first` | Đường RX/TX UDP hoạt động end-to-end | Gửi "warmup" lặp lại đến khi có echo (tối đa `ECHO_WARMUP` = 20 s) |
| `udp_echo_1/64/512/1024/1472` | Echo đúng ở nhiều kích thước, kể cả tối đa | Payload có mẫu theo kích thước, so sánh từng byte |
| `udp_echo_empty` | Datagram 0 byte | Gửi `b""` và nhận lại `b""` |
| `udp_echo_burst6` | Burst nhỏ hơn RX ring (8) không mất gói | Gửi dồn 6 gói, phải nhận đủ 6, đúng nội dung |
| `udp_echo_two_clients` | Echo trả về đúng client theo cổng nguồn | 2 socket host khác cổng, mỗi bên chỉ nhận echo của mình |
| `udp_rtt_interrupt_driven` | RX chạy bằng **ngắt** E1000, không chỉ polling | 10 mẫu RTT, trung bình phải < `RTT_MAX_MS` (20 ms). Nếu chỉ còn `net_poll` trong clockintr (10 Hz) thì RTT khoảng 50–100 ms và test fail |

---

## 3b. Stress UDP (tùy chọn) – `tests/host/stress_udp_*.py`

**Không** nằm trong `make test` hay `tests/run_all.sh`: tên file không khớp `live_*.py`/`test_*`, nên script tổng
không tự chạy. Muốn chạy thì: `make qemu` (slirp), trong xv6 gõ `udp_echo 2000 0 -q &`, rồi trên host chạy
`make -C tests/host stress` (có thể chỉnh `FWDPORT`, `FLOOD_N`, `SUSTAIN_SECS`, `MAX_LOSS_PCT`, `MAX_GAP`).

### `stress_udp_flood.py`

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `udp_flood_precondition` | Đảm bảo xv6 đang echo trước khi flood | Thử tối đa 20 echo |
| `udp_flood_{64,1472}_some_delivered` | Dưới flood vẫn xử lý được một phần | Bắn `FLOOD_N` (2000) gói nhanh hơn nhiều so với RX ring/hàng đợi; phải có ít nhất 1 echo |
| `udp_flood_{64,1472}_no_corruption` | Dưới flood không hỏng dữ liệu | Mọi echo nhận được phải nằm trong tập đã gửi |
| `udp_flood_{64,1472}_alive_after` | Không treo/panic sau flood | Echo bình thường lại ngay sau flood |
| `udp_paced_burst8_loss_le_1pct` | Tốc độ vừa với RX ring thì gần như không mất gói | 50 lô × 8 gói, nghỉ giữa các lô; mất ≤ 1% |

### `stress_udp_sustained.py`

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `udp_echo_sustained` | Ổn định khi chịu tải kéo dài | Echo kiểu stop-and-wait liên tục trong `SUSTAIN_SECS` (10 s), kích thước 0–1400 B; PASS nếu mất ≤ `MAX_LOSS_PCT` (1%) và không có khoảng lặng > `MAX_GAP` (3 s) |

---

## 4. Test ICMP/IPv4 qua TAP – `tap_icmp_errors.py`

**Nguyên lý chung:** chạy với quyền root, mở raw socket `AF_PACKET` trên `tap0` và tự dựng khung
Ethernet/IPv4/ICMP. Trước tiên phân giải MAC của xv6 bằng ARP (`arp_resolve`).
- **Test dương:** gửi echo request, kiểm tra reply hoàn hảo: đúng MAC đích, IP header 20 byte (đã bỏ option),
  checksum IP/ICMP đúng, total length đúng, ttl 64, IP nguồn/đích đúng, type/code 0/0, payload trả về nguyên vẹn
  (mẫu `i*7+3`, khác mẫu của xv6).
- **Test âm:** gửi khung lỗi, xv6 phải **im lặng** (không reply trong 0.8 s), sau đó gửi probe hợp lệ để chắc chắn
  xv6 vẫn sống (bắt được crash, treo hoặc leak sau input xấu).

Không đặt tên `live_*.py` để `run_all.sh` không tự chạy nó ở chế độ slirp. Tùy chọn `--dump-frames` in các khung
dạng hex (không cần root) để đối chiếu với parser của kernel.

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `arp_resolve` | xv6 trả lời ARP trên TAP | Gửi ARP request broadcast, chờ reply mang IP của xv6 (thử 5 lần) |
| `echo_basic_56` | Ping cơ bản | Echo 56 byte, kiểm tra reply hoàn hảo |
| `echo_all_sizes` | Echo đúng ở mọi kích thước | 0, 1, 2, 17, 56, 100, 512, 1000, 1472 byte |
| `echo_ttl1_accepted` | ttl = 1 vẫn được chấp nhận (gói tới chính host) | Request ttl=1 phải có reply |
| `echo_id_seq_extremes` | Giá trị biên của id/seq | (0,0), (0xFFFF,0xFFFF), (0x00FF,0xFF00), (0x8000,1) |
| `echo_trailing_padding_ignored` | Byte thừa sau IP total length bị bỏ qua | Thêm 30 byte 0xEE sau gói; reply chỉ echo đúng payload |
| `ip_options_stripped_in_reply` | Xử lý IP option (IHL 6) | Request có option NOP/EOL; reply phải có header 20 byte |
| `drop_bad_icmp_checksum` | Bỏ gói sai checksum ICMP | Im lặng + liveness |
| `drop_bad_ip_checksum` | Bỏ gói sai checksum IP header | Im lặng + liveness |
| `drop_ttl0` | Bỏ gói ttl = 0 | Im lặng + liveness |
| `drop_fragments` | Không hỗ trợ phân mảnh | MF, offset ≠ 0, cả hai → im lặng + liveness |
| `drop_wrong_destination_ip` | Bỏ gói không gửi tới IP của xv6 | Đích 192.168.100.99 → im lặng |
| `drop_broadcast_destination` | Không trả lời ping broadcast | Đích 192.168.100.255, MAC ff:ff… → im lặng |
| `drop_total_length_exceeds_frame` | Total length lớn hơn khung | total = 200 > khung thật → im lặng (chống đọc tràn) |
| `drop_bad_version_and_ihl` | Header IPv4 sai | vhl 0x65 (v6), 0x44 (IHL 4), 0x40 (IHL 0) → im lặng |
| `drop_unsupported_icmp` | Chỉ trả lời echo request type 8 code 0 | type 3, 13, 11, 255 và echo code 1 → im lặng |
| `host_ping_default_and_sizes` | Lệnh `ping` thật của host hoạt động | `ping -c 3`, `-s 0`, `-s 1472 -M do` phải thành công (không có `ping` thì SKIP) |

---

## 5. Kiểm tra end-to-end TAP – `tap_ping_check.sh`

**Nguyên lý:** script gộp chạy trên host khi xv6 đang chạy `make qemu NET=tap`. Mã thoát: 0 = pass, 1 = có lỗi,
2 = môi trường chưa sẵn sàng.

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| preflight: `tap0 has 192.168.100.1` | Môi trường TAP đúng | Kiểm tra có công cụ `ip`/`ping`/`python3` và địa chỉ trên `tap0` |
| preflight: `xv6 answers ping` | xv6 đã sẵn sàng | `ping -c 1`; thất bại thì in gợi ý gỡ lỗi và thoát 2 |
| `ping -c 3`, `ping -c 2 -s 0`, `ping -c 2 -s 1472 -M do` | Ping từ host ở nhiều kích thước, sát MTU | Lệnh `ping` phải thành công |
| `ping -s 1473 -M do refused` | Tôn trọng MTU 1500 | 1473 + 28 > 1500 với cờ DF: host phải từ chối gửi |
| `tap_icmp_errors` | Chạy toàn bộ nhóm 4 | `sudo python3 tap_icmp_errors.py` |
| `pcap_icmp_check` | Kiểm tra lưu lượng đã ghi | Chạy nhóm 6 trên `packets.pcap` (không có file thì SKIP) |

---

## 6. Kiểm tra file pcap – `pcap_icmp_check.py`

**Nguyên lý:** đọc offline file pcap QEMU ghi ra (libpcap cổ điển, Ethernet), phân loại khung theo MAC nguồn của
xv6. Trả lời câu hỏi "xv6 đưa ra dây có đúng không?" mà không cần Wireshark. Logic kiểm tra request hợp lệ
(`ip_problem`) được viết **độc lập** với `week4_ip_parse`. Mã thoát: 0 = pass, 1 = fail, 2 = file lỗi.

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `xv6_frames_present` | xv6 thật sự có gửi khung (đúng MAC) | Có ít nhất 1 khung với MAC nguồn của xv6 |
| `xv6_no_runt_or_oversize` | Không gửi khung < 60 hoặc > 1514 byte | Kiểm tra độ dài mọi khung xv6 gửi (bắt lỗi quên pad) |
| `xv6_ip_headers_valid` | Header IPv4 xv6 gửi đều hợp lệ | version 4, IHL ≥ 5, total length hợp lý, checksum đúng |
| `xv6_icmp_checksums_valid` | Checksum ICMP đúng | Verify checksum ICMP trên mọi gói ICMP của xv6 |
| `xv6_replies_match_requests` | Mỗi echo reply khớp một request | Cùng id/seq, payload giống, IP nguồn/đích và MAC đảo chiều |
| `xv6_silent_on_malformed_requests` | Không trả lời request lẽ ra phải drop | Nếu mọi request cùng id/seq đều lỗi (checksum, ttl 0, phân mảnh, sai đích…) mà vẫn có reply thì FAIL |
| `xv6_arp_replies_wellformed` | ARP reply đúng định dạng | hrd/pro/hln/pln = 1/0x0800/6/4, sender MAC/IP là của xv6, target MAC = MAC đích Ethernet |

---

## 7. Test RX thủ công

| Tên test case | Mục đích | Nguyên lý test |
|---|---|---|
| `rx_test` ([user/rx_test.c](../user/rx_test.c)) | Kiểm tra đường nhận của driver E1000 | Gọi syscall `e1000_rx_test()`, kernel chạy `e1000_test_rx()` và in khung nhận được ra console |
| `rx_poll` ([user/rx_poll.c](../user/rx_poll.c)) | Kiểm tra RX ở chế độ polling (không qua ngắt) | Gọi `e1000_poll_rx()`, in số khung đã xử lý |
| [send_rx.py](../send_rx.py) (host) | Sinh lưu lượng cho hai test trên | Gửi khung Ethernet thô (EtherType thử nghiệm 0x88b5, payload `HOST-TO-XV6-RX-TEST`, pad 60 B) vào `tap0` mỗi 0.2 s trong 30 s; quan sát xv6 nhận được |

Công cụ hỗ trợ (không phải test tự động): [udp_echo_client.py](../tests/host/udp_echo_client.py) (client echo chạy
tay, đo RTT), [udp_probe.py](../tests/host/udp_probe.py) (gửi 1 gói UDP, chờ `echo` hoặc `none`),
[user/udp_echo.c](../user/udp_echo.c) (server echo cho các test live).

---

## Phụ lục: test gốc của xv6

Đây là test có sẵn của xv6, không phải phần mạng của dự án:
- [user/usertests.c](../user/usertests.c): khoảng 70 test hệ điều hành (copyin/copyout, fork, exec, pipe,
  filesystem, sbrk…). Chạy bằng `usertests` hoặc `usertests -q`; đạt khi in `ALL TESTS PASSED`.
- [test-xv6.py](../test-xv6.py): tự động boot QEMU và chạy `usertests`, cùng các test phục hồi sau crash:
  `test_log` (crash khi `logstress` đang ghi, boot lại phải thấy `recovering`), `test_forphan`/`test_dorphan`
  (crash khi còn file/thư mục mồ côi, boot lại phải thấy `ireclaim`).
