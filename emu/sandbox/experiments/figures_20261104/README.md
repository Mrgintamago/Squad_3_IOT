# Hình sandbox cho quyển ĐATN (4/11)

Vẽ lại từ số đã có trong repo, không chạy mẫu mới. Ra `outputs/figures/sandbox/`.

```bash
python -I -X utf8 emu/sandbox/experiments/figures_20261104/make_figures.py      # từ gốc repo, cần matplotlib, duckdb, scipy
```

| Hình | Nội dung | Số lấy từ | Dùng cho |
|---|---|---|---|
| `sandbox_arch.png` | Kiến trúc sandbox hiện tại: VM Ubuntu trên VMware, số máy theo chip, mạng giả, bộ đọc RAM, NDJSON, đường hầm, máy biên `live.py` (16 mô hình LightGBM theo tầm, không sar, báo động kèm nhãn gốc / nhãn web; dashboard tự mở) | Vẽ từ mục 3 của `DATN_build_ban_day_du/diagrams.py` (ngoài repo); bản trong repo (8/11) thêm trạng thái dashboard / mô hình / nhãn, bản trong ĐATN chỉ sửa ô quy trình gốc (đọc log từ đĩa ảo); bản 23/10 cũ: `img/sandbox_arch_20261023.png` | Mục 2.7 |
| `dlogit_steps.png` | \|Δlogit\| sandbox ↔ dataset giảm bao nhiêu ở mỗi quyết định D18 / D20, CI95, theo nguồn; kèm nhiễu chạy lại | `ruler_nosar_20261102/paired_e9.md` (sar), `paired_nosar.md` (strace sau 119 dòng, pcap) | Kết quả hiệu chỉnh Phần I |
| `hist_vs_dataset.png` | Histogram chồng sandbox (bộ 300, 20261102) với dataset cùng hash, 6 cột E9 dựa nhiều, KS-D | `outputs/results/sandbox/20261102/runs/*_malware*` + dataset (phần E9 nhìn: sar 120 s, pcap 50 cửa sổ) | So phân phối |
| `live_time_to_alarm.png` | Chạy sống 3/11: tỉ lệ lần chạy đã có báo động theo giây (giờ Ubuntu), Mirai / lành tính, theo chip | `outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl` | Phát hiện thời gian thực |
| `benign_by_hash.png` | Lành tính bị báo nhầm theo chương trình qua 3 phiên (29/10, 2/11, 3/11) | `sandbox_live_20261029_runs.csv` (Tâm), `replay_benign_20261102_runs.csv`, live 3/11 | Báo nhầm, review D19 |

- `replay_benign_20261102_runs.csv`: phát lại 40 lành tính bản 20261102 bằng `src/realtime/exp_sandbox_live.py` (bản
  chép đổi tên thư mục thành `<x>_x` vì script nhận lành tính theo `_benign_`). Kết quả 9/40 (ARM 4, MIPS 1, MIPSEL 2,
  x86 2), khớp cách đếm gần đúng ở `set300_d18_20261102/` (không sar 9/40).
- Màu: bảng mặc định của skill dataviz (4 ô đầu, đã kiểm `validate_palette.js`); ARM / MIPS / MIPSEL / x86 giữ màu cố
  định ở mọi hình. Vàng / xanh ngọc tương phản thấp nên có nhãn trực tiếp ở đầu đường.
- `hist_vs_dataset.png`: Telnet / TCP là tỉ lệ gói trong cửa sổ 10 gói (bước 0,1); KS-D tính trên giá trị gốc.
- `live_time_to_alarm.png`: các bước nhảy ở ~127–133 s là lần chấm lúc kết thúc lượt.
