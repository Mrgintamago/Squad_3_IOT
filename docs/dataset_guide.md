# Hướng dẫn dataset CIC-YNU-IoTMal 2026 (Thuyên, 19/11/2026)

> Số liệu đếm lại bằng DuckDB trên `dataset/*.parquet` và lấy từ `outputs/results/offline/audit/` (E0 của Tâm).
> Từ dùng theo `GLOSSARY.md`. Chưa chạy lại pipeline tạo đặc trưng trên máy này.

## 1. Dataset gồm gì

Mỗi mẫu (Hash = SHA-256) chạy trong QEMU giả lập chip IoT. Ba nguồn được ghi trong lúc chạy:

| Nguồn | Ghi gì | 1 dòng là | Số dòng / Hash (trung vị, MIPS) |
|---|---|---|---|
| strace | lời gọi hệ thống | cửa sổ trượt 20 syscall; cột `Call_<tên>` = số lần xuất hiện trong 20 lời gọi gần nhất; **không có timestamp** | 1.592 (tối đa 184.253) |
| sar | CPU, RAM, đĩa, ngắt, card mạng | 1 giây, có `timestamp` | 95 (tối đa 167) |
| pcap | gói mạng | cửa sổ 10 gói (`Number` = 10): cờ TCP, tỉ lệ giao thức, kích thước, IAT, Rate (39 cột số) | 37 |

Cột chung: `Hash`, `MalwareFamily`, `Arch`. Mỗi kiến trúc một thư mục `dataset/<arch>/`.

| Kiến trúc | sar dòng / cột | pcap dòng | strace dòng / cột |
|---|---|---|---|
| ARM | 645.518 / 463 | 737.651 | 21.989.296 / 134 |
| MIPS | 430.540 / 394 | 870.017 | 29.993.871 / 130 |
| MIPSEL | 516.679 / 394 | 1.104.016 | 27.622.368 / 132 |
| x86 | 529.212 / 411 | 455.641 | 25.854.653 / 135 |

Số cột khác nhau giữa kiến trúc: cột sar theo số lõi / card mạng / ngắt, tên syscall theo kiến trúc (181 tên `Call_*`, chỉ 87 tên có ở cả 4).

## 2. Nhãn

20.274 Hash, dùng được 17.023 (đủ 3 nguồn, nhãn khác Unknown):

| Nhãn | Hash | |
|---|---|---|
| Benign | 9.323 | |
| Mirai | 7.368 | |
| DarkNexus / Gafgyt / Generic | 219 / 60 / 47 | họ hiếm |
| Tsunami / Agent / Rudedevil | 3 / 2 / 1 | bị loại khỏi `family` (`MIN_CLASS_HASHES = 10`) |

3.251 Hash bị loại: 2.647 Unknown (đúng bằng tập Hash không có strace) và 604 Hash có nhãn nhưng thiếu sar.

## 3. Từ dòng thô đến vector đặc trưng (`src/offline/features.py`)

- Với mỗi cột số của mỗi Hash: `mean`, `std` (ddof = 0, chung mọi nguồn), `max` → `sar_<cột>_<stat>`, `pcap_...`, `strace_...`.
- sar: bỏ `interval`; cột không có ở 1 kiến trúc → NaN; `inf` / NaN coi là thiếu. pcap: `Rate` = inf khi chia 0 → thiếu.
- strace có 2 không gian tên: `strace_raw_*` (tên gốc, giống pipeline cũ) và `strace_sem_*` (gộp biến thể giữa kiến trúc: `chown32→chown`, `openat→open`, `mmap2→mmap`, `set_tls→set_thread_area`; bỏ 23 cột tên bị cắt cụt mà `description.xlsx` ghi "Incomplete output due to program termination"). Syscall không có ở 1 kiến trúc → 0.
- Bảng cả lần chạy: 20.274 Hash × 2.571 cột (gồm cột meta / phụ trợ). Pipeline cũ (`data_loader.py`): 1.147 đặc trưng.
- Bảng tiền tố (phát hiện sớm): N syscall đầu (1–1000), T giây sar đầu (1–120), N cửa sổ pcap đầu (1–50); Hash ngắn hơn N dùng phần đã có, ghi `n_avail_*`.
- Nhóm đặc trưng viết bằng dấu `+`: `sar`, `pcap`, `strace`, `strace_raw`, `length`; hậu tố `:common` giữ cột có ở cả 4 kiến trúc. Bộ lọc lệch miền: `main`, `nonet`, `no_inbound`, `mean_only`, `robust` (111 đặc trưng).

## 4. Tiền xử lý và chia dữ liệu

1. Chia theo Hash một lần, cố định ở `split_offline.json` (`split_id` 12c71c5d): 64 / 16 / 20, phân tầng theo họ × kiến trúc.
2. Tham số học từ dữ liệu (trung bình điền NaN / Inf, lọc phương sai gần 0 < 1e-6, nhãn) chỉ fit trên train, lưu `feature_contract.json`; test và dữ liệu sống chỉ áp contract.
3. Chọn đặc trưng bằng train + validation; test mở một lần (D6).
4. Mất cân bằng: `class_weight="balanced"` hoặc SMOTE (chỉ train); trọng số balanced đã tốt nhất theo `exp_robust`.
5. 4 bài toán: `family`, `binary`, `mirai`, `malfam` (`src/offline/data.py`).

## 5. Bẫy của dataset (E0)

1. **Ngày thu thập (D5):** Benign 01/2026, mã độc 04–09/2025, khoảng cách trung bình 102,7 ngày, không chồng ở kiến trúc nào; luật "thu 2026 = Benign" đúng 100 %. sar mang dấu vết đợt thu (`sar_filesystems_0_Iused_max` gain 0,57 khi đoán tháng).
2. **Dấu vân tay khởi động:** 100 % Benign có syscall thứ 2 là `set_thread_area` / `set_tls`; Mirai ~0,7 %.
3. **Độ dài bản ghi:** trung vị dòng strace ARM Benign 16 / Mirai 34; MIPS 827 / 4.615; MIPSEL 798 / 4.323; x86 693 / 2.774. Chỉ độ dài đã cho macro-F1 0,969 ở `binary` (cây).
4. **Trùng strace:** 22,9 % Hash trùng dấu vân tay; ARM 69 % (Benign ARM 92,6 %: 1.945 Hash, 147 dấu); 71 % Hash test ARM có bản trùng trong train.
5. **Nhãn mâu thuẫn:** 4 nhóm trùng dấu nhưng khác nhãn, 1.289 Hash (ARM 1.098, x86 191).
6. Không Hash nào ở 2 kiến trúc → "chéo kiến trúc" là sang mẫu khác.

Cách đọc điểm số: ưu tiên `malfam` và macro-F1; điểm `binary` / `mirai` so với baseline độ dài và sar-đợt-thu; họ hiếm có KTC rất rộng; mọi số tính theo Hash.

## 6. Đối chiếu yêu cầu đề tài

| Yêu cầu | Trạng thái | Việc còn lại |
|---|---|---|
| Tổng quan IoT, nguy cơ mã độc | có (`docs/research_notes/`) | |
| Phân tích đặc trưng dữ liệu | có (E0) | |
| Khảo sát các bộ dữ liệu IoT công khai | bản nháp: `docs/survey_datasets.md` | đối chiếu các ô `(*)` với bài gốc |
| Mô hình ML / DL | có (RF, XGBoost, LightGBM, LSTM) | |
| Chọn / trích xuất đặc trưng | có (E2, K* = 200) | |
| AI giải thích được | có: SHAP (yêu cầu ghi "SHAP/LIME", chỉ cần một trong hai nên không làm LIME) | viết diễn giải theo từng họ, kiểm tra SHAP có bị lối tắt chi phối không |
| Accuracy, Precision, Recall, F1 | `metrics.py` có; báo cáo chủ yếu macro-F1, Recall, MCC | trình bày thêm Precision trong bảng cuối |
| Mô hình đáp ứng thời gian thực | có, nhờ mô hình theo tầm + sandbox QEMU (strace / pcap không có timestamp) | nêu rõ giới hạn |
