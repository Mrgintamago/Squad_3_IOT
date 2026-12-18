# Ví dụ tiền xử lý từng bước: từ dữ liệu thô đến 1 dòng đầu vào mô hình

Mẫu được dùng xuyên suốt:

| Thuộc tính | Giá trị |
|---|---|
| Hash | `ab6c9f3620bbe992c1fb8c605bb831fbf1792a6a7b27e7c7b40da0647648c0ad` |
| Nhãn (`MalwareFamily`) | Mirai |
| Kiến trúc (`Arch`) | MIPS |
| Số dòng thô | strace 2.161 dòng, sar 91 dòng, pcap 51 dòng |

Mọi con số trong file được lấy bằng chính code của repo (`src/offline/features.py`) chạy trên mẫu này. Cách chạy lại nằm ở cuối file.

---

## 0. Bộ dữ liệu có gì

- Bộ dữ liệu: **CIC-YNU-IoTMal 2026**. Repo có 12 file parquet = 4 kiến trúc × 3 nguồn, đặt ở `dataset/<kiến trúc>/{strace,sar,pcap}.parquet`.
- Mỗi mẫu (một chương trình, định danh bằng `Hash`) xuất hiện ở **cả 3 file**, và mỗi file có **nhiều dòng** cho mẫu đó.
- Cả 3 file có chung 3 cột: `Hash`, `MalwareFamily` (nhãn), `Arch` (kiến trúc).

| Nguồn | 1 dòng là gì | Mẫu này có |
|---|---|---|
| strace | Số lần mỗi lời gọi hệ thống xuất hiện trong **20 lời gọi gần nhất** | 2.161 dòng |
| sar | Tài nguyên máy (CPU, bộ nhớ, ổ đĩa, mạng…) đo trong **1 giây** | 91 dòng |
| pcap | Thống kê **10 gói tin mạng** liên tiếp | 51 dòng |

---

## 1. Dữ liệu thô strace: 22 dòng đầu của mẫu

File `description.xlsx` của bộ dữ liệu (sheet `strace`) ghi:

> Features begin with "Call_" counts the occurrence of the system call in the last 20 rows.

Nghĩa là **cột `Call_<tên>` = số lần lời gọi `<tên>` xuất hiện trong 20 lời gọi gần nhất**. Dữ liệu được tác giả bộ dữ liệu cung cấp sẵn ở dạng này; nhóm không có log strace gốc.

File strace của MIPS có **127 cột `Call_...`** cộng 3 cột chung. Trong 22 dòng đầu của mẫu này, chỉ **18 cột khác 0**. Bảng dưới đây hiện 18 cột đó (bỏ tiền tố `Call_` cho gọn); **109 cột còn lại đều bằng 0** trong 22 dòng này. Cột "Tổng" cộng toàn bộ 127 cột.

| Dòng | execve | rt_sigprocmask | rt_sigaction | socket | connect | getsockname | close | brk | setsockopt | fcntl | bind | listen | time | getpid | getppid | times | prctl | write | Tổng |
|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|---|
| 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 1 |
| 2 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 2 |
| 3 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 3 |
| 4 | 1 | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 4 |
| 5 | 1 | 1 | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 5 |
| 6 | 1 | 1 | 2 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 6 |
| 7 | 1 | 1 | 2 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 7 |
| 8 | 1 | 1 | 2 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 8 |
| 9 | 1 | 1 | 2 | 1 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 9 |
| 10 | 1 | 1 | 2 | 1 | 1 | 1 | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 10 |
| 11 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 11 |
| 12 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 12 |
| 13 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 13 |
| 14 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 14 |
| 15 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 0 | 15 |
| 16 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 0 | 16 |
| 17 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 0 | 17 |
| 18 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 0 | 18 |
| 19 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 1 | 0 | 0 | 0 | 19 |
| 20 | 1 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 0 | 0 | 20 |
| 21 | 0 | 1 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 1 | 0 | 20 |
| 22 | 0 | 0 | 2 | 2 | 1 | 1 | 1 | 2 | 1 | 2 | 1 | 1 | 1 | 1 | 1 | 1 | 1 | 1 | 20 |

### Cách đọc bảng

- **Dòng 1–19: cửa sổ chưa đầy.** Chương trình mới gọi được 1, 2, …, 19 lời gọi nên tổng chỉ là 1, 2, …, 19.
- **Dòng 20: cửa sổ đầy lần đầu**, tổng = 20. Dòng này đếm lời gọi số 1 đến số 20.
- **Từ dòng 21, cửa sổ trượt lên 1.** Mỗi dòng có thêm 1 lời gọi mới và bỏ đi lời gọi cũ nhất, nên tổng luôn bằng 20.
  - Dòng 20 → 21: `prctl` 0 → 1 (lời gọi mới vào), `execve` 1 → 0 (lời gọi số 1 ra).
  - Dòng 21 → 22: `write` 0 → 1 (vào), `rt_sigprocmask` 1 → 0 (lời gọi số 2 ra).

### Suy ngược ra chuỗi lời gọi gốc

So hai dòng liền nhau (dòng sau trừ dòng trước) sẽ thấy cột nào tăng thêm 1, tức lời gọi mới. Làm vậy cho 22 dòng ta dựng lại được 22 lời gọi đầu tiên của mẫu Mirai này:

| # | Lời gọi | # | Lời gọi | # | Lời gọi |
|---|---|---|---|---|---|
| 1 | execve | 9 | brk | 17 | time |
| 2 | rt_sigprocmask | 10 | brk | 18 | getpid |
| 3 | rt_sigaction | 11 | socket | 19 | getppid |
| 4 | rt_sigaction | 12 | setsockopt | 20 | times |
| 5 | socket | 13 | fcntl | 21 | prctl |
| 6 | connect | 14 | fcntl | 22 | write |
| 7 | getsockname | 15 | bind | | |
| 8 | close | 16 | listen | | |

Đây chỉ là cách để hiểu dữ liệu. Mô hình **không** dùng chuỗi này mà dùng các con số đếm.

---

## 2. Dữ liệu thô sar và pcap: 5 dòng đầu (chỉ hiện vài cột)

**sar**: 1 dòng = 1 giây. File sar của MIPS có 394 cột, trong đó 373 cột số được dùng làm đặc trưng. Cột `interval` và `timestamp` không dùng.

| Dòng | timestamp | cpu-load[0].usr | cpu-load[0].sys | cpu-load[0].idle |
|---|---|---|---|---|
| 1 | 2025-06-28 21:57:10 | 66,00 | 33,00 | 0,00 |
| 2 | 2025-06-28 21:57:11 | 48,00 | 52,00 | 0,00 |
| 3 | 2025-06-28 21:57:12 | 29,29 | 21,21 | 49,49 |
| 4 | 2025-06-28 21:57:13 | 2,02 | 1,01 | 96,97 |
| 5 | 2025-06-28 21:57:14 | 0,00 | 3,03 | 96,97 |

(`usr` = % CPU chạy mã người dùng, `sys` = % CPU chạy trong nhân, `idle` = % CPU rảnh.)

**pcap**: 1 dòng = 10 gói tin liên tiếp, 39 cột số.

| Dòng | Header_Length | Protocol Type | Telnet | Tot size |
|---|---|---|---|---|
| 1 | 7,6 | 1 | 0,2 | 63,6 |
| 2 | 12,4 | 6 | 0,6 | 62,4 |
| 3 | 7,6 | 1 | 0,2 | 129,2 |
| 4 | 8,4 | 17 | 0,1 | 204,9 |
| 5 | 9,2 | 17 | 0,1 | 261,2 |

---

## 3. Làm sạch dữ liệu: áp từng bước vào mẫu này

| Bước | Làm gì | Trên mẫu này | Trên toàn bộ dữ liệu |
|---|---|---|---|
| 3.1 | Chỉ giữ mẫu có **đủ 3 nguồn** và nhãn **khác Unknown** | Có đủ strace, sar, pcap; nhãn Mirai → **giữ** | 20.274 → **17.023** mẫu (trong 3.251 mẫu bị loại có 2.562 mẫu thiếu strace) |
| 3.2 | **Bỏ 23 cột tên bị cắt cụt** (description.xlsx ghi "Incomplete output due to program termination") | File MIPS có 3 cột loại này: `Call_rt_si`, `Call_setso`, `Call_wri`. Cả 3 đều bằng 0 ở mọi dòng của mẫu → bỏ | Ví dụ `Call_wri` là chữ "write" bị cắt giữa chừng; trong 29.993.871 dòng strace của MIPS chỉ **1 dòng** có giá trị khác 0 |
| 3.3 | **Gộp tên lời gọi** giữa các kiến trúc | `Call_rt_sigaction` → `sigaction`, `Call_rt_sigprocmask` → `sigprocmask`, `Call__newselect` → `select` | 181 tên gốc → **133 tên** sau khi gộp |
| 3.4 | Bỏ họ có **dưới 10 mẫu** (chỉ ở bài toán phân loại họ) | Mirai có hàng nghìn mẫu → không ảnh hưởng | Bỏ Tsunami (3), Agent (2), Rudedevil (1) |
| 3.5 | **Không dùng cột thời gian** làm đặc trưng | Mẫu này đo ngày 28/06/2025 | Mọi mẫu lành tính thu 01/2026, mọi mẫu mã độc thu năm 2025, nên dùng ngày tháng thì mô hình chỉ học "năm thu thập" |

### Bước 3.3 chi tiết: gộp tên như thế nào

Cùng một việc nhưng mỗi kiến trúc đặt tên lời gọi hơi khác, ví dụ ARM/x86 có `chown32`, MIPS có `chown`. Nếu không gộp, mô hình sẽ thấy hai cột khác nhau cho cùng một hành vi. Quy tắc trong `semantic_name()` (`src/offline/features.py`):

1. Bỏ dấu `_` ở đầu: `_newselect` → `newselect`
2. Bỏ tiền tố `rt_`: `rt_sigaction` → `sigaction`
3. Bỏ hậu tố `_time64`: `clock_nanosleep_time64` → `clock_nanosleep`
4. Bỏ hậu tố `32` / `64`: `fcntl64` → `fcntl`, `chown32` → `chown`
5. Bảng đổi tên: `mmap2` → `mmap`, `openat` → `open`, `newselect` → `select`, `set_tls` → `set_thread_area`, …

Nếu **hai cột gộp thành một tên** thì **cộng giá trị của chúng trên từng dòng**. Ví dụ ở MIPS:

- `Call_mmap` + `Call_mmap2` → `mmap`
- `Call_fcntl` + `Call_fcntl64` → `fcntl`

Với file MIPS: 127 cột `Call_` → bỏ 3 cột bị cắt còn 124 → gộp còn **117 tên**.

---

## 4. Gom nhiều dòng thành 1 dòng: mean, std, max

Mô hình cần **1 mẫu = 1 dòng**, nhưng mẫu này có 2.161 dòng strace (mẫu khác có số dòng khác). Vì vậy với **mỗi cột**, lấy toàn bộ giá trị của mẫu và tính 3 số:

| Số | Công thức | Ý nghĩa |
|---|---|---|
| mean | tổng ÷ N | Trung bình mỗi dòng có bao nhiêu |
| std | √( trung bình của (x − mean)² ), **chia cho N** (độ lệch chuẩn tổng thể, ddof=0) | Giá trị thay đổi nhiều hay ít giữa các dòng |
| max | giá trị lớn nhất | Lúc dày đặc nhất |

### 4.1. Tính tay trên 22 dòng đầu (chỉ để minh họa)

Cột `socket`, đọc từ bảng ở mục 1 (dòng 1 → 22):

```
0 0 0 0 1 1 1 1 1 1 2 2 2 2 2 2 2 2 2 2 2 2
```

Có 4 số 0, 6 số 1 và 12 số 2, N = 22.

| | Cách tính | Kết quả |
|---|---|---|
| **mean** | (0×4 + 1×6 + 2×12) ÷ 22 = 30 ÷ 22 | **1,364** |
| trung bình x² | (0²×4 + 1²×6 + 2²×12) ÷ 22 = 54 ÷ 22 | 2,4545 |
| mean² | 1,364² | 1,8595 |
| **std** | √(2,4545 − 1,8595) = √0,5950 | **0,771** |
| **max** | | **2** |

(Mẹo: trung bình của (x − mean)² = trung bình x² − mean², nên tính nhanh hơn.)

### 4.2. Tính thật trên toàn bộ 2.161 dòng của mẫu

Code làm đúng phép tính trên nhưng với **tất cả** 2.161 dòng.

**Cột `socket`**: 1.855 dòng = 0, 232 dòng = 1, 74 dòng = 2.

| | Cách tính | Kết quả |
|---|---|---|
| mean | (232 + 2×74) ÷ 2.161 = 380 ÷ 2.161 | **0,1758** |
| std | √(528 ÷ 2.161 − 0,1758²) = √(0,2443 − 0,0309) | **0,4620** |
| max | | **2** |

**Cột `sigaction`** (đã gộp từ `rt_sigaction`): 877 dòng = 0, 889 dòng = 1, 375 dòng = 2, 20 dòng = 3.

| | Cách tính | Kết quả |
|---|---|---|
| mean | (889 + 2×375 + 3×20) ÷ 2.161 = 1.699 ÷ 2.161 | **0,7862** |
| std | √(2.569 ÷ 2.161 − 0,7862²) = √(1,1888 − 0,6181) | **0,7554** |
| max | | **3** |

Kết quả: 2.161 số của cột `socket` được thay bằng **3 cột**: `strace_sem_socket_mean` = 0,1758, `strace_sem_socket_std` = 0,4620, `strace_sem_socket_max` = 2.

### 4.3. Làm y hệt cho sar và pcap

| Cột mới | Tính trên | Giá trị |
|---|---|---|
| `sar_cpu_load_0_usr_mean` | 91 dòng sar | 5,31 |
| `pcap_Telnet_mean` | 51 dòng pcap | 0,0843 |
| `pcap_Tot_size_mean` | 51 dòng pcap | 228,51 |

Với sar và pcap, giá trị vô cực hoặc NaN (ví dụ `Rate` khi chia cho 0) được **bỏ qua** khi tính, không bị coi là 0.

Câu lệnh SQL thật trong `_aggs()` (`src/offline/features.py`) cho mỗi cột:

```sql
avg(col)        AS <tên>_mean,
stddev_pop(col) AS <tên>_std,   -- chia cho N
max(col)        AS <tên>_max
... GROUP BY Hash
```

---

## 5. Ghép 3 nguồn thành 1 dòng 2.016 cột

| Nguồn | Số cột (hợp của 4 kiến trúc) | × 3 (mean, std, max) | Số đặc trưng |
|---|---|---|---|
| strace | 133 tên lời gọi | × 3 | 399 |
| sar | 500 cột | × 3 | 1.500 |
| pcap | 39 cột | × 3 | 117 |
| **Tổng** | | | **2.016** |

Một mẫu MIPS không có đủ mọi cột của 4 kiến trúc, nên phải điền chỗ trống:

| Chỗ trống | Mẫu này | Điền gì | Vì sao |
|---|---|---|---|
| Lời gọi không có trên MIPS | 133 − 117 = 16 tên → 48 cột | **0** | Không có cột = chương trình không gọi lời gọi đó = gọi 0 lần |
| Cột sar không có trên MIPS (ví dụ `interrupts[13].intr`: máy ảo ARM có đường ngắt số 13, máy ảo MIPS không có) | 500 − 373 = 127 cột → 381 cột | **để trống (NaN)** | Chỉ số đó không đo được trên máy này, không phải bằng 0 |

**Code làm việc này thế nào:** `build_full()` tính bảng đặc trưng riêng cho từng kiến trúc, rồi nối 4 bảng bằng `pd.concat`. Lệnh nối xếp các cột **theo tên**: cột nào một kiến trúc không có thì các dòng của kiến trúc đó nhận NaN. Sau đó code đổi NaN của các cột `strace_*` thành 0, còn NaN của sar giữ nguyên. Ví dụ `strace_sem_vfork_*` chỉ có ở ARM và x86, nên mẫu MIPS nhận 0.

(Sar có 500 cột chứ không phải 499 vì `filesystems[0].Iused` và `filesystems[0].%Iused` sau khi làm sạch tên trùng nhau, nên một cột được đánh thêm số để phân biệt.)

**Kết quả: mẫu `ab6c9f36…` còn đúng 1 dòng** (6 trong 2.016 cột):

| Hash | Nhãn | socket_mean | socket_max | read_max | cpu usr_mean | Telnet_mean | Tot size_mean |
|---|---|---|---|---|---|---|---|
| ab6c9f36… | Mirai | 0,1758 | 2 | 13 | 5,31 | 0,0843 | 228,51 |

---

## 6. Đầu vào của mô hình

Làm như vậy cho cả 17.023 mẫu, ta được **bảng 17.023 dòng × 2.016 cột**, cộng cột nhãn. Ba dòng thật:

| Hash | Nhãn | socket_mean | socket_max | read_max | cpu usr_mean | Telnet_mean | Tot size_mean |
|---|---|---|---|---|---|---|---|
| ab6c9f36… | Mirai | 0,1758 | 2 | 13 | 5,31 | 0,0843 | 228,51 |
| 09029ba1… | Benign | 0,3967 | 1 | 4 | 7,23 | 0 | 201,66 |
| e7245f61… | Gafgyt | 0,1128 | 3 | 7 | 44,13 | 0,2964 | 77,67 |

### 6.1. Chia train / validation / test theo Hash

- Tỉ lệ 64% / 16% / 20%, phân tầng theo họ và kiến trúc, seed 42, mã phép chia `12c71c5d`.
- Train 10.894 mẫu, validation 2.724, test 3.405.
- Chia **theo Hash**, nên mỗi mẫu chỉ nằm ở một phần. **Mẫu `ab6c9f36…` nằm trong tập train.**

### 6.2. Xử lý ô trống (NaN) trước khi đưa vào mô hình

| Mô hình | Cách xử lý NaN |
|---|---|
| Logistic Regression | Điền trung vị của cột (tính trên train), rồi chuẩn hóa bằng `StandardScaler` |
| Decision Tree, Random Forest | Điền trung vị của cột (tính trên train) |
| XGBoost, LightGBM | Giữ nguyên NaN, thuật toán tự xử lý |

### 6.3. Trọng số lớp (xử lý mất cân bằng)

Ở bài toán family, tập train có N = 10.889 mẫu thuộc C = 5 lớp. Trọng số mỗi mẫu là w = N ÷ (C × số mẫu của lớp đó):

| Lớp | Số mẫu train | Trọng số mỗi mẫu | Tổng trọng số của lớp |
|---|---|---|---|
| Benign | 5.967 | 10.889 ÷ (5 × 5.967) = 0,365 | ≈ 2.178 |
| Mirai | 4.715 | 10.889 ÷ (5 × 4.715) = **0,462** | ≈ 2.178 |
| DarkNexus | 140 | 15,56 | ≈ 2.178 |
| Gafgyt | 38 | 57,31 | ≈ 2.178 |
| Generic | 29 | 75,10 | ≈ 2.178 |

Khi huấn luyện, **mẫu `ab6c9f36…` được tính là 0,462 mẫu**, còn một mẫu Gafgyt được tính là 57,31 mẫu. Nhờ vậy mỗi lớp có tổng trọng số bằng nhau và mô hình không chỉ đoán lớp đông nhất.

- Logistic Regression, Decision Tree, Random Forest, LightGBM dùng `class_weight="balanced"`.
- XGBoost dùng `sample_weight` tính bằng `compute_sample_weight("balanced")`.
- Majority (mô hình luôn đoán lớp đông nhất) không dùng trọng số. Nó đạt accuracy ≈ 54,8% nhưng macro-F1 chỉ 0,142.

---

## 7. Tóm tắt một dòng

```
2.161 dòng strace + 91 dòng sar + 51 dòng pcap   (dữ liệu thô của 1 mẫu)
   → làm sạch: bỏ 3 cột bị cắt, gộp tên lời gọi (127 → 117 tên trên MIPS)
   → mỗi cột tính mean, std, max
   → ghép 3 nguồn: 1 dòng 2.016 số (+ nhãn Mirai)
   → nằm trong tập train, trọng số 0,462, đưa vào 6 mô hình
```

---

## Cách chạy lại các con số trong file

```bash
python3 -c "
import duckdb
H = 'ab6c9f3620bbe992c1fb8c605bb831fbf1792a6a7b27e7c7b40da0647648c0ad'
print(duckdb.sql(f'''SELECT count(*), avg(Call_socket), stddev_pop(Call_socket), max(Call_socket)
                     FROM read_parquet('dataset/mips/strace.parquet') WHERE Hash = '{H}' ''').fetchall())
"
```

Kết quả mong đợi: `[(2161, 0.1758…, 0.4619…, 2)]`.
