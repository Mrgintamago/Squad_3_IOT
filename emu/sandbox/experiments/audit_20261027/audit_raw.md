# Audit lượt chạy ngày 2026-10-27

218 lượt (210 mẫu thật, 8 selftest).

| # | Giờ | Loại | Chip | Máy | QEMU | tshark | Mạng | rt | Lượt | Đạt sạch | Tập convert | code_sync |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 01:22–01:36 | sample | arm | 2 | 8.2.2 | 4.2.2 | im lặng |  | 10 | 10 | silent+hw8x2 | 0/10 |
| 2 | 01:36–01:47 | sample | mips | 3 | 8.2.2 | 4.2.2 | im lặng |  | 10 | 9 | silent+hw8x3 | 0/10 |
| 3 | 01:47–02:00 | sample | arm | 2 | 8.2.2 | 4.2.2 | cô lập |  | 10 | 10 | hw8x2 | 0/10 |
| 4 | 02:00–02:27 | sample | mips | 1 | 8.2.2 | 4.2.2 | im lặng |  | 10 | 10 | silent+hw8x1 | 0/10 |
| 5 | 10:46–10:49 | selftest | arm | 1 | 6.2.0 | 4.2.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 6 | 10:46–10:49 | selftest | mips | 1 | 6.2.0 | 4.2.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 7 | 10:47–10:50 | selftest | mipsel | 1 | 6.2.0 | 4.2.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 8 | 10:47–10:50 | selftest | x86 | 1 | 6.2.0 | 4.2.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 9 | 10:51–11:04 | sample | arm | 2 | 6.2.0 | 4.2.2 | im lặng |  | 10 | 8 | silent+q62+hw8x2 | 0/10 |
| 10 | 11:04–11:15 | sample | mips | 3 | 6.2.0 | 4.2.2 | im lặng |  | 10 | 10 | silent+q62+hw8x3 | 0/10 |
| 11 | 11:16–11:42 | sample | mips | 1 | 6.2.0 | 4.2.2 | im lặng |  | 10 | 9 | silent+q62+hw8x1 | 0/10 |
| 12 | 12:05–12:07 | selftest | arm | 1 | 6.2.0 | 3.6.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 13 | 12:05–12:08 | selftest | mips | 1 | 6.2.0 | 3.6.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 14 | 12:06–12:09 | selftest | mipsel | 1 | 6.2.0 | 3.6.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 15 | 12:06–12:10 | selftest | x86 | 1 | 6.2.0 | 3.6.2 | im lặng |  | 1 | 1 | – | 0/1 |
| 16 | 12:29–12:43 | sample | arm | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.45 synack=0.45 unreach=0.05 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 9 | silent+resp-363645+q62+hw8x2 | 0/10 |
| 17 | 12:43–12:55 | sample | mips | 3 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0.72 rst=0.55 synack=0.02 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 9 | silent+resp-4c97af+q62+hw8x3 | 0/10 |
| 18 | 12:55–13:25 | sample | mips | 1 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0.72 rst=0.55 synack=0.02 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 9 | silent+resp-4c97af+q62+hw8x1 | 0/10 |
| 19 | 13:57–14:12 | sample | arm | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.11 synack=0.11 unreach=0.05 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-32360e+q62+hw8x2 | 0/10 |
| 20 | 14:12–14:23 | sample | mips | 3 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0.72 rst=0.044 synack=0.002 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 9 | silent+resp-6d21ff+q62+hw8x3 | 0/10 |
| 21 | 14:23–14:53 | sample | mips | 1 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0.72 rst=0.044 synack=0.002 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-6d21ff+q62+hw8x1 | 0/10 |
| 22 | 15:29–15:43 | sample | arm | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.11 synack=0.02 unreach=0.05 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-1ddfae+q62+hw8x2 | 0/10 |
| 23 | 15:43–15:54 | sample | mips | 3 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.044 synack=0.002 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-835db3+q62+hw8x3 | 0/10 |
| 24 | 16:36–16:49 | sample | arm | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.05 synack=0.02 unreach=0.05 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-4635c3+q62+hw8x2 | 10/10 |
| 25 | 16:49–17:03 | sample | mips | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.044 synack=0.002 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 10 | 10 | silent+resp-835db3+q62+hw8x2 | 10/10 |
| 26 | 17:20–18:02 | sample | arm | 2 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.05 synack=0.02 unreach=0.05 retries=5 ttl=48,52,56,60,112,118] |  | 20 | 20 | silent+resp-4635c3+q62+hw8x2 | 20/20 |
| 27 | 17:34–18:13 | sample | mips | 3 | 6.2.0 | 3.6.2 | im lặng + responder [dns_drop=0 rst=0.044 synack=0.002 unreach=0.003 retries=5 ttl=48,52,56,60,112,118] |  | 20 | 19 | silent+resp-835db3+q62+hw8x3 | 20/20 |

## Lượt có vấn đề (9)

- đợt 2: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027014004` — mất đuôi strace
- đợt 9: `runs/arm/60ff52e680830f87c828fc62c8a7da9b5c9c5f69db8e325701e04e08d989b399_20261027105613` — cờ sar_thieu_dong:116
- đợt 9: `runs/arm/003b259b6f830d298aee6b380471564fa37d9e222c6552d383a4138217e36dbf_20261027105716` — cờ sar_thieu_dong:116
- đợt 11: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027112413` — mất đuôi strace; sar hỏng
- đợt 16: `runs/arm/00a104aef2ead69ce77eb3170c8bb8e272d8637f7ee3e7014df64b104c8536c7_20261027123945` — cờ sar_thieu_dong:118
- đợt 17: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027124744` — mất đuôi strace; sar hỏng
- đợt 18: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027130432` — mất đuôi strace; sar hỏng
- đợt 20: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027141557` — mất đuôi strace; sar hỏng
- đợt 27: `runs/mips/ed6baf485cde6e94caa8326b91d323dbc53af58e954520ee55fed80b044c1985_20261027173745` — mất đuôi strace; sar hỏng
