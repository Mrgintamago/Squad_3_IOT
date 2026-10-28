
## ARM

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng (bo300/hashes160.txt), K‴ (SYN-ACK 2 %) | 31 | 0.126 | 0.113 | 0.173 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | +29 % | -42 % | +142 % | -55 % | -32 % | -18 % | -39 % | 8.2 / 4.6 | 21.8 / 6.6 | 2.8 / 4.0 |

## MIPS

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, K⁗ (ICMP 5 %) | 37 | 0.038 | 0.243 | 0.191 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -24 % | -31 % | +157 % | -93 % | -46 % | -41 % | -62 % | 3.3 / 7.0 | 3.7 / 6.9 | 3.4 / 6.1 |

## MIPSEL

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, RST 3 % | 31 | 0.022 | 0.251 | 0.196 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -24 % | -26 % | +206 % | -93 % | -46 % | -44 % | -45 % | 3.2 / 8.2 | 4.5 / 7.9 | 2.3 / 6.6 |

## X86

KS-D TB (0 = trùng dataset):

| # | Lần chạy | Đổi gì | hash | strace | sar | pcap |
|---|---|---|---|---|---|---|
| 1 | Bộ 160 | 40 hash phân tầng, ICMP 15 %, 1 máy | 33 | 0.015 | 0.216 | 0.199 |

Chỉ số chính, lệch so với dataset (cờ pcap: % cửa sổ sandbox / dataset):

| # | Lần chạy | strace cửa sổ | `sendto` | `recvfrom` | sar nhận | sar gửi | sar tiến trình | pcap cửa sổ | RST | ACK | ICMP |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | Bộ 160 | -24 % | -39 % | +65 % | -88 % | -24 % | -24 % | -62 % | 8.6 / 10.4 | 11.8 / 10.2 | 5.7 / 7.0 |
