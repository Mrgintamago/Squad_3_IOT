# Squad_3_IOT: Phát hiện và phân loại mã độc IoT (CIC-YNU-IoTMal 2026)

Đồ án tốt nghiệp nhóm A02 (Hồ Văn Tâm, Nguyễn Thị Lam Thuyên, Nguyễn Xuân Quang). Đề tài phát hiện và phân loại họ mã độc
IoT từ hành vi thực thi (lời gọi hệ thống, tài nguyên hệ thống, lưu lượng mạng) trên bốn kiến trúc ARM, MIPS, MIPSEL, x86,
theo hai hướng:

- Ngoại tuyến: tiền xử lý không rò rỉ dữ liệu, so sánh mô hình, chọn đặc trưng, giải thích bằng SHAP (`src/offline/`).
- Trực tuyến: sandbox bốn kiến trúc chạy mẫu, luồng sự kiện NDJSON tới máy biên, 16 mô hình theo mốc chấm điểm trong lúc
  mẫu đang chạy (`emu/sandbox/`, `src/realtime/`).

Báo cáo đầy đủ: `reports/BCDK_A02_v2.docx`. Số liệu trong README lấy từ báo cáo này.

## 1. Dữ liệu

### 2.1 Ba nguồn dữ liệu đặc trưng (Data Modalities)

Mỗi mẫu mã độc (định danh duy nhất qua mã băm SHA-256 `Hash`) được thực thi trong môi trường *Sandbox* và ghi nhận thành 3 nguồn dữ liệu:

| Nguồn dữ liệu | Nội dung ghi nhận | Ghi chú kỹ thuật |
|---|---|---|
| `sar.parquet` | Tài nguyên hệ thống (*System Activity Reporter*): CPU, ổ đĩa (*disk*), bộ nhớ (*memory*), ngắt hệ thống (*interrupts*)... | Nhiều bản ghi trên mỗi `Hash` theo chuỗi thời gian |
| `pcap.parquet` | Lưu lượng mạng (*Packet Capture*): cờ TCP (*TCP flags*), giao thức (Telnet...), kích thước gói tin (*packet size*) | Nhiều luồng mạng (*network flows*) trên mỗi `Hash` |
| `strace.parquet` | Lời gọi hệ thống (*System Calls*). Mỗi dòng là **một cửa sổ trượt (*sliding window*) gồm 20 syscalls đã được thống kê tần suất**. Cột `Call_<name>` biểu thị số lần gọi hàm tương ứng | Dung lượng rất lớn: khoảng 20 triệu dòng trên mỗi kiến trúc CPU |

Các cột định danh dùng chung: `Hash`, `MalwareFamily` (nhãn phân loại), `Arch` (kiến trúc CPU). Mô tả chi tiết các trường dữ liệu được cung cấp trong tệp `description.xlsx`.

**Dữ liệu đã được tích hợp sẵn trong kho lưu trữ (repository).** Người dùng chỉ cần sao chép (*clone*) dự án để thực thi mà không cần tải thêm. Nguồn dữ liệu gốc: [CIC-YNU-IoTMal 2026](https://unb.ca/cic/datasets/ynu-iot-2026.html). Cấu trúc thư mục dữ liệu:

```
dataset/arm/{sar,pcap,strace}.parquet
dataset/mips/...   dataset/mipsel/...   dataset/x86/...
description.xlsx
```

Sau tiền xử lý (bỏ cột strace bị cắt tên, chuẩn hóa tên lời gọi giữa bốn kiến trúc, tổng hợp mean / std / max, căn chỉnh
ba nguồn) còn 17.023 mẫu, 2.016 đặc trưng. Phép chia 64/16/20 theo Hash, cố định một lần và dùng chung cho mọi thí nghiệm
(`docs/DECISIONS.md` D4). Bài toán chính là family 5 lớp: Benign, Mirai, DarkNexus, Gafgyt, Generic. Bài toán lành tính /
mã độc chỉ dùng để tham khảo vì bộ dữ liệu có lối tắt theo đợt thu thập (D5).

Chi tiết từ dữ liệu thô đến vector đặc trưng: `docs/dataset_guide.md`.

## 2. Kết quả chính

### 2.1 Ngoại tuyến (tập kiểm thử, bài toán family, macro-F1)

| Mô hình | Số đặc trưng | Cấu hình cây | Macro-F1 [KTC 95%] | Kích thước | Độ trễ p50 |
|---|---|---|---|---|---|
| LightGBM đầy đủ | 2.016 | 300 cây, độ sâu 8 | 0,795 [0,684–0,870] | 2.142 KB | 4,6 ms |
| Mô hình gọn K* = 100 | 100 | 50 cây, độ sâu 4 | 0,840 [0,740–0,901] | 394 KB | 1,4 ms |

So sánh sáu mô hình (2.016 đặc trưng): XGBoost 0,827, LightGBM 0,795, Random Forest 0,725, hồi quy logistic 0,663, cây
quyết định 0,637, mô hình đa số 0,142. Khoảng tin cậy của XGBoost và LightGBM chồng nhau. Macro-F1 ba lớp lớn (Benign, Mirai,
DarkNexus) khoảng 0,97 ở cả mô hình đầy đủ và mô hình gọn. Độ trễ đo bằng Python trên máy trạm.

Nguồn: `outputs/results/offline/benchmark/`, `outputs/results/offline/validity3/design_2x2.csv`.

### 2.2 Trực tuyến (cấu hình `bo100_nosar`, luật báo động any, α ≈ 0,00134)

| Thực nghiệm | Báo nhầm (lành tính) | Phát hiện Mirai |
|---|---|---|
| Phát lại tập kiểm định | 10/1.491 Hash (0,67%) | 1.076/1.179 Hash (91,3%) |
| Phát lại sandbox 29/10 | 5/40 lần chạy | 37/37 |
| Phát lại sandbox 02/11 | 9/40 | 281/288 |
| Phát lại sandbox 07/12 (bộ 400 mẫu) | 7/40 | 370/382 |
| Chạy thật 03/11 | 10/40 | 36/37, trung vị 4,84 s |

Khi chạy thật: 25/37 lần chạy Mirai được phát hiện trong 10 giây đầu, độ trễ chấm tại máy biên trung vị 1,32 ms (p95 6,09 ms),
phát lại nhật ký NDJSON của 80 lần chạy qua cùng mã chấm cho kết quả trùng 80/80. Bộ 16 mô hình nặng 7,9 MB.

Nguồn: `docs/review/tamhv14_online_results/`, `outputs/results/sandbox/<đợt>/`, `emu/sandbox/experiments/set400_20261207/`.

## 3. Chạy

Cài môi trường và quy trình làm việc nhóm: `CONTRIBUTING.md`. Thư viện: `src/requirements.txt`.

Ngoại tuyến (không cần máy ảo, chỉ cần `dataset/`):

```
python src/run_offline.py                       # mọi bước
python src/run_offline.py --steps benchmark     # chỉ các bước chọn (danh sách bước: đầu tệp run_offline.py)
```

Kết quả ở `outputs/results/offline/<bước>/`, tóm tắt ở `outputs/results/offline/summary.json`.

Trực tuyến, phía máy biên (laptop):

```
python src/realtime/live.py --listen 127.0.0.1:9900 --task mirai --model-dir outputs/models/shortcut/bo100_nosar
python src/realtime/exp_sandbox_live.py --batch outputs/results/sandbox/<đợt>/runs --model-dir outputs/models/shortcut/bo100_nosar
```

Lệnh thứ nhất nhận luồng NDJSON từ sandbox và chấm trực tiếp. Lệnh thứ hai phát lại dữ liệu một đợt sandbox đã thu.

Sandbox (máy ảo Ubuntu chạy bốn máy IoT QEMU, điều khiển từ laptop): `emu/sandbox/lab.ps1` (Windows) hoặc `lab.sh` (Linux).
Chạy `.\lab.ps1` để mở menu, mục 8 chạy hết một lượt. Cài từ đầu và thiết kế: `emu/sandbox/README.md`, `docs/sandbox/`.

## 4. Cấu trúc kho

```
.
├── dataset/<arch>/            # sar / pcap / strace .parquet của bốn kiến trúc
├── src/offline/               # pipeline ngoại tuyến: mỗi bước là exp_<tên>.py, gọi qua src/run_offline.py
├── src/realtime/              # đặc trưng theo luồng, luật báo động, live.py (máy biên), phát lại
├── src/*.py                   # pipeline đầu tiên (10/2026), giữ để tham khảo, xem src/WALKTHROUGH.md
├── emu/sandbox/               # sandbox: lab.ps1 / lab.sh, worker, dashboard, thí nghiệm (experiments/)
├── emu/edge_openwrt/          # thiết bị biên OpenWrt dùng ở giai đoạn đầu
├── emu/cic_images/            # firmware QEMU gốc của CIC, không sửa
├── outputs/models/            # mô hình, gồm bộ trực tuyến shortcut/bo100_nosar
├── outputs/results/           # bảng kết quả ngoại tuyến, sandbox, realtime
├── reports/                   # báo cáo đồ án
└── docs/                      # quyết định, worklog, journal, tài liệu sandbox, ghi chú rà soát báo cáo (review/)
```

## 5. Tài liệu liên quan

- `docs/DECISIONS.md`: các quyết định chung của nhóm (chia dữ liệu, bộ đặc trưng, cấu hình trực tuyến).
- `docs/sandbox/01_architecture.md` đến `06_handoff_thuyen.md`: kiến trúc, cài đặt, cách chạy sandbox, so với sandbox CIC.
- `docs/worklog/<tên>.md`, `docs/journal/<tên>.md`: việc đã làm và bài học của từng người.
- `docs/review/`: các bản chốt từng chương và nhật ký đối chiếu số liệu khi sửa báo cáo.

## 6. Tài liệu tham khảo

Dadkhah et al., CIC-YNU-IoTMal 2026, Information Systems 140 (2026), DOI: `10.1016/j.is.2026.102722`.
