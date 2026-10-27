
## ARM

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng (bo300/hashes160.txt), K‴ (SYN-ACK 2 %) | 40 | 0.119 | 0.112 | 0.178 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | +26 % | -42 % | +135 % | -58 % | -31 % | -17 % | -40 % | 7.8 / 4.3 | 21.7 / 6.4 | 2.7 / 3.7 |

## MIPS

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, K⁗ (ICMP 5 %) | 40 | 0.035 | 0.243 | 0.194 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -25 % | -30 % | +165 % | -93 % | -46 % | -41 % | -61 % | 3.3 / 6.7 | 3.8 / 6.6 | 3.3 / 6.0 |

## MIPSEL

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, RST 3 % | 40 | 0.024 | 0.265 | 0.198 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -24 % | -27 % | +164 % | -93 % | -46 % | -44 % | -50 % | 3.1 / 8.0 | 4.3 / 7.8 | 2.5 / 6.5 |

## X86

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, ICMP 15 %, 1 máy | 40 | 0.013 | 0.205 | 0.202 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -23 % | -37 % | +82 % | -87 % | -22 % | -21 % | -61 % | 9.3 / 10.0 | 13.5 / 9.8 | 5.4 / 6.7 |
