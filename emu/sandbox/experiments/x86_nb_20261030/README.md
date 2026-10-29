# Lượt 3: x86 3 máy + hàng xóm + DNS6, không quảng bá (30/10)

Lượt này thay lượt "ARM tắt unicast, giữ quảng bá": quảng bá đã bỏ ở lượt 2, và ARM không hàng xóm đã có số ở bộ 160.
Đây là ô còn thiếu để chốt x86: 3 máy như CIC + hàng xóm (`NB_X86` 0,944) + DNS6, không quảng bá. Dùng 20 mã độc + 10
lành tính x86 của lượt 1 / 2.

**Kết luận: x86 giữ 1 máy, không hàng xóm, thêm DNS6** (D18).

## Chạy

`run_round.sh`, 01:46–02:27 30/10: 30 / 30 đạt, `responder.conf` trả lại, `SLOTS_X86=3`.

## Kết quả (`compare.md`, 20 hash, \|Δlogit\| `mirai`)

| x86 | sar | Mirai % sar | pcap | Mirai % pcap |
|---|---|---|---|---|
| 1 máy (bộ 160, 28/10) | 13,03 | 77 | 5,22 | 73 |
| 3 máy (29/10) | 18,89 | 56 | 6,65 | 72 |
| 3 máy + hàng xóm (29/10) | 14,48 | 65 | 3,16 | 92 |
| **1 máy + DNS6 (lượt 1)** | **10,14** | **83** | 4,89 | 79 |
| 3 máy + hàng xóm + quảng bá + DNS6 (lượt 2) | 17,53 | 56 | 3,63 | 92 |
| 3 máy + hàng xóm + DNS6 (lượt này) | 17,80 | 57 | 5,16 | 80 |

So với 1 máy + DNS6, các cột kéo lệch là:
- sar `kernel_file_nr` 224 → 256 (ds 224);
- sar `ldavg_5` 0,23 → 0,44 (ds 0,18);
- sar `proc`, `tcpsck`;
- pcap `DNS` 0 → 0,30 (ds 0).

Nguyên nhân: chạy 3 máy làm máy x86 chậm (tốc độ 0,38–0,51 so với dataset, điều tra C3), nên `sysntpd` khởi động
ngay trong cửa sổ đo. Ví dụ pcap hash `038d442e`:
- 1 máy + DNS6: 0 truy vấn NTP;
- 3 máy + DNS6: 28 truy vấn NTP + 12 gói NTP, dù AAAA vẫn trả NOERROR.

Mã độc x86 trong dataset giống trường hợp 1 máy (DNS 0, `file_nr` 224).

Lành tính 3 máy + hàng xóm + DNS6 bị gọi Mirai ít hơn: sar / pcap 36 / 13 %, so với 100 / 80 % ở 1 máy + DNS6. Đó là do
lối tắt NTP của Benign dataset, nên không dùng để chọn cấu hình.

## Tái lập

Như lượt 1. Nhóm `nbd_x86` là tập `silent+resp-ba7666+nb-51d0e4+dns6+q62+hw8x3`:
`round_compare.py r3.parquet x86:x86_set160_1vm,x86_3vm_day,x86_3vm_nb_day,dns6_x86,bc_x86,nbd_x86 …`.
