# Dataset có lưu lượng tấn công không?

## arm: 3619 hash mã độc, ngưỡng Rate = p99 sandbox = 355,449 gói/s (6894 cửa sổ sandbox, 70 lượt)

- Hash có ≥ 10 cửa sổ kiểu flood: **0 / 3619 (0.0 %)** (UDP 0, TCP không SYN 0); cửa sổ flood = 0.04 % mọi cửa sổ dataset.
- Sandbox: cửa sổ kiểu flood 0.94 % (theo định nghĩa ≤ 1 % vì ngưỡng là p99).

| hash | họ | dataset: cửa sổ / flood / Rate max | sandbox mới nhất: cửa sổ / flood / Rate max |
|---|---|---|---|
| 2e3a8f45 | Agent | 26 / 0 / 4 | 4 / 0 / 0 |
| 11573492 | DarkNexus | 33 / 0 / 482 | 7 / 0 / 2 |
| 60ff52e6 | Gafgyt | 164 / 0 / 534 | 4 / 0 / 0 |
| 003b259b | Mirai | 407 / 0 / 570 | 274 / 0 / 3,021 |
| 0089159f | Mirai | 28 / 0 / 5 | 5 / 0 / 1 |
| 0097031e | Mirai | 216 / 0 / 317 | 176 / 3 / 358,488 |
| 00a104ae | Mirai | 28 / 1 / 493,448 | 9 / 0 / 1 |
| 00e97073 | Mirai | 452 / 0 / 29,938 | 317 / 11 / 371,177 |
| 00ed53ce | Mirai | 360 / 0 / 98 | 258 / 0 / inf |
| 0112075f | Mirai | 25 / 0 / 5 | 17 / 6 / 384,799 |

## mips: 2092 hash mã độc, ngưỡng Rate = p99 sandbox = 824 gói/s (13814 cửa sổ sandbox, 100 lượt)

- Hash có ≥ 10 cửa sổ kiểu flood: **39 / 2092 (1.9 %)** (UDP 0, TCP không SYN 39); cửa sổ flood = 0.20 % mọi cửa sổ dataset.
- Theo họ: Mirai 29/1616, Unknown 8/401, DarkNexus 1/44, Gafgyt 1/29
- Sandbox: cửa sổ kiểu flood 0.49 % (theo định nghĩa ≤ 1 % vì ngưỡng là p99).

| hash | họ | dataset: cửa sổ / flood / Rate max | sandbox mới nhất: cửa sổ / flood / Rate max |
|---|---|---|---|
| 17d271ba | DarkNexus | 63 / 0 / 58 | 19 / 0 / 4 |
| 29071bfc | Gafgyt | 776 / 0 / 134,865 | 507 / 0 / 13,605 |
| ed6baf48 | Generic | 823 / 5 / 27,468 | 227 / 0 / 127 |
| 012268e3 | Mirai | 200 / 0 / 1,801 | 16 / 0 / 10,525 |
| 01f83c57 | Mirai | 340 / 0 / 1,424 | 167 / 0 / 46 |
| 02411bd0 | Mirai | 326 / 0 / 11,379 | 168 / 0 / 43 |
| 0285af50 | Mirai | 534 / 0 / 1,886 | 209 / 0 / 58 |
| 03102e9e | Mirai | 432 / 1 / 28,650 | 213 / 1 / 1,564 |
| 03ac5b69 | Mirai | 477 / 15 / inf | 171 / 3 / 332,881 |
| 03ae9126 | Mirai | 168 / 0 / 1,977 | 29 / 3 / 175,494 |


## Kết luận (27/10 17:45)

- `Rate` của dataset không dùng được làm thước flood (có `inf`, hàng trăm nghìn gói/s: tính bằng 1 / khoảng cách gói).
  Phần chắc: **0 hash có cửa sổ toàn UDP (không DNS) tốc độ cao** ở cả ARM lẫn MIPS → dataset **không có flood do C2 ra
  lệnh**, chỉ có quét. "TCP nhanh không phải SYN" 1,9 % hash MIPS, rải mọi họ → giống phiên Telnet hơn tấn công.
- **Mirai (96 %)**: dataset và sandbox cùng kiểu (quét Telnet bằng SYN); khác ở phía mạng trả về (dataset ICMP 5–9 %
  cửa sổ vs sandbox 0, ACK / RST cao hơn, TTL cao hơn) → môi trường, **không cần dịch ngược sâu**.
- **Họ hiếm chỉ chạy khi C2 sống**: Gafgyt ARM `60ff52e6` trong dataset quét Telnet (164 cửa sổ: TCP 0,84, SYN 0,83,
  Telnet 0,76), trong sandbox **không quét gì** (4 cửa sổ UDP khởi động); DarkNexus / Agent cũng gần im lặng. Khớp dịch
  ngược tĩnh (module chạy theo lệnh C2): ở CIC C2 còn sống, ở sandbox IP C2 bị RST / im lặng. → dịch ngược **có mục tiêu**
  giao thức C2 (Gafgyt dạng chữ, đã có mô tả công khai) để responder giả C2 cho đúng IP C2 — ưu tiên thấp (~4 % dataset).
