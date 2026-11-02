# Bộ 300 + 40 lành tính theo cấu hình D18 / D20, Ubuntu bật mới (2/11)

## 1. Mục đích

- Lượt xác nhận cấu hình chốt trên bộ 300 (75 mã độc / chip, phân tầng theo họ, `set300_20261027/hashes300.txt`).
- Bản xuất mới cho Tâm (`outputs/results/sandbox/20261102/`): lành tính và mã độc trong cùng khung giờ, giống dạng 20261029. Tâm cần bản này để kiểm giả thuyết "ARM bị báo nhầm vì có hàng xóm".

## 2. Điều kiện

- **Cấu hình D18 / D20:**
  - DNS6 cho mọi chip.
  - Hàng xóm chỉ bật ở MIPS / MIPSEL.
  - ARM không có hàng xóm.
  - x86 chạy 1 máy, tắt `sysntpd`.
- **Trình tự:** mỗi chip chạy 10 lành tính (`dns_aaaa_20261029/benign40.txt`, cùng chương trình với đợt 29/10) rồi 75 mã độc. Các chip chạy lần lượt, chuyển đổi 1 lần ở cuối (`run_round.sh`).
- **Máy:** Ubuntu tắt hẳn rồi bật lại lúc 11:05 (luật D21). Không có lần tạm dừng nào trong suốt lượt (log VMware). Lượt chạy từ 11:11 tới 19:56, đạt 340/340.
- **Boot (trung vị, `boot_time.md`):**

| Chip | Hôm nay | Lượt trước |
|---|---|---|
| ARM | 25–26 s | DNS6 22–23 s |
| MIPS | 33–35 s | DNS6 30–35 s |
| MIPSEL | 34 s, rồi 45 s từ 15h | — |
| x86 | 38 s, rồi 45–48 s từ 17h | lượt `NTP_OFF` 36–41 s |

  Máy chậm dần về cuối ngày (laptop đang được dùng, không tạm dừng).

## 3. Kết quả (`eval_e9.md`, `eval_nosar.md`)

### Bắt Mirai (luật `any`)

| Thước | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| E9 | 75/75 | 75/75 | 75/75 | 75/75 |
| `bo100_nosar` | 70/75 | 75/75 | 75/75 | 73/75 |

- Tổng theo thước `bo100_nosar`: 293/300.

### Lành tính bị báo nhầm

| Thước | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| E9 | 10/10 | 10/10 | 8/10 | 10/10 |
| `bo100_nosar` | 4/10 | 1/10 | 2/10 | 2/10 |

### Độ lệch mã độc với dataset (|Δlogit| TB, 75 hash / chip)

| Thước | Nguồn | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|---|
| E9 | sar | 2,04 | 5,31 | 6,78 | 13,12 |
| E9 / `bo100_nosar` | pcap | 3,38 | 3,56 | 4,24 | 3,34 |
| `bo100_nosar` | strace | 1,01 | 2,42 | 2,15 | 1,58 |

### So với bản xuất 29/10 (D17), cùng 10 hash mã độc / chip

| Nguồn | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| sar | 2,75 → 1,93 | 10,23 → 4,30 | 8,71 → 4,65 | 16,15 → 4,93 |
| pcap | 4,26 → 3,01 | 3,69 → 3,30 | 1,98 → 2,57 (ngang) | 6,55 → 3,55 |

- CI95 > 0 ở: sar MIPS, MIPSEL, x86; pcap ARM, x86.
- ARM sar có CI95 chạm 0. MIPSEL pcap ngang (CI95 chứa 0).
- Bản xuất mới giống dataset hơn rõ, đúng như D18 / D20 dự kiến.

### So với các lượt chỉnh cùng cấu hình, cùng hash

- **x86:**
  - So với lượt `NTP_OFF` 30–31/10 (phiên nhanh): sar 9,05 → 11,40 (CI95 [−4,77; +0,07]), pcap ngang.
  - So với lượt chạy lại lần 3 (phiên chậm): sar 17,41 → 11,40 (+6,0). Bật mới Ubuntu đưa x86 về gần phiên nhanh, đúng như luật D21.
- **MIPS: lệch hơn lượt DNS6 29/10 dù cùng cấu hình và cùng tốc độ boot:**
  - sar 3,25 → 5,98
  - pcap 2,08 → 3,85
  - strace bo100 0,83 → 2,61
  - Cả 3 đều có CI95 < 0.
  - Mức này vẫn gần dataset hơn trước DNS6 ở sar (7,49), nhưng mức lợi của DNS6 ở MIPS (D18) chỉ to ngang chênh lệch giữa 2 phiên này.
  - **Nghi:** với 75 mã độc / chip, hàng xóm chép gói của những mẫu khác chạy cùng lúc, nên lượng gói lạ lọt vào mỗi lượt khác lượt DNS6 (37 mẫu). Chưa kiểm.
- **MIPSEL, ARM:** gần như ngang lượt DNS6. Riêng pcap MIPSEL 2,19 → 3,12 (CI95 vừa < 0).

### Giả thuyết ARM của Tâm (bỏ hàng xóm làm giảm báo nhầm ARM)

- Thước `bo100_nosar`, cùng 10 chương trình: 29/10 (có hàng xóm) 4/10 → 2/11 (không hàng xóm) 4/10. 2 chương trình mới bị báo, 2 chương trình hết bị báo.
- **Không ủng hộ giả thuyết:** báo nhầm ARM không đến từ hàng xóm.
- Theo E9: 10/10 ở cả 2 đợt.

### Lành tính 4 chip theo `bo100_nosar`

- 29/10 → 2/11: 5/40 → 9/40 (6 mới bị báo, 2 hết bị báo).
- Lượt DNS6 29/10 là 11/40. Cùng hướng với nhận xét ở `ruler_nosar_20261102` (DNS6 có thể làm lành tính giống Mirai hơn), nhưng mẫu vẫn nhỏ.

## 4. Kết luận

1. **Bản xuất 20261102 dùng được làm bộ đánh giá ngoài** theo cấu hình chốt:
   - Mã độc giống dataset hơn rõ so với 20261029 (sar giảm 2–3 lần ở MIPS / MIPSEL / x86).
   - Bắt Mirai: 300/300 theo E9, 293/300 theo luật không sar của Tâm.
2. **Nhiễu giữa 2 phiên của MIPS** (~2–3 ở sar / pcap) lớn ngang mức các núm D18 đã chỉnh. Từ nay một quyết định ở MIPS cần thấy được qua 2 phiên.
3. **Bỏ hàng xóm ở ARM không giảm báo nhầm lành tính.** Giả thuyết ARM của Tâm không đứng; báo nhầm ARM nằm ở chỗ khác (chương trình lành tính, hoặc lối tắt chưa biết).

## 5. Tái lập

```bash
tmux new -d -s sbxrun 'bash run_round.sh'                                                    # Ubuntu bật mới, ~8,8 h
ssh <ubuntu> 'python3 - ~/sandbox_var sample benign' < ../dataset_compare_20261026/export_runs.py   # lọc started ≥ 2026-11-02T11:00
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "s300_arm=silent+resp-4635c3+dns6+q62+hw8x2" "s300_mips=silent+resp-443482+nb-9eb7bc+dns6+q62+hw8x3" "s300_mipsel=silent+resp-6049c2+nb-81e7e8+dns6+q62+hw8x3" "s300_x86=silent+resp-ba7666+dns6+ntpoff+q62+hw8x1" + 4 nhóm lành tính (tiền tố model-claude-haiku-5-5+)
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py s300.parquet s300_<chip>=<groups>/s300_<chip> s300_<chip>_benign=<groups>/s300_<chip>_benign:benign …
E9_BUNDLE=../../../../outputs/models/shortcut/bo100_nosar python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py s300_nosar.parquet <như trên> d29_<chip>_malware_…=<20261029/runs/…>
# gộp với r8_out (E9) / nosar_out (ruler_nosar_20261102), bỏ dòng ds trùng
python -I -X utf8 evaluate.py <e9_all_out.parquet> ../../../../outputs/models/stream/bundle_mirai.pkl strace,sar,pcap > eval_e9.md
python -I -X utf8 evaluate.py <nosar_all_out.parquet> ../../../../outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl strace,pcap > eval_nosar.md
for c in arm mips mipsel x86; do ssh <ubuntu> "python3 - ~/sandbox_var $c 20261102" < ../ntp_x86_20261030/boot_time.py; done > boot_time.md
python -I -X utf8 ../responder_20261027/export_for_tam.py <kéo về> runs_20261102.txt ../../../../outputs/results/sandbox/20261102 "arm|benign=arm_benign" … (8 thư mục)
```
