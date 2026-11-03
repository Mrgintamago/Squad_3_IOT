# Dữ liệu sandbox 2/11: bộ 300 + 40 lành tính cùng khung giờ, cấu hình Phần I D18 / D20

Bản này dành cho pipeline mô hình (Tâm): đo **báo nhầm trên lành tính** và **mức nhận ra mã độc** khi dữ liệu chạy qua sandbox.

Bản này thay 20261029 làm bản xuất theo cấu hình chốt. Khác 20261029 ở 3 điểm:
- **Cấu hình** theo D18 / D20:
  - DNS6 cho mọi chip.
  - ARM bỏ hàng xóm.
  - x86 tắt `sysntpd`.
- **Bộ mã độc** là bộ 300 (75 / chip) thay vì 10 / chip. 10 hash / chip của 20261029 nằm trong bộ 300 này, nên so cặp được.
- **Máy:** Ubuntu được bật mới trước lượt (D21).

**Đọc trước 3 điều:**

1. **Chỉ để đánh giá ngoài** (D16): không train / fine-tune, không trỏ `DATASET_ROOT` vào đây. Không có hash test của `split_offline.json`.
2. **Mỗi chip chạy 10 lành tính rồi 75 mã độc liền nhau**, cùng cấu hình và cùng máy chủ. Lành tính là cùng 10 chương trình / chip như 20261029.
3. **Lành tính lệch lớp Benign của dataset chủ yếu do chương trình** (LLM khác GPT-4.1-mini của CIC), như đã nói ở 20261029 mục 5. Báo nhầm trên các thư mục `*_benign*` không đổ cho sandbox được.

## 1. Dùng nhanh

Bố cục và cách đọc giống hệt 20261029 (mục 1 của README đó). Chỉ cần đổi đường dẫn:

```python
from src.offline.exp_shift import _load_root
base, pre = _load_root("outputs/results/sandbox/20261102/runs/arm_benign")
```

## 2. Nội dung

| Thư mục | Giờ 2/11 | Số máy cùng lúc | Họ | Hash mã độc train / val |
|---|---|---|---|---|
| `arm_benign` / `arm_malware` | 11:12–11:23 / 11:26–13:02 | 2 | Benign 10 / Mirai 72, DarkNexus 2, Generic 1 | 62 / 13 |
| `mips_benign_nb` / `mips_malware_nb` | 13:04–13:12 / 13:15–14:22 | 3 | Benign 10 / Mirai 72, DarkNexus 2, Gafgyt 1 | 61 / 14 |
| `mipsel_benign_nb` / `mipsel_malware_nb` | 14:25–14:32 / 14:35–15:47 | 3 | Benign 10 / Mirai 72, DarkNexus 2, Gafgyt 1 | 60 / 15 |
| `x86_benign_1vm` / `x86_malware_1vm` | 15:50–16:14 / 16:17–19:53 | 1 | Benign 10 / Mirai 72, DarkNexus 2, Gafgyt 1 | 64 / 11 |

- Tên thư mục ARM không có `_nb` vì ARM không có hàng xóm.
- Mỗi hash 1 lượt.
- `runs.csv` và `run_json/` có cùng dạng với 20261029.

## 3. Điều kiện chạy

| | ARM | MIPS / MIPSEL | x86 |
|---|---|---|---|
| Mạng | Im lặng + responder, DNS AAAA trả NODATA (DNS6), cô lập hoàn toàn | Như ARM | Như ARM |
| Máy hàng xóm | **Không** (D18) | **Có**, xác suất MIPS 0,322 / MIPSEL 0,225 | **Không** |
| NTP trong máy IoT | như CIC | như CIC | **tắt `sysntpd` trước khi đo** (D20) |
| Chung | QEMU 6.2 / tshark 3.6, 8 vCPU, không realtime, mỗi mẫu 1 máy sạch | | |

Tên tập trong `run.json` / `runs.csv` (`convert.subset`): có thêm `+dns6`, và x86 có `+ntpoff`. Giải thích tên tập: [`docs/sandbox/03_data_for_tam.md`](../../../../docs/sandbox/03_data_for_tam.md) mục 2.

## 4. Độ giống dataset và kết quả chấm sơ bộ

Chi tiết ở [`emu/sandbox/experiments/set300_d18_20261102/README.md`](../../../../emu/sandbox/experiments/set300_d18_20261102/README.md). Tóm tắt:

### Báo động theo chip và nguồn

- Cách đếm gần đúng: π nhỏ nhất ≤ α của nguồn. `any` dùng α_any. Cách này khớp E11 ở đợt 29/10 (39/40, 5/40).
- Mirai: chỉ tính họ Mirai, 72 hash / chip. 3 hash / chip thuộc họ khác thì cả 2 thước đều gọi là Mirai.
- Thước không sar chỉ chấm strace được ở hash chạy quá 119 syscall: ARM 27, MIPS 64, MIPSEL 65, x86 58 trên 72.

| Chip | E9 strace / sar / pcap / **any**: Mirai bắt | Lành tính báo nhầm | Không sar strace / pcap / **any**: Mirai bắt | Lành tính báo nhầm |
|---|---|---|---|---|
| ARM | 72 / 72 / 69 / **72** | 10 / 10 / 10 / **10** | 27 / 69 / **67** | 6 / 10 / **4** |
| MIPS | 72 / 69 / 72 / **72** | 3 / 10 / 6 / **10** | 64 / 72 / **72** | 0 / 6 / **1** |
| MIPSEL | 72 / 69 / 72 / **72** | 3 / 10 / 8 / **8** | 65 / 72 / **72** | 0 / 8 / **2** |
| x86 | 72 / 71 / 70 / **72** | 3 / 10 / 8 / **10** | 58 / 70 / **70** | 2 / 8 / **2** |
| **Tổng** | **288/288** | **38/40** | **281/288** | **9/40** |

- **Theo E9, lành tính bị báo nhầm gần hết là vì sar:** luật sar báo nhầm 10/10 ở mọi chip.
- **ARM:** luật pcap đã báo nhầm 10/10 ở cả 2 thước.
- **Thời điểm báo động đầu tiên** (trung vị, trên Mirai):
  - strace: 1–2 syscall.
  - sar: 1 s, riêng x86 là 10 s.
  - pcap: 1 cửa sổ, riêng ARM là 5 cửa sổ.

### Độ lệch mã độc với dataset (|Δlogit| TB [CI95], 75 hash / chip)

| Nguồn | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| sar (E9) | 2,04 [1,81; 2,27] | 5,31 [4,58; 6,04] | 6,78 [5,79; 7,76] | 13,12 [11,73; 14,51] |
| pcap | 3,38 [2,91; 3,86] | 3,56 [2,98; 4,14] | 4,24 [3,60; 4,88] | 3,34 [2,84; 3,83] |
| strace sau 119 dòng (không sar) | 1,01 [0,51; 1,52] | 2,42 [1,41; 3,43] | 2,15 [1,31; 2,99] | 1,58 [0,96; 2,20] |

### So với 20261029, cùng 10 hash mã độc / chip (E9; KS-D 15 cột kiểm chéo)

| Nguồn | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| sar E9 | 2,75 → 1,93 | 10,23 → 4,30 | 8,71 → 4,65 | 16,15 → 4,93 |
| sar KS-D | 0,057 → 0,053 | 0,134 → 0,110 | 0,162 → 0,125 | 0,193 → 0,163 |
| pcap E9 | 4,26 → 3,01 | 3,69 → 3,30 | 1,98 → 2,57 | 6,55 → 3,55 |
| pcap KS-D | 0,380 → 0,348 | 0,292 → 0,472 | 0,252 → 0,373 | 0,247 → 0,294 |

- **sar gần dataset hơn ở mọi chip, cả 2 thước cùng thấy.**
  - Cột đổi nhiều nhất là `queue_ldavg` (tải trong máy IoT).
  - Một phần mức giảm là do máy nhanh hơn: bản 29/10 chạy lúc máy chậm.
- **pcap MIPS / MIPSEL / x86 theo KS xa hơn:** gói TCP / SYN / Telnet nhiều hơn dataset. Riêng x86 hết DNS lặp (`DNS` 0,49 → 0,01).

### Giả thuyết ARM (bỏ hàng xóm làm giảm báo nhầm)

- Cùng 10 chương trình ARM: 29/10 có hàng xóm → 2/11 không hàng xóm.
  - Thước không sar: 4/10 → 4/10 (2 mới bị báo, 2 hết bị báo).
  - E9: 10/10 → 10/10.
- **Không ủng hộ giả thuyết.** Báo nhầm nằm ở pcap / strace của chính chương trình lành tính.

## 5. Chất lượng

340/340 lượt `status = done`, `guest_damaged = 0`, `recovered_from_disk = 0`. Cần biết:

| Thư mục | Hash | Vấn đề | Ảnh hưởng |
|---|---|---|---|
| `mips_malware_nb` | `04520f8b`, `10350769`, `18da3357` | `sar_error`: sadf 12.7.9 không đọc được `sar.out` (sysstat 12.7.5 trong máy IoT); strace có đuôi byte rỗng, đã cắt | **Không có dòng sar**; strace / pcap đủ |
| `mipsel_malware_nb` | `0199a9ee` (như 20261029), `156e95aa`, `1bc22b2c` | Như trên | Như trên |
| `x86_malware_1vm` | `1c9730d3` | Như trên | Như trên |
| `x86_malware_1vm` | `1b6b0675` | sar 70 dòng | Thiếu 50 s cuối |
| `arm_benign` | `f301ff58`, `a4c6674e` | sar 105 / 117 dòng | Thiếu vài giây cuối |
| `arm_malware`, `x86_malware_1vm` | `1927e229`, `09cabf69`, `0b184ae2`, `0e7839cb`, `194d4510` | sar 116–118 dòng | Như trên |

- Khi ghép 3 nguồn theo `Hash`: 7 hash mã độc thiếu nguồn sar.

### Tốc độ máy IoT (boot, trung vị)

| Chip | Boot | Lượt nhanh trước đây |
|---|---|---|
| ARM | 25–26 s | 22–24 s |
| MIPS | 33–35 s | 30–38 s |
| MIPSEL | 34 s, rồi 45 s từ 15h | 33–41 s |
| x86 | 38 s, rồi 45–48 s từ 17h | 36–41 s |

- Không có lần tạm dừng VMware. Máy chậm dần về cuối ngày.
- Lành tính và mã độc của từng chip chạy liền nhau, nên so 2 nhóm trong cùng chip vẫn công bằng.

## 6. Tái lập

- Chạy, phân tích, xuất: mục "Tái lập" của [`set300_d18_20261102/README.md`](../../../../emu/sandbox/experiments/set300_d18_20261102/README.md).
- Khung giờ từng thư mục: `set300_d18_20261102/runs_20261102.txt`.
- Quyết định liên quan: `docs/DECISIONS.md` D16, D18, D20, D21.
