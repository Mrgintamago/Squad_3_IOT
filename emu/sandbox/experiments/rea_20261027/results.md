# Dịch ngược tĩnh bộ mẫu đại diện (REA 6.4.0 + Ghidra 12.1.4)

| Chip | Họ | sha | Nén | Chuỗi / hàm | XOR khoá (số chuỗi dấu hiệu) | Dấu hiệu hành vi | IP / domain ghi cứng | Cổng thấy trong pcap (lượt đã chạy) |
|---|---|---|---|---|---|---|---|---|
| arm | Agent | 2e3a8f45 | upx_go_duoc | 72 / 182 | 0x0c (23) | HTTP flood | – | SYN: - UDP: 67×39 547×7  |
| arm | DarkNexus | 11573492 | nen_la | 1 / 4 | – | killer (/proc) | – | SYN: 6969×21  UDP: 67×40 547×6  |
| arm | DarkNexus | 16b54c49 | nen_la | 1 / 4 | – | killer (/proc) | – | SYN: 6969×22  UDP: 67×40 547×5  |
| arm | Gafgyt | 60ff52e6 | khong_nen | 93 / 217 | 0x4b (37) | HTTP flood | 45.142.182.103 | SYN: - UDP: 67×40 547×5  |
| arm | Gafgyt | bf5cd6cd | upx_go_duoc | 1337 / 340 | 0x0e (356) | UDP / TCP flood, DNS / resolv | 1.9.0.8, 1.9.1.1, 1.9.1.3, 1.9.2.8, 3.0.4.2, 11264.us | SYN: 23×9672 6666×15  UDP: 67×39 547×6  |
| arm | Generic | 08659564 | upx_go_duoc | 880 / 261 | 0x1f (156) | UDP / TCP flood, watchdog | 103.82.26.177 | SYN: 23×2367 1312×7  UDP: 67×40 547×6  |
| arm | Generic | 12e0335e | upx_go_duoc | 880 / 261 | 0x1f (156) | UDP / TCP flood, watchdog | 193.42.33.136 | SYN: 23×2304 1312×7  UDP: 67×40 547×5  |
| arm | Mirai | 003b259b | khong_nen | 922 / 256 | 0x6d (143) | – | – | SYN: 23×2729 2323×304 60195×24  UDP: 67×40 53×6 547×5  |
| arm | Mirai | 0089159f | upx_go_duoc | 915 / 252 | 0x1f (169) | HTTP flood, UDP / TCP flood, watchdog | 103.195.7.15 | SYN: - UDP: 67×40 547×6  |
| arm | Tsunami | a95e6c1f | khong_nen | 1467 / 351 | 0x0e (417) | dò mật khẩu Telnet, HTTP flood, UDP / TCP flood, lệnh C2 kiểu Gafgyt, DNS / resolv, tải tiếp (wget / tftp) | 1.0.154.39, 1.8.1.11, 1.9.0.6, 1.9.0.8, 1.9.1.6, 1.9.2.4 | SYN: 23×2271 2323×253 9876×22  UDP: 67×40 547×5  |
| mips | DarkNexus | 17d271ba | nen_la | 592 / 0 | 0x0b (37) | killer (/proc) | – | SYN: 19283×33  UDP: 53×62 67×40  |
| mips | DarkNexus | 203ab86a | nen_la | 374 / 0 | 0x04 (27) | killer (/proc) | – | SYN: 6969×33  UDP: 53×62 67×39  |
| mips | Gafgyt | 29071bfc | khong_nen | 468 / 0 | 0x0a (187) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | – | SYN: 23×3976  UDP: 53×77 67×40  |
| mips | Gafgyt | 2b38f53d | khong_nen | 451 / 0 | 0x0a (175) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | mychinahost.cn | SYN: 23×2655  UDP: 53×74 67×40  |
| mips | Generic | ed6baf48 | upx_go_duoc | 547 / 0 | 0x0e (269) | HTTP flood, watchdog | – | SYN: 23×1291 2323×144 56744×49  UDP: 53×62 67×40  |
| mips | Mirai | 012268e3 | khong_nen | 419 / 0 | 0x0a (263) | dò mật khẩu Telnet, watchdog | 8.8.8.8 | SYN: - UDP: 53×47 67×40 58479×3  |
| mips | Mirai | 01f83c57 | upx_go_duoc | 440 / 0 | 0x0f (150) | HTTP flood | 144.217.158.212 | SYN: 23×1093 1312×65  UDP: 53×47 67×38 60314×3  |
| mipsel | Agent | ac32d173 | upx_go_duoc | 337 / 0 | 0x6f (54) | HTTP flood | – | SYN: 23×606  UDP: 53×62 67×39  |
| mipsel | DarkNexus | 165c3987 | nen_la | 557 / 0 | 0x0d (57) | HTTP flood, killer (/proc), tải tiếp (wget / tftp) | – | SYN: 1337×70  UDP: 53×62 67×39  |
| mipsel | DarkNexus | 2c791630 | nen_la | 610 / 0 | 0x10 (35) | killer (/proc) | – | SYN: 19283×33  UDP: 53×62 67×39  |
| mipsel | Gafgyt | 794c6807 | khong_nen | 705 / 0 | 0x0a (267) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | 192.0.0.64, 8.8.8.8 | SYN: 23×901 2323×101 12632×48  UDP: 53×62 67×39  |
| mipsel | Gafgyt | 7c62402e | khong_nen | 769 / 0 | 0x0a (338) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | 192.0.0.64, 8.8.8.8 | SYN: 23×966 2323×108 56712×48  UDP: 53×62 67×39  |
| mipsel | Mirai | 114976b1 | khong_nen | 310 / 0 | 0x0e (158) | killer (/proc), watchdog, tải tiếp (wget / tftp) | 37.221.92.196, 8.8.8.8 | SYN: 17×1  UDP: 53×44 67×38 60474×3  |
| mipsel | Mirai | 136e9f67 | khong_nen | 163 / 0 | 0x0a (50) | HTTP flood, killer (/proc), watchdog, tải tiếp (wget / tftp) | 85.217.144.207, schemas.xmlsoap.org | SYN: 37215×67 23×57 60023×7 38241×3  UDP: 53×45 67×34 59801×3  |
| mipsel | Rudedevil | d7aa8821 | khong_nen | 3057 / 0 | 0x0e (704) | HTTP flood, UDP / TCP flood, DNS / resolv, killer (/proc), watchdog | 1.5.0.7, 1.8.0.7, 1.8.1.11, 1.8.1.12, 1.8.1.13, 1.8.1.16 | SYN: - UDP: 53×89 67×39  |
| x86 | DarkNexus | 1c6b0045 | upx_loi | 2 / 4 | – | killer (/proc) | – | SYN: 1337×58  UDP: 53×56 67×40  |
| x86 | DarkNexus | 27c31da0 | nen_la | 0 / 4 | – | – | – | SYN: 23×289 37009×18  UDP: 53×58 67×39  |
| x86 | Gafgyt | c8658f46 | khong_nen | 225 / 192 | 0x47 (65) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | 192.0.0.64, 8.8.8.8 | SYN: 23×365 2323×41 56712×40  UDP: 53×60 67×39  |
| x86 | Gafgyt | d6008b07 | khong_nen | 225 / 192 | 0x47 (65) | dò mật khẩu Telnet, killer (/proc), watchdog, tải tiếp (wget / tftp) | 192.0.0.64, 8.8.8.8 | SYN: 23×330 12632×40 2323×37  UDP: 53×58 67×39  |
| x86 | Generic | 28933b22 | upx_go_duoc | 72 / 155 | 0x4f (22) | HTTP flood, tải tiếp (wget / tftp) | 157.90.250.90, 45.142.182.93, schemas.xmlsoap.org | SYN: 80×98 37215×97 23×95  UDP: 53×62 67×39  |
| x86 | Generic | 45f47391 | upx_go_duoc | 72 / 155 | 0x4f (22) | HTTP flood, tải tiếp (wget / tftp) | 146.19.191.162, schemas.xmlsoap.org | SYN: 80×89 37215×87 23×87  UDP: 53×61 67×40  |
| x86 | Mirai | 0ee7c071 | khong_nen | 207 / 198 | 0x0e (119) | dò mật khẩu Telnet, killer (/proc) | – | SYN: - UDP: 53×42 67×39 59752×3  |
| x86 | Mirai | 101be3fe | khong_nen | 323 / 156 | 0x4f (65) | – | 23.254.230.120, 94.156.6.96, 255.net, stresser.pw | SYN: - UDP: 53×42 67×39 60640×3  |

## Tên hàm còn giữ (mẫu không strip)

- arm Gafgyt 60ff52e6: 165 tên; mạng: <EXTERNAL>::connect, <EXTERNAL>::recv, <EXTERNAL>::recvfrom, <EXTERNAL>::send, <EXTERNAL>::sendto, <EXTERNAL>::socket
- arm Gafgyt bf5cd6cd: 326 tên; mạng: CnC, __dns_lookup, __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, attack_udp, checksum_tcpudp, connect, connectTimeout, getdtablesize, killer_kill_by_port, recv, recvLine, recvfrom, send, sendto, setup_connection, socket, table_lock_val, table_retrieve_val, table_unlock_val, tcpcsum, tcpfl00d, vseattack
- arm Generic 08659564: 249 tên; mạng: __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, attack_get_opt_int, attack_get_opt_ip, attack_get_opt_str, attack_method_asyn, attack_method_greeth, attack_method_greip, attack_method_ice, attack_method_randhex, attack_method_stdhex, attack_method_tcpack, attack_method_tcpall, attack_method_tcpfrag, attack_method_tcpstomp, attack_method_tcpsyn, attack_method_tcpxmas, attack_method_udpdns, attack_method_udpgeneric, attack_method_udphex, attack_method_udpplain, attack_method_udpvse, attack_parse, attack_start, checksum_tcpudp, connect, getdtablesize, killer_kill_by_port, recv, recvfrom, resolve_cnc_addr, send, sendto, setup_connection, socket
- arm Generic 12e0335e: 249 tên; mạng: __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, attack_get_opt_int, attack_get_opt_ip, attack_get_opt_str, attack_method_asyn, attack_method_greeth, attack_method_greip, attack_method_ice, attack_method_randhex, attack_method_stdhex, attack_method_tcpack, attack_method_tcpall, attack_method_tcpfrag, attack_method_tcpstomp, attack_method_tcpsyn, attack_method_tcpxmas, attack_method_udpdns, attack_method_udpgeneric, attack_method_udphex, attack_method_udpplain, attack_method_udpvse, attack_parse, attack_start, checksum_tcpudp, connect, getdtablesize, killer_kill_by_port, recv, recvfrom, resolve_cnc_addr, send, sendto, setup_connection, socket
- arm Mirai 003b259b: 244 tên; mạng: __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, attack_get_opt_int, attack_get_opt_ip, attack_get_opt_str, attack_method_http, attack_parse, attack_start, attack_tcp_ack, attack_tcp_syn, attack_udp_dns, attack_udp_generic, attack_udp_ovhhex, attack_udp_plain, attack_udp_stdhex, checksum_tcpudp, connect, getdtablesize, killer_kill, killer_kill_by_port, recv, recvfrom, resolv_entries_free, resolv_lookup, resolve_cnc_addr, scanner_kill, send, sendto, setup_connection, socket, table_lock_val, table_retrieve_val, table_unlock_val
- arm Mirai 0089159f: 240 tên; mạng: __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, attack_app_http, attack_get_opt_int, attack_get_opt_ip, attack_get_opt_str, attack_method_std, attack_method_tcp, attack_method_tcpfrag, attack_method_tcpstomp, attack_method_udpplain, attack_parse, attack_start, attack_tcp_ack, attack_tcp_syn, attack_udp_ovhhex, attack_udp_vse, checksum_tcpudp, connect, getdtablesize, recv, recvfrom, resolve_cnc_addr, send, sendto, setup_connection, socket, table_lock_val, table_retrieve_val, table_unlock_val
- arm Tsunami a95e6c1f: 333 tên; mạng: SendHTTP, SendSTDHEX, Sendbypass, UDPRAW, __dns_lookup, __libc_disable_asynccancel, __libc_enable_asynccancel, __sys_connect, __sys_recv, __sys_recvfrom, __sys_send, __sys_sendto, atcp, audp, checksum_tcpudp, connect, connectTimeout, getdtablesize, killer, killer_send_result, recv, recvLine, recvfrom, send, sendnfo, sendto, setup_connection, socket, socket_connect, tcpcsum, vseattack
