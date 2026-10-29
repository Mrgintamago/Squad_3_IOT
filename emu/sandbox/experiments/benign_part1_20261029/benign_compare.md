# Lành tính cùng hash: cô lập / INetSim (24–26/10) / Phần I (29/10) so với Benign dataset (train + val)

KS-D trung bình trên mọi cột số chung (cửa sổ gộp của 10 hash / chip); số trong ngoặc = số cửa sổ.

## arm

| Bảng | dataset Benign | cô lập | INetSim | Phần I | 5 cột lệch nhất ở Phần I (KS-D, cô lập → Phần I) |
|---|---|---|---|---|---|
| strace | 687064 cửa sổ | 0.073 (7501, 10 hash) | 0.074 (8025, 10 hash) | 0.075 (8701, 10 hash) | Call_close 0.76→0.77, Call_clock_gettime 0.73→0.73, Call_sendto 0.70→0.72, Call_fcntl64 0.71→0.72, Call_socket 0.66→0.67 |
| sar | 184369 cửa sổ | 0.062 (1185, 10 hash) | 0.061 (1129, 10 hash) | 0.060 (1190, 10 hash) | queue.ldavg-5 0.97→0.96, queue.ldavg-15 0.96→0.94, memory.anonpg 0.93→0.93, memory.pgtbl 0.93→0.93, memory.commit 0.85→0.87 |
| pcap | 40723 cửa sổ | 0.330 (73, 10 hash) | 0.418 (146, 10 hash) | 0.445 (164, 10 hash) | Header_Length 0.79→0.96, TCP 0.79→0.95, ack_flag_number 0.01→0.93, ack_count 0.01→0.93, DHCP 0.77→0.92 |

## mips

| Bảng | dataset Benign | cô lập | INetSim | Phần I | 5 cột lệch nhất ở Phần I (KS-D, cô lập → Phần I) |
|---|---|---|---|---|---|
| strace | 5034727 cửa sổ | 0.077 (7298, 10 hash) | 0.079 (8834, 10 hash) | 0.080 (8140, 10 hash) | Call_sendto 0.60→0.68, Call_socket 0.65→0.65, Call_setsockopt 0.51→0.60, Call_close 0.58→0.58, Call_fcntl64 0.56→0.56 |
| sar | 205282 cửa sổ | 0.073 (1190, 10 hash) | 0.076 (1189, 10 hash) | 0.078 (1172, 10 hash) | memory.kstack 0.13→0.72, network.net-dev[3].rxkB 0.83→0.72, memory.commit 0.71→0.71, memory.commit-percent 0.70→0.71, memory.anonpg 0.70→0.70 |
| pcap | 62486 cửa sổ | 0.263 (164, 10 hash) | 0.367 (311, 10 hash) | 0.380 (339, 10 hash) | AVG 0.68→0.78, Tot size 0.68→0.78, Tot sum 0.67→0.78, TCP 0.63→0.75, Header_Length 0.64→0.75 |

## mipsel

| Bảng | dataset Benign | cô lập | INetSim | Phần I | 5 cột lệch nhất ở Phần I (KS-D, cô lập → Phần I) |
|---|---|---|---|---|---|
| strace | 3994463 cửa sổ | 0.075 (6961, 10 hash) | 0.077 (6384, 10 hash) | 0.078 (6561, 10 hash) | Call_sendto 0.59→0.67, Call_socket 0.65→0.64, Call_setsockopt 0.51→0.60, Call_close 0.56→0.56, Call_fcntl64 0.54→0.55 |
| sar | 200895 cửa sổ | 0.079 (1185, 10 hash) | 0.088 (1123, 10 hash) | 0.089 (1172, 10 hash) | queue.ldavg-5 0.56→0.83, queue.ldavg-15 0.55→0.81, network.net-dev[3].rxkB 0.82→0.73, network.net-dev[1].rxkB 0.82→0.71, memory.commit 0.69→0.70 |
| pcap | 61489 cửa sổ | 0.267 (164, 10 hash) | 0.344 (271, 10 hash) | 0.353 (282, 10 hash) | AVG 0.67→0.76, Tot size 0.67→0.76, Tot sum 0.65→0.75, DHCP 0.61→0.72, Header_Length 0.67→0.71 |

## x86

| Bảng | dataset Benign | cô lập | INetSim | Phần I | 5 cột lệch nhất ở Phần I (KS-D, cô lập → Phần I) |
|---|---|---|---|---|---|
| strace | 5016633 cửa sổ | 0.071 (5044, 10 hash) | 0.062 (132, 1 hash) | 0.075 (4974, 10 hash) | Call_sendto 0.59→0.67, Call_socket 0.63→0.64, Call_fcntl64 0.60→0.63, Call_close 0.60→0.63, Call_setsockopt 0.48→0.61 |
| sar | 246282 cửa sổ | 0.102 (1189, 10 hash) | 0.121 (109, 1 hash) | 0.092 (1183, 10 hash) | power-management.cpu-frequency[0].frequency 1.00→1.00, power-management.cpu-frequency[1].frequency 1.00→1.00, network.net-dev[2].rxkB 0.84→0.75, network.net-dev[1].rxkB 0.84→0.75, memory.commit 0.70→0.70 |
| pcap | 66097 cửa sổ | 0.278 (145, 10 hash) | 0.324 (7, 1 hash) | 0.345 (246, 10 hash) | AVG 0.69→0.78, Tot size 0.69→0.78, Tot sum 0.68→0.77, DHCP 0.65→0.76, DNS 0.71→0.67 |

