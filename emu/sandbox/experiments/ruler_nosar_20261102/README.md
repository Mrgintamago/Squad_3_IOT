# Thước 2: chấm lại D18 / D20 bằng mô hình không thấy lối tắt (`bo100_nosar`), 2/11

## 1. Vì sao

- **Vấn đề Tâm nêu ngày 1/11:** E9 dựa nhiều vào lối tắt của đợt thu CIC (syscall khởi động, sar đĩa / filesystem, dấu NTP). Nếu chỉnh sandbox cho đầu ra E9 giống CIC (thước D21), có thể sandbox chỉ chép lại dấu vết đợt thu chứ không giống hành vi mã độc hơn.
- **Đề xuất:** đo lại bằng mô hình không thấy các lối tắt đã biết. Quyết định nào vẫn có lợi theo thước này thì mới giữ.
- **Thước 2:** bundle `outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl` (E11, D19 của Tâm).
  - Bài `mirai`.
  - strace bỏ 119 dòng đầu (`strace_start`).
  - pcap như E9.
  - Không có sar.

## 2. Cách làm

- **Đổi `e9_contrib.py`** (`dataset_audit_20261029/`): thêm `E9_BUNDLE=<thư mục>`. Khi đặt biến này:
  - Chỉ chấm bài `mirai`.
  - Chỉ dùng các nguồn mà bundle có.
  - Đọc strace từ dòng `strace_start` (cả phía sandbox lẫn dataset).
  - Không đặt biến thì chạy như cũ.
- **Chấm lại dữ liệu cũ, không chạy mẫu mới.** Gồm mọi nhóm của các lượt D18 / D20 (`groups.txt`) và lành tính cùng đợt, đúng các nhóm trong `ks_cmd` của các lượt trước. Nhóm ghép giữ như cũ:
  - `x86_dns6_44` = `dns6_x86` + `more_dns6_x86`
  - `x86_base44` = `x86_set160_1vm` + `more_base_x86`
- **`paired.py`:** so cặp |Δlogit| cùng hash, mốc → mới, kèm CI95, theo đúng cách của D21.
- **`alarm.py`:** đếm lần chạy báo động theo luật `any`, gần đúng: π nhỏ nhất ≤ α_any.
- **Kiểm cách đếm:** đợt 29/10 (40 lành tính) cho E9 39/40 và `bo100_nosar` 5/40, khớp E11 của Tâm (`sb1029_*`).
- **Số hash strace ít hơn ở ARM / x86** (ARM 15/31, x86 33–34/44): các hash này có lượt chạy ngắn hơn 120 syscall, nên sau khi bỏ 119 dòng đầu thì không còn dòng nào để chấm.

## 3. Kết quả mã độc (|Δlogit| với dataset, nhỏ hơn = giống hơn)

- Mô hình pcap của bundle này trùng E9, nên số pcap giống hệt `paired_e9.md`. Thông tin mới chỉ nằm ở **strace sau khởi động**.
- Bảng đủ: `paired_nosar.md` (thước 2), `paired_e9.md` (E9: strace từ dòng 0, sar, pcap).

| Quyết định | Chip | strace bo100: mốc → mới (giảm, CI95) | pcap: mốc → mới (giảm, CI95) | Thước 2 nói |
|---|---|---|---|---|
| D18 DNS6 | MIPS | 2,93 → 0,83 (+2,10 [+0,43; +3,78]) | 3,23 → 2,08 (+1,15 [+0,52; +1,78]) | tốt hơn, giữ |
| D18 DNS6 | MIPSEL | 2,00 → 1,44 (+0,56 [−0,04; +1,17]) | 2,32 → 2,19 (ngang) | hơi tốt / ngang, giữ |
| D18 DNS6 | ARM, x86 | ngang | ngang | vô hại, giữ |
| D18 bỏ chép quảng bá | MIPS | 0,83 → 1,65 khi chép (−0,81 [−1,55; −0,08]) | 2,08 → 5,00 khi chép | chép kém hơn, bỏ đúng |
| D18 bỏ chép quảng bá | MIPSEL | 1,49 → 2,36 khi chép (−0,88 [−1,44; −0,31]) | 2,19 → 3,97 khi chép | chép kém hơn, bỏ đúng |
| D18 ARM không hàng xóm | ARM | 1,00 → 1,09 (ngang) | 3,88 → 2,81 (+1,07 [+0,08; +2,07]) | tốt hơn, giữ |
| D18 x86 1 máy (vs 3 máy + hàng xóm) | x86 | 3 máy 1,64 vs 1,18 (ngang) | ngang | thước 2 không phân biệt; bằng chứng chỉ ở sar |
| D20 `NTP_OFF` lần 1 / 2 / 3 | x86 | −0,12 / −0,01 / −0,09 (CI chứa 0) | +2,37 / +6,16 / +5,52 (CI > 0 cả 3) | tốt hơn, giữ |

- **Nhiễu chạy lại strace bo100 ở x86:** lượt 1 → 2 (khác tốc độ máy) −0,43 [−0,76; −0,10]; lượt 2 → 3 +0,11 / +0,01. Phần strace kém đi khoảng 0,1 khi tắt NTP nhỏ hơn mức nhiễu này rất nhiều.
- **Tỉ lệ bắt Mirai theo thước 2** (luật `any`):

| Nhóm | Bắt được |
|---|---|
| MIPS DNS6 | 37/37 |
| MIPSEL DNS6 | 31/31 |
| ARM DNS6 | 30/31 |
| ARM không hàng xóm | 31/31 |
| x86 DNS6 | 38/44 |
| x86 DNS6 + off, lần 1 | 42/44 |
| x86 DNS6 + off, lần 3 | 44/44 |

  Theo E9, mọi nhóm đều bắt đủ.

## 4. Lành tính (`alarm_benign_nosar.md`, `alarm_benign_e9.md`)

Cùng 40 chương trình lành tính, 10 mỗi chip. So đợt 29/10 (cấu hình D17) với lượt DNS6 (D17 + DNS6), cùng ngày 29/10:

| Chip | Thước 2: 29/10 → DNS6 | Mới báo / hết báo | E9: 29/10 → DNS6 |
|---|---|---|---|
| ARM | 4 → 5 | 2 / 1 | 10 → 9 |
| MIPS | 0 → 0 | 0 / 0 | 9 → 6 |
| MIPSEL | 0 → 2 | 2 / 0 | 10 → 9 |
| x86 | 1 → 4 | 3 / 0 | 10 → 10 |
| **Tổng** | **5 → 11** | **7 / 1** | **39 → 34** |

- **Theo thước 2, DNS6 làm lành tính bị báo nhầm nhiều hơn:** 7 chương trình mới bị báo, 1 chương trình hết bị báo. Kiểm dấu 7 vs 1 cho p ≈ 0,07: chưa chắc, mẫu nhỏ.
- **Hai đợt khác nhau cả giờ chạy** (không chỉ DNS6), và đây là lành tính tự sinh, chưa giống CIC.
- **x86 lành tính DNS6 → DNS6 + off:** 4 → 3 (2 mới báo, 3 hết báo), ngang.
- **E9 đi ngược:** báo nhầm giảm 39 → 34, vì E9 dựa vào sar.

## 5. Kết luận

1. **D18 và D20 vẫn đứng** khi đo bằng mô hình không thấy sar và syscall khởi động:
   - DNS6 có lợi ở MIPS, vô hại ở các chip khác.
   - Bỏ chép quảng bá: đúng.
   - ARM không hàng xóm: đúng.
   - `NTP_OFF` x86: pcap tốt hơn rõ cả 3 lần. strace ngang, trong nhiễu.
   - Như vậy các thay đổi này không chỉ là chép dấu vết sar của đợt thu.
2. **x86 1 máy:** thước 2 không phân biệt được với 3 máy. Vẫn giữ 1 máy (như bộ 160, đơn giản hơn), nhưng lý do giờ chỉ còn ở sar.
3. **Điểm mới cần theo dõi:** DNS6 có thể làm lành tính trông giống Mirai hơn theo strace / pcap (5 → 11/40, p ≈ 0,07). Cần kiểm lại khi có lành tính giống CIC (Tâm đề xuất). Chưa đổi D18 vì Phần I đang ưu tiên mã độc.
4. **Từ nay mỗi lượt chỉnh báo cả 2 thước** (D21):
   - E9 (3 nguồn).
   - `bo100_nosar` (strace sau khởi động + pcap).
   - Quyết định chỉ được thước E9 ủng hộ (sar) thì ghi rõ là đang dựa vào sar.

## 6. Hạn chế

- Thước 2 vẫn là một mô hình học trên CIC. Nó chỉ bỏ những lối tắt đã biết; lối tắt chưa biết thì vẫn còn.
- pcap của thước 2 trùng E9, nên mọi kết luận pcap không có thêm bằng chứng độc lập.
- Các lượt so cặp chạy ở tốc độ máy IoT khác nhau (D21, hạn chế 3), giống như với thước E9.

## 7. Chạy lại

```bash
cd emu/sandbox/experiments/ruler_nosar_20261102
E9_BUNDLE=../../../../outputs/models/shortcut/bo100_nosar python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py nosar.parquet $(cat groups.txt)   # thay <groups> / <repo>
python -I -X utf8 paired.py nosar_out.parquet strace pcap > paired_nosar.md
python -I -X utf8 paired.py <r8_out.parquet> strace sar pcap > paired_e9.md          # E9: e9_contrib.py không đặt E9_BUNDLE
python -I -X utf8 alarm.py nosar_out.parquet ../../../../outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl > alarm_benign_nosar.md
python -I -X utf8 alarm.py <r8_out.parquet> ../../../../outputs/models/stream/bundle_mirai.pkl > alarm_benign_e9.md
```
