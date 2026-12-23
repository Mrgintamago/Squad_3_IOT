# Outline báo cáo đồ án tốt nghiệp (bản dễ hiểu)

> Mục đích: đọc file này là nhớ lại **cả đồ án làm gì, theo thứ tự nào, mỗi phần cần trình bày gì**.
> Viết theo kiểu "giải thích cho người mới". Số liệu lấy từ báo cáo hiện có `reports/BCDK_A02.docx`, `README.md`,
> `docs/dataset_guide.md`, `docs/sandbox/01_architecture.md`; mỗi số có ghi nguồn để tra lại.
> Bản Word đầy đủ (`BCDK_A02.docx`) chia 4 chương; outline này gom lại thành 3 chương cho dễ nhớ.
> Bảng đối chiếu ở cuối file chỉ ra mỗi mục ở đây ứng với mục nào trong bản Word.

---

## 0. Bức tranh tổng thể trong 1 phút

Đề tài: **phát hiện và phân loại mã độc IoT (Mirai, Gafgyt, DarkNexus...) dựa trên hành vi khi chạy**, có
**giải thích được** (SHAP) và có **phát hiện online** (đang chạy là báo động, không đợi chạy xong).

```
 (A) PHẦN OFFLINE: học từ bộ dữ liệu có sẵn
 ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐
 │ 1. Dữ liệu   │──▶│ 2. Kiểm tra  │──▶│ 3. Sinh đặc  │──▶│ 4. Huấn luyện│──▶│ 5. SHAP giải │──▶│ 6. Chọn đặc  │
 │ file Parquet │   │ & làm sạch   │   │ trưng (nhiều │   │ ban đầu      │   │ thích mô hình│   │ trưng mới,   │
 │ strace/sar/  │   │ (QA)         │   │ dòng → 1 dòng│   │ RF/XGB/LGBM  │   │              │   │ mô hình gọn  │
 │ pcap         │   │              │   │ mỗi Hash)    │   │              │   │              │   │              │
 └──────────────┘   └──────────────┘   └──────────────┘   └──────────────┘   └──────────────┘   └──────┬───────┘
                                                                                                         │
 (B) PHẦN ONLINE: dùng mô hình để phát hiện trong lúc mã độc đang chạy                                    ▼
 ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐   ┌──────────────┐
 │ 7. Lab       │──▶│ 8. Bộ thu    │──▶│ 9. Máy biên: │──▶│ 10. Chấm điểm│──▶│ 11. Quyết    │──▶ BÁO ĐỘNG
 │ sandbox QEMU │   │ thập sống    │   │ đặc trưng    │   │ bằng mô hình │   │ định: π ≤ α? │    (+ họ mã độc)
 │ chạy mã độc  │   │ (đọc log khi │   │ cộng dồn     │   │ theo tầm     │   │              │
 │              │   │ đang chạy)   │   │              │   │              │   │              │
 └──────────────┘   └──────────────┘   └──────────────┘   └──────────────┘   └──────────────┘
```

---

## MỞ ĐẦU (2–3 trang)

| Mục | Viết gì (1–2 đoạn mỗi mục) |
|---|---|
| Lý do chọn đề tài | Thiết bị IoT (camera, router) yếu về bảo mật; Mirai từng chiếm hàng trăm nghìn thiết bị để DDoS. Chữ ký tĩnh dễ bị qua mặt → cần phát hiện theo **hành vi**. |
| Mục tiêu | (1) Phân loại họ mã độc từ dữ liệu hành vi; (2) giải thích được vì sao mô hình quyết định; (3) phát hiện online trong lúc mẫu đang chạy. |
| Đối tượng, phạm vi | Bộ dữ liệu CIC-YNU-IoTMal 2026, 4 kiến trúc chip (ARM, MIPS, MIPSEL, x86); mô hình học máy dạng cây; sandbox giả lập bằng QEMU; không chạy trên thiết bị thật. |
| Phương pháp | Phân tích động (chạy mẫu trong sandbox), học máy có giám sát, SHAP, mô hình theo tầm + ngưỡng hiệu chỉnh. |
| Bố cục | Liệt kê các chương. |

---

## CHƯƠNG 1. CƠ SỞ LÝ THUYẾT

Chỉ viết **đủ để người đọc hiểu Chương 2**. Mỗi khái niệm: định nghĩa + 1 ví dụ + vì sao đồ án cần nó.

### 1.1 IoT và mã độc IoT
- IoT là gì, kiến trúc 3 lớp (thiết bị – biên/gateway – đám mây).
- Vì sao IoT dễ bị tấn công: mật khẩu mặc định, Telnet mở, ít cập nhật.
- Các họ mã độc chính trong dữ liệu: **Mirai** (quét Telnet, đăng nhập mật khẩu mặc định, DDoS), **Gafgyt**,
  **DarkNexus**, **Generic**. Vòng đời botnet: quét → xâm nhập → tải mã độc → kết nối máy chủ điều khiển → tấn công.

### 1.2 Các cách phát hiện mã độc
| Cách | Ý tưởng | Nhược điểm |
|---|---|---|
| Chữ ký (signature) | So mã băm / chuỗi byte với danh sách đen | Đổi 1 byte là qua mặt |
| Phân tích tĩnh | Đọc file mà không chạy | Bị làm rối (packing) |
| **Phân tích động** (đồ án dùng) | Chạy mẫu trong **sandbox** cô lập, ghi lại hành vi | Tốn thời gian chạy; cần môi trường an toàn |

### 1.3 Ba loại dữ liệu hành vi
- **Lời gọi hệ thống (syscall, ghi bằng `strace`)**: mỗi khi chương trình muốn làm gì với hệ điều hành
  (mở file `open`, gửi gói `sendto`, cấp bộ nhớ `mmap`...) nó phải "nhờ" kernel qua một syscall.
  Ví dụ Mirai gọi `socket`, `connect`, `sendto` rất nhiều vì nó liên tục quét mạng.
- **Tài nguyên hệ thống (ghi bằng `sar`)**: mỗi giây ghi CPU %, RAM, đĩa, số socket TCP...
- **Lưu lượng mạng (ghi bằng `tshark`, file pcap)**: các gói tin ra/vào: cờ TCP, giao thức (Telnet...), kích thước, khoảng cách giữa 2 gói (IAT).
- **Cửa sổ trượt**: thay vì xem từng syscall rời rạc, gom 20 syscall gần nhất thành 1 dòng; gom 10 gói tin thành 1 dòng.

### 1.4 Các mô hình học máy dùng trong đồ án
- **Cây quyết định**: chuỗi câu hỏi có/không ("số lần `sendto` > 5?" → ...).
- **Random Forest**: nhiều cây, mỗi cây học trên một phần dữ liệu ngẫu nhiên, rồi bỏ phiếu.
- **Gradient Boosting (XGBoost, LightGBM)**: cây sau học **sửa lỗi** của các cây trước. Thường mạnh nhất trên dữ liệu dạng bảng.
- (Phụ) **Hồi quy logistic** làm mốc đơn giản; **LSTM** học chuỗi theo thời gian (đã thử ở giai đoạn đầu).

### 1.5 Mất cân bằng lớp
- Dữ liệu có rất nhiều Benign và Mirai, rất ít Gafgyt / Generic. Nếu không xử lý, mô hình đoán "Mirai" hết vẫn đúng 40%+.
- Cách xử lý: **class weight** (phạt nặng hơn khi đoán sai lớp hiếm), **SMOTE** (sinh mẫu giả cho lớp hiếm).

### 1.6 AI giải thích được (XAI) – SHAP
- Ý tưởng **giá trị Shapley** (từ lý thuyết trò chơi): một đội chơi thắng được 100 điểm, chia điểm cho từng người
  công bằng theo mức đóng góp. Ở đây: "đội" = các đặc trưng, "điểm" = kết quả dự đoán.
- Ví dụ: mô hình nói mẫu X là Mirai. SHAP cho biết: `strace_sem_mmap_max` đẩy về phía Mirai +1,5;
  `pcap_Telnet_mean` đẩy +0,4; ... → biết **vì sao** mô hình nói vậy.
- **TreeSHAP**: thuật toán tính SHAP nhanh và chính xác cho mô hình cây.
- Giới hạn: SHAP giải thích **mô hình**, không chứng minh **nguyên nhân thật** (nếu mô hình học lối tắt thì SHAP cũng chỉ ra lối tắt).

### 1.7 Chỉ số đánh giá
| Chỉ số | Hiểu đơn giản |
|---|---|
| Accuracy | % đoán đúng tổng thể (dễ "ảo" khi dữ liệu lệch lớp) |
| Precision | Trong những lần **báo** là Mirai, bao nhiêu % đúng là Mirai |
| Recall (TPR) | Trong những mẫu Mirai **thật**, bắt được bao nhiêu % |
| F1 | Trung bình điều hòa của Precision và Recall |
| **Macro-F1** (chỉ số chính) | Tính F1 từng lớp rồi lấy trung bình đều → lớp hiếm được coi trọng ngang lớp lớn |
| MCC | Một số duy nhất từ −1 đến 1, công bằng kể cả khi lệch lớp |
| FPR | Tỉ lệ chương trình **lành tính** bị báo nhầm là mã độc |
| Khoảng tin cậy 95% | Con số dao động trong khoảng nào nếu lấy mẫu lại (bootstrap) |

### 1.8 Lý thuyết cho phát hiện online (phần mới, cần viết kỹ)
- **Phát hiện sớm**: chỉ được dùng dữ liệu **đã thấy tới thời điểm hiện tại** (tính nhân quả), không được "nhìn trước".
- **Giá trị p thực nghiệm (empirical p-value) / dự đoán phù hợp (conformal prediction)**: đo "điểm số hiện tại
  **hiếm gặp** tới mức nào so với một tập tham chiếu". Đây chính là chỉ số **π** dùng ở Chương 2.
- **Ngưỡng α và tỉ lệ báo động giả**: chọn α để tỉ lệ báo nhầm không vượt mục tiêu (1%).
- **Bài toán kiểm định lặp nhiều lần** (multiple testing): kiểm tra một chương trình 20 lần thì có 20 cơ hội báo nhầm →
  ngưỡng phải tính theo **cả lần chạy**, không theo từng lần kiểm tra.

---

## CHƯƠNG 2. MÔ HÌNH ĐỀ XUẤT

Đây là chương thầy hỏi kỹ nhất. Mỗi mục trả lời 3 câu: **đầu vào là gì → làm gì → đầu ra là gì**, kèm ví dụ.

### 2.1 Kiến trúc tổng thể
- Vẽ lại sơ đồ ở mục 0. Nói rõ 2 phần: **offline** (học từ dữ liệu có sẵn) và **online** (phát hiện khi đang chạy).

### 2.2 Dữ liệu đầu vào: file Parquet là gì và trong đó có gì

**Parquet** là một định dạng file **dạng bảng** (giống Excel/CSV) nhưng **nén theo cột**, nên file nhỏ và đọc rất
nhanh khi bảng có hàng chục triệu dòng. Đọc bằng `pandas.read_parquet`, `pyarrow` hoặc `DuckDB`.

Mỗi kiến trúc chip có 1 thư mục, mỗi thư mục 3 file:
```
dataset/arm/    strace.parquet   sar.parquet   pcap.parquet
dataset/mips/   ...
dataset/mipsel/ ...
dataset/x86/    ...
```

**Hash** = mã SHA-256 của file mã độc = "căn cước" của một mẫu. **Mỗi Hash có nhiều dòng**, vì một lần chạy sinh ra
nhiều cửa sổ hành vi. Ví dụ minh họa (số liệu bịa để dễ hình dung, tên cột là thật):

**strace.parquet**: 1 dòng = 1 cửa sổ 20 syscall gần nhất; cột `Call_<tên>` = số lần syscall đó xuất hiện trong 20 lời gọi.
| Hash | Call_read | Call_write | Call_socket | Call_sendto | Call_mmap | ... | MalwareFamily | Arch |
|---|---|---|---|---|---|---|---|---|
| a1b2… | 2 | 0 | 1 | 6 | 3 | ... | Mirai | ARM |
| a1b2… | 0 | 0 | 2 | 9 | 0 | ... | Mirai | ARM |
| a1b2… | 5 | 1 | 0 | 4 | 1 | ... | Mirai | ARM |
| c3d4… | 7 | 6 | 0 | 0 | 2 | ... | Benign | ARM |

**sar.parquet**: 1 dòng = 1 giây (có `timestamp`), cột là CPU %, RAM, đĩa, số socket TCP...
**pcap.parquet**: 1 dòng = 1 cửa sổ 10 gói tin, 39 cột số: cờ TCP, tỉ lệ giao thức (Telnet...), kích thước gói, IAT, Rate.

Quy mô thật (nguồn `docs/dataset_guide.md`):
| Kiến trúc | sar (dòng) | pcap (dòng) | strace (dòng) |
|---|---|---|---|
| ARM | 645.518 | 737.651 | 21.989.296 |
| MIPS | 430.540 | 870.017 | 29.993.871 |
| MIPSEL | 516.679 | 1.104.016 | 27.622.368 |
| x86 | 529.212 | 455.641 | 25.854.653 |

Trung vị (MIPS) mỗi Hash có khoảng 1.592 dòng strace, 95 dòng sar (≈ 95 giây), 37 dòng pcap.

### 2.3 Kiểm tra chất lượng dữ liệu (QA / EDA)
Trước khi học, "khám sức khỏe" dữ liệu. Trình bày dưới dạng: **kiểm tra gì → phát hiện gì → xử lý ra sao**.

| Kiểm tra | Kết quả | Xử lý |
|---|---|---|
| Đếm nhãn | 20.274 Hash; Benign 9.323, Mirai 7.368, DarkNexus 219, Gafgyt 60, Generic 47, Tsunami 3, Agent 2, Rudedevil 1 | Bỏ lớp < 10 Hash (Tsunami, Agent, Rudedevil) |
| Nhãn `Unknown` | 2.647 Hash, đúng bằng tập Hash không có strace | Bỏ |
| Thiếu nguồn | 604 Hash có nhãn nhưng thiếu sar | Bỏ (chỉ giữ Hash đủ cả 3 nguồn) → **còn 17.023 Hash** |
| Cột khác nhau giữa chip | 181 tên syscall, chỉ 87–92 tên có ở cả 4 chip; cột sar theo số lõi CPU / card mạng | Chuẩn hóa tên (mục 2.4) |
| Giá trị vô hạn | `Rate` = inf khi chia cho 0 | Coi là thiếu (NaN) |
| Bản ghi trùng | 22,9% Hash có bản ghi strace giống hệt Hash khác (ARM 69%) | Báo khoảng tin cậy theo cụm; thử chia theo nhóm trùng |
| **"Lối tắt" (shortcut)** | Benign thu năm 2026, mã độc năm 2025; 100% Benign có syscall thứ 2 là `set_tls`; Benign có bản ghi ngắn hơn hẳn | Không tin con số Mirai/Benign ≈ 1,0; ưu tiên bài phân loại họ; bỏ 100 syscall đầu và bỏ sar khi phát hiện online |

> Ý quan trọng để bảo vệ: **điểm cao chưa chắc là mô hình giỏi** — có thể mô hình học "mẹo" của bộ dữ liệu.
> Nhóm đã chủ động kiểm tra và ghi nhận các mẹo này.

### 2.4 Làm sạch và tiền xử lý
1. Bỏ Hash nhãn `Unknown`, Hash thiếu nguồn, lớp quá hiếm (bảng trên).
2. **Chuẩn hóa tên syscall giữa các chip**: cùng một việc nhưng tên khác (`mmap2`→`mmap`, `openat`→`open`,
   `set_tls`→`set_thread_area`, `chown32`→`chown`). Bỏ 23 cột tên bị cắt cụt. 181 tên → 133 tên "ngữ nghĩa" (tiền tố `strace_sem_`).
3. Giá trị thiếu: syscall không có ở 1 chip → điền 0 (không gọi = 0 lần); cột sar/pcap không có → để NaN (LightGBM tự xử lý NaN).
4. Các tham số "học từ dữ liệu" (giá trị điền thiếu, cột bị bỏ vì gần như hằng số, bảng nhãn) **chỉ học trên tập train**
   và lưu vào `feature_contract.json` → test và dữ liệu sống chỉ "áp" lại, không học lại. (Đây là cách **chống rò rỉ dữ liệu**.)

### 2.5 Sinh đặc trưng: từ nhiều dòng thành 1 dòng cho mỗi Hash
Mô hình cây cần **1 dòng = 1 mẫu**, nên phải "tóm tắt" nhiều dòng của 1 Hash thành 1 vector. Với **mỗi cột số**
tính 3 con số: **trung bình (mean)**, **độ lệch chuẩn (std)**, **lớn nhất (max)**.

Ví dụ: Hash `a1b2…` có 4 dòng strace, cột `Call_read` = 2, 0, 5, 1
- mean = (2+0+5+1)/4 = **2**
- std = √[((2−2)² + (0−2)² + (5−2)² + (1−2)²)/4] = √(14/4) ≈ **1,87**
- max = **5**

→ sinh 3 đặc trưng: `strace_sem_read_mean = 2`, `strace_sem_read_std = 1,87`, `strace_sem_read_max = 5`.
Làm vậy với mọi cột của cả 3 file rồi **ghép theo Hash** → mỗi Hash còn 1 dòng.

| | Trước | Sau |
|---|---|---|
| Số dòng | hàng chục triệu (nhiều dòng / Hash) | 17.023 (1 dòng / Hash) |
| Số cột | vài chục – vài trăm cột gốc mỗi file | **2.016 đặc trưng** (sar + pcap + strace ngữ nghĩa) |

Ý nghĩa trực quan: `mean` = mức hoạt động trung bình, `std` = hoạt động có thất thường không, `max` = lúc "bùng nổ" nhất.
Kỹ thuật: strace quá lớn (20–30 triệu dòng/chip) nên dùng **DuckDB** tính thẳng trên file Parquet, không nạp hết vào RAM.

Ngoài ra còn **bảng tiền tố** (dùng cho online): cũng tính mean/std/max nhưng **chỉ trên N syscall đầu / T giây đầu / N cửa sổ pcap đầu**.

### 2.6 Chia dữ liệu
- Chia **theo Hash** (1 Hash chỉ nằm ở 1 phía), **phân tầng theo nhãn**: train / validation / test = 64 / 16 / 20
  = 10.894 / 2.724 / 3.405 Hash. Lưu cố định (`split_id = 12c71c5d`) để mọi mô hình dùng chung.
- Quy tắc vàng: **chọn mọi thứ (đặc trưng, ngưỡng, siêu tham số) trên validation; test chỉ mở để báo cáo.**
- 4 bài toán: `family` (5 lớp: Benign + 4 họ), `binary` (mã độc/lành tính), `mirai` (Mirai/Benign), `malfam` (chỉ phân họ trong mã độc).
- Mất cân bằng: `class_weight="balanced"` (tốt nhất), SMOTE để so sánh.

### 2.7 Huấn luyện ban đầu
- Mô hình: mốc lớp đa số, hồi quy logistic, cây quyết định, Random Forest, XGBoost, **LightGBM** (300 cây, tốc độ học 0,1, sâu 8).
- Kết quả bài `family`, test (nguồn: BCDK_A02 mục 4.1): Accuracy mọi mô hình > 0,94 (không phân biệt được);
  **macro-F1: XGBoost 0,827, LightGBM 0,795** (khoảng tin cậy chồng nhau) → chọn **LightGBM** vì nhanh hơn ~2,5 lần.
- Lớp Mirai: Recall 0,993 (bỏ sót 10/1.474), không mẫu lành tính nào bị nhận nhầm thành Mirai.
- Macro-F1 thấp hơn Accuracy vì 2 lớp hiếm (Gafgyt 12 mẫu test, Generic 10 mẫu test) rất khó.

### 2.8 Giải thích mô hình bằng SHAP
- Chạy TreeSHAP trên mô hình LightGBM, mẫu 2.000 Hash test (giữ đủ lớp hiếm).
- Đầu ra: top đặc trưng toàn cục, top theo từng họ, biểu đồ beeswarm cho Mirai, giải thích từng ca (đúng / bỏ sót / nhầm).
- Ví dụ top đặc trưng thật (nguồn `outputs/results/offline/explain/global_top.csv`):
  | Hạng | Đặc trưng | Phục vụ chủ yếu lớp |
  |---|---|---|
  | 1 | `strace_sem_mmap_max` | DarkNexus, Mirai |
  | 2 | `strace_sem_set_tid_address_mean` | Benign |
  | 3 | `strace_sem_sigprocmask_max` | DarkNexus |
  | 4 | `sar_network_net_etcp_retrseg_mean` (gói TCP gửi lại) | Gafgyt |
  | 8 | `pcap_Telnet_mean` | Benign, DarkNexus |
- Đánh giá chính SHAP: so với gain và permutation importance; kiểm tra ổn định (xếp hạng toàn bộ ổn định, Spearman 0,90; top-20 không ổn định, Jaccard 0,33);
  chi phí ~7 ms/mẫu.
- **Phát hiện quan trọng nhờ SHAP**: nhiều đặc trưng đứng đầu là **lối tắt** (dấu vết khởi động/liên kết động, cột sar về đĩa
  của máy ảo) chứ không phải "hành vi độc". Đây là lý do phải chọn lại đặc trưng (mục 2.9).

### 2.9 Chọn đặc trưng mới từ kết quả SHAP
Quy trình 6 bước (chỉ dùng train + validation):
1. Lọc cột hằng / toàn thiếu: 2.016 → 1.558 cột.
2. Xếp hạng bằng 3 cách (thông tin tương hỗ, gain LightGBM, SHAP) × 5 fold → lấy thứ hạng trung bình; bỏ cột trùng thông tin (|tương quan| > 0,95).
3. Thử K = 5, 10, 20, 30, 50, 100, 200, tất cả → chọn K nhỏ nhất mà macro-F1 không kém tốt nhất quá 0,01 → **K\* = 100**.
4. Kiểm tra ổn định của tập được chọn.
5. Xét chi phí thu thập và lối tắt (cột nào tương quan mạnh với độ dài bản ghi).
6. Mở test 1 lần: so mô hình gọn với mô hình đầy đủ.

Kết quả và điều chỉnh:
- Mô hình gọn (100 đặc trưng, 50 cây) nhỏ hơn ~5 lần, nhanh hơn ~3 lần, chất lượng tương đương.
- **Kiểm tra giữ lại 1 kiến trúc (LOAO)**: học trên 3 chip, thử trên chip thứ 4. Với ARM, bộ 100 đặc trưng **sụp đổ**
  (macro-F1 0,276; 89% Hash lành tính ARM bị báo nhầm; nguồn README mục 8.2). Nguyên nhân: nhóm cột **sar về đĩa** (`sar_disk_0_avgqu_sz_mean`) tách
  Benign/Mirai rất tốt ở 3 chip nhưng gần như bằng 0 ở ARM.
- → Đề xuất bộ mới: **bộ F** = 92 syscall có ở cả 4 chip × (mean, std, max) = **276 cột**, không sar, không pcap.
  Không còn báo nhầm lành tính khi giữ lại 1 kiến trúc; mô hình gọn 50 cây, 876 KB, ~1,3 ms/mẫu, macro-F1 0,774.
- Với phát hiện online "có phải mã độc không": dùng **strace bỏ 100 syscall đầu + pcap, không sar** (quyết định D19/D23
  trong `docs/DECISIONS.md`), để tránh lối tắt khởi động và dấu vết môi trường.

> Lưu ý trạng thái: D22/D23 ghi "đề xuất, chờ duyệt". Trước khi nộp cần chốt bộ đặc trưng cuối và ghi đúng vào báo cáo.
> (23/12: đã chốt ở D24 theo báo cáo nộp.)

### 2.10 Mô hình phát hiện mã độc online

#### 2.10.1 Setup lab (sandbox) – nói đơn giản
Mục tiêu: chạy mã độc thật **an toàn** và thu dữ liệu **giống hệt cách CIC thu** để mô hình áp dụng được.

```
Laptop ──(SSH qua mạng Host-only)──▶ Máy ảo Ubuntu (VMware, KHÔNG có Internet khi chạy mẫu)
                                       ├─ 16 "máy IoT" = máy ảo QEMU chạy firmware OpenWrt của CIC
                                       │   (4 chip ARM/MIPS/MIPSEL/x86 × 4 máy)
                                       │   bên trong: mã độc + strace (ghi syscall) + sar (ghi tài nguyên mỗi giây)
                                       ├─ tshark bắt mọi gói tin ra/vào máy IoT → pcap
                                       ├─ mỗi máy IoT một "phòng mạng" riêng (network namespace)
                                       │   + "Internet giả": DNS giả, INetSim (dịch vụ giả), responder trả lời giả
                                       └─ tường lửa iptables: gói tin chỉ tới được gateway giả rồi dừng
```
- **Cô lập**: mã độc không ra được Internet, không chạm được Ubuntu/laptop/máy IoT khác. Trước mỗi lượt có bước "kiểm thật" cô lập; không đạt thì không chạy.
- **Giống CIC**: dùng đúng image CIC, đúng phiên bản QEMU 6.2 / tshark 3.6 / sadf 12.7.9; bộ chuyển log thô → bảng cùng định dạng (strace cửa sổ 20, pcap cửa sổ 10).
- Mẫu lành tính: nhóm tự biên dịch chương trình bằng bộ công cụ OpenWrt từng chip.
- Tài liệu: `docs/sandbox/01_architecture.md`, `02_install.md`.

#### 2.10.2 Lấy dữ liệu "sống" ra khỏi máy IoT
- Quy trình gốc của CIC chỉ lấy log **sau khi chạy xong**. Muốn online thì phải lấy **trong lúc chạy**.
- Đã thử 3 cách; chọn **đọc RAM của tiến trình QEMU** (`/proc/<pid>/mem`): log strace/sar nằm trong RAM máy ảo trước
  khi ghi xuống đĩa → đọc được ngay mà không cài thêm gì vào máy IoT.
- Dữ liệu gửi sang máy biên dạng **luồng NDJSON** (mỗi dòng 1 sự kiện JSON: `run_start`, `strace`, `sar`, `pcap_window`, `run_end`).

#### 2.10.3 Máy biên: đặc trưng cộng dồn + mô hình theo tầm
- **Đặc trưng cộng dồn**: mỗi dòng mới tới thì cập nhật lại mean/std/max của "mọi thứ đã thấy tới giờ" (`src/realtime/stream_features.py`).
  Dùng **cùng một code** cho huấn luyện và chạy sống (đã kiểm khớp từng giá trị).
- **Vì sao cần "mô hình theo tầm"?** Mô hình học trên **cả lần chạy** (~120 giây) mà đem chấm dữ liệu **5 giây đầu** thì
  dữ liệu trông rất khác → báo nhầm gần 100% (đo được: FPR = 1,0 ở 10 syscall đầu).
  Giống như học nhận diện bài hát từ cả bài mà bị bắt đoán chỉ từ 2 nốt đầu.
- **Cách làm**: với mỗi nguồn và mỗi **tầm** (horizon), huấn luyện **1 mô hình LightGBM riêng** chỉ trên đúng phần đầu đó:
  | Nguồn | Các tầm (đơn vị) |
  |---|---|
  | strace | 1, 2, 5, 10, 20, 50, 100, 200, 500, 1000 syscall |
  | sar | 1, 2, 5, 10, 20, 30, 60, 120 giây |
  | pcap | 1, 2, 5, 10, 20, 50 cửa sổ (×10 gói) |
  → Khi một lần chạy vừa đủ 50 syscall, máy biên lấy **mô hình tầm 50** ra chấm; đủ 100 syscall thì dùng mô hình tầm 100...

#### 2.10.4 Cơ chế quyết định: chỉ số π và ngưỡng α (phần bạn hay quên — đọc kỹ)

**Vấn đề**: mô hình cho ra một xác suất, ví dụ "P(Mirai) = 0,93". Vậy 0,93 đã đủ để báo động chưa?
Không trả lời được nếu không biết **chương trình lành tính thường được chấm bao nhiêu**. Và mỗi tầm mỗi mô hình lại
có "thang điểm" khác nhau (mô hình tầm 2 syscall có thể hay cho 0,9 cho cả lành tính).
→ Cần đổi điểm thô thành một thước đo **chung, dễ hiểu**: đó là **π**.

**Bước 1 – Chuẩn bị "bảng so sánh" (làm 1 lần, trên tập validation)**
Với mỗi (nguồn, tầm), lấy toàn bộ các lần chạy **lành tính** trong validation, ghi lại điểm P(Mirai) mà mô hình chấm cho chúng.

**Bước 2 – Tính π cho một điểm mới**
```
        1 + (số lần chạy lành tính có điểm ≥ p)
π(p) = ─────────────────────────────────────────
              1 + (tổng số lần chạy lành tính)
```
Đọc là: *"Trong các chương trình lành tính, có bao nhiêu % bị chấm cao bằng hoặc hơn mức này?"*
- π **nhỏ** → điểm này hiếm khi lành tính đạt được → **đáng ngờ**.
- π **lớn** → lành tính cũng hay có điểm như vậy → **bình thường**.

Ví dụ (số minh họa): validation có 1.000 lần chạy lành tính. Đang xét mô hình tầm 50 syscall.
| Chương trình đang chạy | P(Mirai) | Số lành tính có điểm ≥ p | π | So với α = 0,005 |
|---|---|---|---|---|
| X | 0,97 | 3 | (1+3)/(1+1000) ≈ **0,004** | π ≤ α → **BÁO ĐỘNG** |
| Y | 0,60 | 80 | (1+80)/1001 ≈ **0,081** | π > α → chưa báo, chờ tầm tiếp theo |

(Với bài phân họ `malfam`, π đếm "số lần chạy bị đoán **sai họ** với độ tin cậy ≥ p" thay cho số lành tính: π nhỏ = ở mức tự tin này mô hình hiếm khi sai.)

**Bước 3 – Chọn ngưỡng α**
- Một lần chạy được chấm **nhiều lần** (mỗi tầm mỗi nguồn 1 lần, khoảng 20+ lần). Mỗi lần chấm là 1 cơ hội báo nhầm.
  Nếu đặt "mỗi lần chấm chỉ 1% báo nhầm" thì cả lần chạy sẽ báo nhầm nhiều hơn 1% rất nhiều.
- Vì vậy α chọn **theo cả lần chạy**: với mỗi lần chạy lành tính trong validation, lấy **π nhỏ nhất** nó từng đạt;
  chọn α lớn nhất sao cho **không quá 1%** số lần chạy lành tính có π nhỏ nhất ≤ α (`alpha_for_rate`, mục tiêu `TARGET_FPR = 0.01`).
- Một α **dùng chung cho mọi tầm**, vì π đã đưa mọi tầm về cùng thang đo.
- Chi tiết kỹ thuật (nêu ngắn): trên chính validation, π tính kiểu **bỏ-một-ra** (không đếm chính lần chạy đó) để α không bị chọn lạc quan.

**Bước 4 – Chạy theo thời gian (đây là phần "giây 1, giây 2, giây 3")**
```
thời gian ─▶  0s        1s          2s            3s           5s ...
sar           ·     [tầm 1s: π=0,40] [tầm 2s: π=0,22]  ·      [tầm 5s: π=0,02]
strace        [N=10: π=0,30] [N=20: π=0,09] [N=50: π=0,004 ≤ α] ──▶ BÁO ĐỘNG lúc ~2,5s, đoán họ = Mirai
pcap                         [N=1: π=0,50]      ...
```
- Cứ có dữ liệu đủ một tầm là chấm, tính π, so với α. **Lần đầu tiên π ≤ α** → báo động, ghi lại: thời điểm, nguồn, tầm, họ đoán.
- Không báo thì tiếp tục chờ thêm dữ liệu. Chạy hết mà không lần nào π ≤ α → kết luận "không phát hiện".
- Nếu chương trình dừng sớm (bản ghi ngắn) thì chấm thêm 1 lần lúc kết thúc.

**Bước 5 – Hợp nhất 3 nguồn**
- Luật **"any"** (nguồn nào trước): báo khi **bất kỳ** nguồn nào có π ≤ α → nhanh hơn.
- Luật **"2 of 3"**: báo khi **ít nhất 2 nguồn** cùng π ≤ α → chắc chắn hơn, chậm hơn.
- Luật 1 nguồn (chỉ strace, chỉ sar, chỉ pcap) để so sánh.

**Bước 6 (mở rộng) – Phản ứng theo nấc**: ghi nhận → cảnh báo → chặn (sinh lệnh iptables chặn Telnet) → cô lập.
Trong đồ án chỉ **sinh lệnh và ghi nhật ký**, không thực thi.

Code tương ứng: `src/realtime/stream_policy.py` (π, α, luật), `src/realtime/replay.py` (phát lại), `src/realtime/live.py` (chạy sống).

#### 2.10.5 Các chỉ số đánh giá online
| Chỉ số | Ý nghĩa |
|---|---|
| Tỉ lệ phát hiện (theo lần chạy) | % lần chạy mã độc có ít nhất 1 báo động |
| Tỉ lệ báo nhầm (theo lần chạy) | % lần chạy lành tính có **bất kỳ** báo động nào (mục tiêu ≤ 1%) |
| Nhận đúng họ | Báo động **đầu tiên** đoán đúng họ |
| Thời gian tới khi phát hiện (TTD) | Trung vị (giây hoặc số syscall), % phát hiện trong 10 giây đầu |
| Nguồn báo đầu tiên | strace / sar / pcap chiếm bao nhiêu % |
| Độ trễ xử lý | Từ lúc dữ liệu tới đến lúc có điểm (ms, trung vị và p99) |
| Tải CPU máy biên | % một nhân khi theo dõi nhiều máy cùng lúc |

---

## CHƯƠNG 3. THỰC NGHIỆM VÀ KẾT QUẢ

| Mục | Kết quả chính cần trình bày | Nguồn |
|---|---|---|
| 3.1 Môi trường thực nghiệm | Cấu hình máy, phiên bản Python/LightGBM, VMware + Ubuntu + QEMU | BCDK 3.8 |
| 3.2 So sánh mô hình | Bảng 6 mô hình; LightGBM 0,795, XGBoost 0,827 macro-F1; ma trận nhầm lẫn | BCDK 4.1 |
| 3.3 Đóng góp từng nguồn | Chỉ strace / chỉ sar / chỉ pcap / kết hợp | BCDK 4.2 |
| 3.4 Chọn đặc trưng & mô hình gọn | Đường K, K\*=100, bảng gọn vs đầy đủ, bộ F | BCDK 4.3, 4.11.1 |
| 3.5 SHAP | Top toàn cục, theo họ, ca cục bộ, độ ổn định, chi phí | BCDK 4.5 |
| 3.6 Tổng quát hóa giữa chip (LOAO) | ARM sụp đổ với bộ có sar; bộ F không báo nhầm lành tính | BCDK 4.6, README 8.2 |
| 3.7 Phát hiện sớm theo tầm | malfam: N=200 syscall đạt 0,64 so với 0,69 cả lần chạy; mô hình cả lần chạy áp lên tiền tố báo nhầm 100% | BCDK 4.7 |
| 3.8 Online trên dữ liệu phát lại (E9) | 84,2% lần chạy mã độc nhận đúng họ trong 10 giây đầu, trung vị 2,51 giây (luật any); Mirai/Benign báo nhầm 0,64–1,07% | BCDK 4.8.2 |
| 3.9 Online trên sandbox thật | 80/80 lượt chạy đủ; Mirai phát hiện 36/37, trung vị 4,8 giây; báo nhầm lành tính 10/40 | `docs/sandbox/01_architecture.md` |
| 3.10 Tải máy biên | 12 máy cùng lúc: ~1,4% một nhân, độ trễ trung vị 0,96 ms, p99 2,7 ms | BCDK 4.8.3 |
| 3.11 Giới hạn | Lối tắt của bộ dữ liệu; strace không có giờ (giả định U); lớp hiếm ít mẫu; báo nhầm lành tính trên sandbox còn cao; tập test đã dùng nhiều lần | BCDK 4.11, README 8.4 |

---

## KẾT LUẬN VÀ HƯỚNG PHÁT TRIỂN
- Đạt được: pipeline offline đầy đủ, chống rò rỉ dữ liệu; SHAP giúp **phát hiện lối tắt** và dẫn tới bộ đặc trưng bền hơn giữa các chip;
  hệ thống online chạy được end-to-end trên sandbox, phát hiện Mirai trong vài giây.
- Chưa đạt: báo nhầm lành tính trên sandbox còn cao (dữ liệu lành tính tự build khác môi trường CIC); họ hiếm còn yếu.
- Hướng phát triển: thu thêm dữ liệu cùng điều kiện cho cả lành tính và mã độc; hiệu chỉnh lại ngưỡng trên sandbox; bộ thu thập chạy ngay trên thiết bị.

---

## PHỤ LỤC A. Câu hỏi thầy có thể hỏi và ý trả lời ngắn

| Câu hỏi | Ý trả lời |
|---|---|
| File Parquet là gì, sao không dùng CSV? | Dạng bảng nén theo cột, nhỏ và đọc nhanh; strace 20–30 triệu dòng/chip, CSV quá nặng. |
| Một Hash nhiều dòng thì đưa vào mô hình thế nào? | Gom theo Hash, mỗi cột tính mean/std/max → 1 dòng/Hash (mục 2.5). |
| Làm sạch những gì? | Bỏ Unknown, thiếu nguồn, lớp quá hiếm; chuẩn hóa tên syscall; inf → NaN; điền thiếu học trên train (mục 2.3–2.4). |
| Accuracy 0,99 sao lại báo macro-F1? | Lệch lớp: Accuracy bị Benign/Mirai chi phối, macro-F1 coi lớp hiếm ngang lớp lớn. |
| Có rò rỉ dữ liệu không? | Chia theo Hash một lần; mọi tham số học trên train lưu trong `feature_contract.json`; test mở một lần. |
| SHAP dùng để làm gì ngoài vẽ hình? | Phát hiện lối tắt (cột đĩa sar, dấu khởi động) → chọn lại đặc trưng (bộ F, bỏ sar khi online). |
| π và α là gì? | π = tỉ lệ lành tính có điểm cao bằng/hơn điểm hiện tại; α = ngưỡng chọn trên validation để ≤ 1% lần chạy lành tính bị báo nhầm (mục 2.10.4). |
| Sao không dùng 1 mô hình cho mọi thời điểm? | Mô hình cả lần chạy áp lên vài giây đầu báo nhầm ~100% → cần mô hình theo tầm. |
| Có thật sự real-time không? | Máy biên xử lý ~1 ms/lần chấm; thời gian phát hiện tính từ lúc mẫu chạy; còn cộng độ trễ thu thập; QEMU chỉ đo tương đối. |

## PHỤ LỤC B. Bảng đối chiếu outline này ↔ bản Word `reports/BCDK_A02.docx`

| Outline này | Bản Word |
|---|---|
| Chương 1 (1.1–1.2) | Chương 1 |
| Chương 1 (1.3–1.8) | Chương 2 |
| Chương 2 (2.2–2.9) | Chương 3 mục 3.1–3.6 |
| Chương 2 (2.10) | Chương 3 mục 3.7 |
| Chương 3 | Chương 4 |

## PHỤ LỤC C. Code ở đâu

| Phần | File |
|---|---|
| Đọc dữ liệu, sinh đặc trưng | `src/offline/features.py`, `src/offline/data.py` |
| Chia dữ liệu | `src/offline/splits.py` |
| Mô hình | `src/offline/zoo.py` |
| SHAP | `src/offline/exp_explain.py`, `exp_shapstab.py` |
| Chọn đặc trưng | `src/offline/exp_select.py`, `exp_chooseset.py`, `exp_extrasets.py` |
| Phát hiện sớm / online (ngoại tuyến) | `src/offline/exp_early.py`, `exp_stream.py` |
| Online: đặc trưng cộng dồn, π/α, phát lại, chạy sống | `src/realtime/stream_features.py`, `stream_policy.py`, `replay.py`, `live.py` |
| Sandbox | `emu/sandbox/` (tài liệu `docs/sandbox/`) |
| Chạy cả pipeline | `src/run_offline.py` (xem `src/WALKTHROUGH.md`) |
