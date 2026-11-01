# Cấu hình so cùng hash (thước đầu ra E9)

|Δlogit| TB sandbox vs dataset (mirai / malfam); `Mirai %` = mirai gọi Mirai (hash Mirai, dataset gọi Mirai); `cùng họ` = malfam cùng kết luận. Chỉ các hash có ở MỌI nhóm của dòng chip.

| chip | nhóm | hash | sar mirai / malfam | pcap mirai / malfam | Mirai % sar / pcap | cùng họ sar / pcap |
|---|---|---|---|---|---|---|
| arm | arm_set160 | 31.0 | 1.69 / 2.02 | 2.78 / 2.99 | 100 / 91 % | 97 / 95 % |
| arm | nb1_arm | 31.0 | 2.17 / 2.27 | 4.15 / 3.06 | 100 / 94 % | 97 / 96 % |
| arm | nb2_arm | 31.0 | 2.06 / 2.08 | 3.88 / 2.94 | 100 / 96 % | 97 / 96 % |
| mips | mips_set160 | 37.0 | 9.37 / 2.20 | 5.47 / 2.88 | 91 / 85 % | 95 / 93 % |
| mips | nb1_mips | 37.0 | 9.76 / 2.35 | 3.48 / 2.52 | 82 / 94 % | 95 / 93 % |
| mips | nb2_mips | 37.0 | 7.35 / 2.12 | 3.23 / 2.32 | 94 / 95 % | 97 / 93 % |
| mipsel | mipsel_set160 | 31.0 | 8.70 / 1.97 | 4.44 / 2.57 | 93 / 85 % | 96 / 96 % |
| mipsel | nb1_mipsel | 31.0 | 7.13 / 2.09 | 1.92 / 2.40 | 86 / 99 % | 97 / 96 % |
| mipsel | nb2_mipsel | 31.0 | 6.88 / 1.94 | 2.32 / 2.44 | 93 / 98 % | 96 / 96 % |
| x86 | x86_set160_1vm | 10.0 | 13.34 / 3.35 | 5.70 / 3.30 | 76 / 70 % | 90 / 89 % |
| x86 | d29_x86_malware_1vm | 10.0 | 16.15 / 3.55 | 6.32 / 3.49 | 66 / 65 % | 90 / 89 % |
| x86 | x86_3vm_day | 10.0 | 16.83 / 3.51 | 6.42 / 4.03 | 68 / 76 % | 90 / 90 % |
| x86 | x86_3vm_nb_day | 10.0 | 15.42 / 2.77 | 2.96 / 2.71 | 61 / 95 % | 91 / 90 % |
