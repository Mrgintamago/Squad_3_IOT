
## MIPSEL

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo MIPS) | Lần đầu: im lặng + responder RST 4,8 %, SYN-ACK 0,2 %, ICMP 5 %; 3 máy / 25 s | 10 | 0.024 | 0.237 | 0.192 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo MIPS) | -19 % | -9 % | +469 % | -94 % | -45 % | -51 % | -21 % | 4.6 / 5.2 | 6.2 / 5.1 | 1.5 / 4.2 |

## X86

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo ARM) | Lần đầu: im lặng + responder RST 5 %, SYN-ACK 2 %, ICMP 2 %; 3 máy / 25 s | 10 | 0.040 | 0.336 | 0.253 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Lần 1 (theo ARM) | -32 % | -55 % | -18 % | -88 % | -33 % | -27 % | -67 % | 13.8 / 15.5 | 19.2 / 15.2 | 0.6 / 11.1 |
