# Dữ liệu sandbox 3/11: chạy sống luật không sar (D19), bộ 29/10, cấu hình D18 / D20

Bản này dành cho Tâm: **luồng sống** (`edge.ndjson`, giờ Ubuntu `t_host`) để đo lại thời gian phát hiện, kèm features
cùng lượt để phát lại / chấm như 20261102.

**Đọc trước 3 điều:**

1. **Chỉ để đánh giá ngoài** (D16): không train / fine-tune, không trỏ `DATASET_ROOT` vào đây. Không có hash test.
2. **Bộ = bộ 29/10** (40 lành tính + 10 mã độc / chip, đúng hash `sandbox_live_20261029`), mỗi chip lành tính rồi mã độc
   liền nhau, Ubuntu bật mới (D21), đọc RAM máy IoT (tập `+rt`).
3. Lành tính lệch lớp Benign của dataset chủ yếu do chương trình (như 20261029 mục 5).

## 1. Nội dung

| Thư mục | Giờ 3/11 | Số máy | Hash |
|---|---|---|---|
| `arm_benign` / `arm_malware` | 11:14–11:27 / 11:29–11:42 | 2, không hàng xóm | 10 / 10 (Mirai 10) |
| `mips_benign_nb` / `mips_malware_nb` | 11:45–11:54 / 11:57–12:06 | 3 + hàng xóm | 10 / 10 (Mirai 9) |
| `mipsel_benign_nb` / `mipsel_malware_nb` | 12:09–12:18 / 12:20–12:31 | 3 + hàng xóm | 10 / 10 (Mirai 9) |
| `x86_benign_1vm` / `x86_malware_1vm` | 12:33–12:59 / 13:01–13:28 | 1, tắt `sysntpd` | 10 / 10 (Mirai 9) |

- `runs/<thư mục>/<chip>/`, `runs.csv`, `run_json/`: cùng dạng 20261102.
- `live/<thư mục>/<lượt>.edge.ndjson.gz`: luồng NDJSON v1 gửi sống (`emu/sandbox/cli/edge_ndjson.py`), gzip. `<lượt>` = cột
  `run` của `runs.csv`. Giải nén rồi đưa thẳng vào `live.py <file>` được.
- `live/live_20261103_111349.jsonl`: mọi lần chấm của `live.py --task mirai --model-dir outputs/models/shortcut/bo100_nosar`
  lúc chạy sống.
- **Lưu ý:** 2 lượt đầu (`f301ff58`, `909080a9` ở `arm_benign`) có `run_start.read = "disk"` do lỗi nhãn (đã sửa giữa đợt);
  thực tế đọc RAM (`run.json` → `realtime.read = ram`).

## 2. Kết quả sống tóm tắt

- Lành tính báo nhầm (any): 10/40 (ARM 8, x86 2, MIPS / MIPSEL 0). Mirai: 36/37, trung vị 4,8 s, ≤ 10 s 25/37.
- Phát lại chính các lượt này bằng `exp_sandbox_live.py`: báo động khớp sống 80/80 ở cả 3 luật; sống muộn hơn trung vị 0,9 s.
- ARM chậm hơn phiên 29/10 (pcap đầu 5,8 → 14,0 s) và báo nhầm nhiều hơn (4 → 8 / 10); nghi do bỏ hàng xóm (D18) và phiên.
- Theo hash: 5/5 chương trình lành tính báo nhầm ở 29/10 báo lại, thêm 5 (ARM 4, x86 1). Thêm phiên 2/11 (9/40): chỉ 3
  chương trình bị báo cả 3 phiên, 9 chỉ 1 phiên → phần lớn đổi theo phiên (`emu/sandbox/experiments/figures_20261104/`).
- `exp_sandbox_live.py` nhận lành tính theo `_benign_` nên bỏ sót `arm_benign` (cả bản 20261102).

Chi tiết: [`emu/sandbox/experiments/live_nosar_20261103/README.md`](../../../../emu/sandbox/experiments/live_nosar_20261103/README.md).

## 3. Chất lượng

80/80 `status = done`, `guest_damaged = 0`, `recovered_from_disk = 0`, không `sar_error`, `t_exec_host` đủ.
sar thiếu cuối: `mips_malware_nb` `0285af50` (85 dòng), `mipsel_malware_nb` `001b26c1` (92), `047a8a4f` (93); 11 lượt
115–118 dòng.
