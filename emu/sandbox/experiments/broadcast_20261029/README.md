# Lượt 2: hàng xóm chép thêm khung quảng bá / multicast (29–30/10)

Đổi 1 thứ trên nền lượt 1 (DNS6 + hàng xóm unicast): `NB_BCAST=1` — `neighbors.py --bcast` chép mọi khung quảng bá /
multicast (DHCP Discover, ARP, MLD) của mỗi máy sang mọi máy cùng chip, nguyên khung. x86 gộp: 1 máy → 3 máy + hàng
xóm + quảng bá. Lý do: điều tra C4 (pcap `DHCP` sandbox ½–¼ dataset, sar `rxmcst` 0 vs 3,2).

**Kết luận: bỏ quảng bá.** Mã độc lệch dataset nặng hơn mọi cấu hình MIPS / MIPSEL từng chạy; lượt 3 ARM (tắt unicast,
giữ quảng bá) mất lý do → thay bằng x86 3 máy + hàng xóm + DNS6 không quảng bá (`../x86_nb_20261030/`).

## Chạy

`run_round.sh`, 22:00 29/10 – 01:37 30/10, cùng hash lượt 1 (`../dns_aaaa_20261029/malware.txt`, `benign40.txt`).
159 / 159 đạt; sau đợt `responder.conf` không còn dòng thử, `SLOTS_X86=3`. Bộ chép: lượng bản chép vào mỗi máy như lượt 1
(MIPS ~20 000 / máy / lần chạy) — không có bão gói; khung quảng bá thêm ~80 DHCP Discover / lượt.

## Kết quả (`compare.md`, thước đầu ra E9 cùng hash)

| chip | sar mirai: set160 / nb1 / nb2 / DNS6 / **+quảng bá** | pcap mirai: DNS6 → +quảng bá | Mirai % sar DNS6 → +qb |
|---|---|---|---|
| ARM | 1,69 / 2,17 / 2,06 / 2,47 / **3,85** | 3,75 → 3,70 | 100 → 100 |
| MIPS | 9,37 / 9,76 / 7,35 / 3,31 / **13,38** | 2,08 → 5,00 | 98 → 71 |
| MIPSEL | 8,70 / 7,13 / 6,88 / 4,48 / **12,20** | 2,19 → 3,97 | 99 → 71 |

Cột xấu đi (MIPS / MIPSEL): `cswch` 719 → 424 (ds 798), `ldavg_5` 0,24 → 0,52 (ds 0,21), `softnet_1_total`, `tcpsck`,
`ip_idel`, pcap `Telnet`, `IAT`. Nhiễu chạy lại sar 1,4–3,7 → vượt xa. Cơ chế chưa rõ (máy nhận không trả lời DHCP;
cảnh báo `br-lan ... own address` có cả ở lượt 1 vì mọi máy chung MAC) — không đào tiếp vì kết luận theo đầu ra mô hình.

x86 (20 hash), sar / pcap mirai: 1 máy 13,03 / 5,22; 3 máy + hàng xóm 14,48 / 3,16; 1 máy DNS6 10,14 / 4,89;
3 máy + hàng xóm + quảng bá + DNS6 17,53 / 3,63 → chờ lượt 3.

Lành tính lại tốt lên (x86 pcap gọi Mirai 80 → 7 %, MIPSEL 48 → 10 %): quảng bá đẩy sar về phía `ldavg` cao — giống
Benign dataset (lối tắt, `../dns_aaaa_20261029/` mục 3). Không dùng để chọn cấu hình: so cặp mã độc là thước chính.

## Tái lập

Như lượt 1 (`../dns_aaaa_20261029/README.md`), nhóm `bc_<chip>` = tập `…+nb-<mã +bc>+dns6+…` chạy từ 22:00 29/10:
`round_compare.py r2.parquet arm:dns6_arm,bc_arm … x86:x86_set160_1vm,x86_3vm_nb_day,dns6_x86,bc_x86 …`.
