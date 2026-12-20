# CHƯƠNG 2: MÔ HÌNH ĐỀ XUẤT (bản nháp theo từng mục, 20/12/2026)

> Tệp gộp các nội dung đã duyệt ở `ghi_chu_thong_nhat_sua_bao_cao.md` (bước 2–7, 9) với phần còn đúng của báo cáo
> ngắn, viết theo quy ước văn phong và bảng thuật ngữ đã chốt. Duyệt theo từng mục cấp hai (2.1, 2.2); mục nào duyệt
> xong mới đưa vào docx. Dòng `@@giữ_hình …` nghĩa là giữ nguyên hình / sơ đồ của báo cáo hiện tại; `@@vẽ_lại …` là
> hình vẽ lại từ dữ liệu (script `docs/review/scripts/tamhv14_figures.py`). Số tài liệu tham khảo [Nx], [Mx], [Gx],
> [Q1] được đánh số lại ở đợt cuối.

Mô hình đề xuất gồm hai phần (Sơ đồ 2.1). Phần ngoại tuyến làm việc trên toàn bộ dữ liệu đã thu của bộ dữ liệu: tiền
xử lý, chia dữ liệu, huấn luyện, so sánh mô hình, lựa chọn đặc trưng và giải thích bằng SHAP. Phần trực tuyến phát hiện
mã độc trong lúc mẫu đang chạy. Mọi mô hình đều được huấn luyện ngoại tuyến; phần trực tuyến chỉ nạp mô hình, tập hiệu
chỉnh và ngưỡng đã chọn để chấm điểm (mục 1.8).

@@vẽ_lại so_do_2_1 | Sơ đồ 2.1: Tổng quan mô hình đề xuất: phần ngoại tuyến và phần trực tuyến

## 2.1 Mô hình phát hiện ngoại tuyến

Kết quả cuối của phần ngoại tuyến là hai mô hình cho bài toán family: mô hình LightGBM trên bảng 2.016 đặc trưng
(300 cây, độ sâu 8) và mô hình gọn K\* = 100 (100 đặc trưng, 50 cây, độ sâu 4). Các phép so sánh khác trong mục này và
mục 3.1 (sáu mô hình, các bộ đặc trưng, giữ lại một kiến trúc) là thử nghiệm dùng để lựa chọn và kiểm tra; dòng nguồn
dưới mỗi bảng ghi rõ thử nghiệm và tệp kết quả tương ứng.

### 2.1.1 Dữ liệu đầu vào

Bộ dữ liệu gồm 12 tệp parquet, mỗi kiến trúc ba tệp strace, sar, pcap (mục 1.4, Bảng 1.2). Parquet [21] lưu bảng theo
cột và có nén: giá trị của cùng một cột được lưu liền nhau, nên chương trình đọc được riêng các cột cần thiết mà không
phải đọc cả tệp. Điều này cần thiết vì riêng tệp strace có từ 22 đến 30 triệu dòng mỗi kiến trúc. Nhóm dùng DuckDB để
truy vấn trực tiếp trên tệp parquet, không nạp toàn bộ dữ liệu vào bộ nhớ.

Các dòng của một mẫu nằm liền nhau trong tệp (Sơ đồ 2.2). Ví dụ mẫu Mirai có Hash bắt đầu bằng ab6c9f36, chạy trên
MIPS, chiếm 2.161 dòng strace (dòng 22.095.819 đến 22.097.979 của tệp), 91 dòng sar và 51 dòng pcap. Ba nguồn không
đồng bộ thời gian với nhau (mục 1.3) và số dòng khác nhau giữa các mẫu. Vì vậy đơn vị để phân loại và để chia dữ liệu
là mẫu (Hash), không phải từng dòng.

@@giữ_hình Sơ đồ 2.2

### 2.1.2 Cách xử lý của các công trình trước và lựa chọn của nhóm

Trước khi thiết kế quy trình, nhóm tham khảo cách các công trình trước xử lý bộ dữ liệu và các vấn đề được ghi nhận
(Bảng 2.1).

*Bảng 2.1: Cách xử lý của các công trình trước và lựa chọn của nhóm*

| Nguồn tham khảo | Cách xử lý và vấn đề ghi nhận | Lựa chọn của nhóm |
|---|---|---|
| Bài báo công bố bộ dữ liệu [5] | Phát hành dữ liệu ở mức dòng (cửa sổ) cho từng nguồn; mỗi mẫu gồm nhiều dòng | Tổng hợp mỗi mẫu thành một dòng; đánh giá theo mẫu |
| Zhang và cộng sự, bản thảo 2026 [20] | Chia ngẫu nhiên theo dòng làm mọi cửa sổ kiểm thử đều có cửa sổ cùng mẫu trong tập huấn luyện (rò rỉ); khi chia theo mẫu, 15,8% mẫu tấn công không bị phát hiện | Chia theo Hash; báo cáo kết quả theo mẫu |
| Arp và cộng sự [2]; Pendlebury và cộng sự [17] | Các sai lầm phổ biến: tiền xử lý trên toàn bộ dữ liệu trước khi chia, chọn tham số trên tập kiểm thử, mô hình học tương quan giả | Tham số tiền xử lý chỉ học trên tập huấn luyện; lựa chọn trên tập kiểm định; kiểm tra lối tắt |
| Báo cáo thực tập của nhóm | Điền giá trị thiếu và lọc cột trên toàn bộ dữ liệu trước khi chia; mô hình LSTM dùng phép chia khác mô hình cây | Sửa lại toàn bộ; mọi mô hình dùng chung một tệp chia có mã định danh |

Nguồn: nhóm tổng hợp. Số liệu của [20] lấy từ bản tóm tắt của bản thảo chưa qua bình duyệt.

### 2.1.3 Quy trình tiền xử lý sáu bước

Tiền xử lý biến dữ liệu thô nhiều dòng của mỗi mẫu thành một dòng đặc trưng. Quy trình gồm sáu bước, trình bày theo
đúng thứ tự trong mã nguồn (Bảng 2.2); các mục 2.1.4 đến 2.1.6 trình bày chi tiết từng bước. Mọi phép tính ở bước 1–4
được thực hiện riêng cho từng Hash, nên kết quả không phụ thuộc vào việc chia dữ liệu và không gây rò rỉ.

*Bảng 2.2: Sáu bước tiền xử lý*

| Bước | Việc thực hiện | Ví dụ (mẫu ab6c9f36, MIPS) hoặc kết quả | Mã nguồn |
|---|---|---|---|
| 1. Đọc dữ liệu thô | Đọc 12 tệp bằng DuckDB; kiểm tra các dòng của mỗi Hash nằm liền nhau; chỉ giữ cột số (bỏ cột chuỗi của sar và cột thời gian) | 2.161 dòng strace, 91 dòng sar, 51 dòng pcap | `features.py`: `_check_contiguous`, `_numeric_cols` |
| 2. Làm sạch cột strace | Bỏ 23 cột bị cắt cụt tên; chuẩn hóa tên cột lời gọi hệ thống, cộng số đếm của các biến thể theo từng dòng; với sar, pcap, giá trị vô cực coi là thiếu | MIPS: 127 → 124 → 117 cột lời gọi | `truncated_calls`, `semantic_name`, `_sem_expr`, `_aggs` |
| 3. Tổng hợp theo Hash | Mỗi cột số → ba đặc trưng mean, std, max | `strace_sem_socket`: 0,1758 / 0,4620 / 2 | `_full_strace`, `_full_sar`, `_full_pcap` |
| 4. Ghép một bảng | Ghép ba nguồn theo Hash và bốn kiến trúc theo hợp cột; lời gọi không có ở kiến trúc → 0, bộ đếm sar không có → giá trị thiếu | 48 đặc trưng strace = 0, 381 đặc trưng sar thiếu | `_merge_modalities`, `build_full` |
| 5. Căn chỉnh và chọn mẫu | Giữ Hash có đủ ba nguồn và nhãn khác Unknown; bài toán family, malfam bỏ họ dưới 10 Hash | 20.274 → 17.023 Hash | `data.py`: `aligned`, `frequent_families` |
| 6. Đầu vào mô hình | Bảng 17.023 × 2.016; chia 64/16/20; xử lý giá trị thiếu theo từng mô hình | — | `splits.py`, `zoo.py` |

Nguồn: mã nguồn `src/offline/` của nhóm; số dòng mã ghi ở Phụ lục E.

### 2.1.4 Làm sạch cột strace: cột bị cắt cụt và chuẩn hóa tên

**Cột bị cắt cụt tên.** Tệp mô tả `description.xlsx` của bộ dữ liệu đánh dấu 23 cột strace là "Incomplete output due
to program termination", ví dụ `Call_g`, `Call_gett`, `Call_wri`. Nguyên nhân nằm ở quy trình thu: khi hết thời gian
phân tích, sandbox dừng strace bằng lệnh `kill -9` [32], nên dòng cuối của nhật ký có thể bị cắt giữa tên lời gọi và bộ
chuyển đổi tạo ra một cột mới mang tên bị cắt. Kiểm tra trên dữ liệu gốc (Bảng 2.3) cho thấy 23 cột này chỉ nhận giá
trị 0 hoặc 1, khác 0 ở tổng cộng 28 dòng trên 77,8 triệu dòng, thuộc 28 Hash (24 Mirai, 2 DarkNexus, 2 Benign), và cả
28 dòng đều là dòng cuối cùng của Hash tương ứng.

*Bảng 2.3: Các cột strace bị cắt cụt tên theo kiến trúc*

| Kiến trúc | Số cột bị cắt | Tổng số dòng strace | Số dòng khác 0 | Số Hash khác 0 (nhãn) | Dòng khác 0 là dòng cuối của Hash |
|---|---|---|---|---|---|
| ARM | 12 | 21.989.296 | 15 | 15 (Mirai 14, Benign 1) | 15/15 |
| MIPS | 3 | 29.993.871 | 3 | 3 (DarkNexus 1, Benign 1, Mirai 1) | 3/3 |
| MIPSEL | 0 | 27.622.368 | 0 | 0 | — |
| x86 | 9 | 25.854.653 | 10 | 10 (Mirai 9, DarkNexus 1) | 10/10 |

Nguồn: phân tích miền giá trị của nhóm (`docs/review/tamhv14_domain/tamhv14_truncated_23.csv`); cột `Call_g` có ở cả ARM
và x86 nên tổng là 24 cặp cột – kiến trúc. Danh sách đủ 23 cột ở Phụ lục F.

Tiêu chí loại không phải là "hiếm": trong dữ liệu còn 304 cặp cột – kiến trúc khác chỉ khác 0 ở không quá 70 Hash (ví
dụ `shmget`, `shmat` ở Mirai) và vẫn được giữ, vì đó là lời gọi hoặc bộ đếm hợp lệ. 23 cột bị loại vì thỏa đồng thời
hai điều kiện: tên không phải tên lời gọi hệ thống hợp lệ, và giá trị khác 0 luôn nằm ở dòng cuối của bản ghi (100%, so
với 11,2% ở các cột rải rác được giữ), đúng dấu vết của việc ngắt ghi. Chỉ cột bị loại; không dòng hay mẫu nào bị loại
ở bước này. Chỉ 8/23 cột suy ra được duy nhất tên đầy đủ (ví dụ `Call_cloc` → `clock_gettime`); 15 cột còn lại có
nhiều ứng viên (`Call_g` có hơn 14), nên các cột không được ghép về tên đầy đủ. Ảnh hưởng đã được đo: khi thêm lại 69
đặc trưng của 23 cột này, macro-F1 của LightGBM bài toán family không đổi (kiểm định 0,7589, kiểm thử 0,7951).

**Chuẩn hóa tên cột lời gọi hệ thống.** Cùng một lời gọi có thể mang tên khác nhau giữa các kiến trúc và giữa các
phiên bản nhân Linux (mục 1.2), vì vậy cột `Call_mmap2` của MIPS và cột `Call_mmap` của x86 ghi cùng một chức năng
nhưng là hai cột khác nhau. Đồ án đưa các biến thể này về một tên chung, chỉ áp dụng cho cột strace (tên cột sar, pcap
giữ nguyên), bằng hai quy tắc: (1) cắt theo mẫu: bỏ dấu `_` ở đầu, tiền tố `rt_`, hậu tố `_time64` và hậu tố `32`,
`64`; (2) tra bảng bí danh cho các biến thể có tên khác hẳn (`mmap2` → `mmap`, `openat` → `open`, `set_tls` →
`set_thread_area`, …). Mỗi biến thể được đối chiếu với trang hướng dẫn Linux [N2] hoặc mã nguồn glibc [N3]; danh sách đủ
181 tên gốc, quy tắc áp dụng, tên chung và căn cứ được trình bày ở Phụ lục G. Trong cùng một kiến trúc, các biến thể của
cùng một lời gọi được cộng số đếm theo từng dòng; ví dụ trên ARM, `fstat` là tổng của `fstat`, `fstat64` và
`fstatat64`.

Thuật ngữ "chuẩn hóa" được dùng thay cho "phân loại lại" vì bước này không thay đổi nhãn của mẫu, chỉ đưa các tên khác
nhau của cùng một lời gọi về một tên. Sau khi bỏ 23 cột bị cắt cụt và chuẩn hóa, số tên lời gọi giảm từ 181 xuống 133
(Bảng 2.4); số lời gọi có ở cả bốn kiến trúc tăng từ 87 lên 92, tức có 5 lời gọi trước đây mang tên khác nhau giữa các
kiến trúc nay được nhận ra là chung. 37 tên được đổi, chia thành sáu nhóm (Bảng 2.5), không tên nào thiếu căn cứ.

*Bảng 2.4: Số tên cột lời gọi hệ thống trước và sau chuẩn hóa*

| Kiến trúc | Tên gốc | Sau khi bỏ 23 cột cắt cụt | Sau chuẩn hóa | Số tên đổi | Tên chung từ ≥ 2 cột |
|---|---|---|---|---|---|
| ARM | 131 | 119 | 109 | 28 | 9 |
| MIPS | 127 | 124 | 117 | 18 | 7 |
| MIPSEL | 129 | 129 | 121 | 21 | 8 |
| x86 | 132 | 123 | 115 | 29 | 8 |
| Hợp (∪) bốn kiến trúc | 181 | 158 | 133 | 37 | — |
| Giao (∩) bốn kiến trúc | 87 | 87 | 92 | — | — |

Nguồn: `docs/review/tamhv14_rename/tamhv14_per_arch.csv`, sinh từ đúng các hàm của `features.py`.

*Bảng 2.5: Sáu nhóm biến thể tên lời gọi hệ thống*

| Nhóm biến thể | Số tên | Ví dụ tên gốc | Căn cứ |
|---|---|---|---|
| Bản 64 bit trên kiến trúc 32 bit (độ dời, kích thước tệp, thời gian) | 13 | `_llseek`, `mmap2`, `fcntl64`, `stat64`, `clock_gettime64` | man-pages llseek, mmap2, fcntl, stat; glibc `clock_gettime.c` |
| Mã người dùng, nhóm 32 bit (bản cũ chỉ 16 bit) | 7 | `chown32`, `getuid32`, `setgid32` | man-pages chown, getuid, setgid |
| Tín hiệu thời gian thực (`rt_`) | 4 | `rt_sigaction`, `rt_sigprocmask` | man-pages sigaction, sigprocmask |
| Cùng hàm thư viện, nhân đặt tên lời gọi khác | 5 | `_newselect`, `ugetrlimit`, `pread64` | syscalls(2), pread(2), getrlimit(2) |
| Bản mới thêm tham số hoặc cờ | 7 | `openat`, `pipe2`, `fstatat64` | man-pages open, pipe; glibc `fstat64.c` |
| Tên riêng của kiến trúc | 1 | `set_tls` (ARM) | syscalls(2); glibc `TLS_INIT_TP` |

Nguồn: `docs/review/tamhv14_rename/tamhv14_names.csv`, `tamhv14_sources.csv` (câu trích nguyên văn từng nguồn); dạng
so sánh trước – sau ở `tamhv14_rename_diff.txt`.

**Chuẩn hóa có làm mất ý nghĩa của lời gọi không.** Bộ dữ liệu chỉ ghi số lần gọi trong cửa sổ, không ghi đối số, cờ
hay giá trị trả về (mục 1.4); khác biệt giữa hai biến thể (đơn vị độ dời của `mmap2`, cờ của `pipe2`, …) nằm ở đối số
nên vốn không có trong dữ liệu. Thông tin duy nhất bị mất là biến thể nào được dùng, và thông tin này phản ánh thư viện C
cùng bộ công cụ biên dịch hơn là hành vi (Bảng 2.6): trên MIPS, cả 2.617 mẫu lành tính chỉ dùng `fcntl64`, trong khi
1.475 mẫu Mirai dùng `fcntl`. Giữ tên gốc vì vậy tạo điều kiện cho lối tắt (mục 1.8). Một số cặp có thể khác chức năng
(`unlinkat` có thể là `rmdir`, `fstatat64` có thể là `stat`), nhưng chỉ xuất hiện ở 2–5 Hash; đây là hạn chế được ghi
nhận.

*Bảng 2.6: Biến thể tên được dùng theo nhãn (số Hash có giá trị khác 0)*

| Kiến trúc | Tên chung | Biến thể cũ: Benign / Mirai | Biến thể mới: Benign / Mirai |
|---|---|---|---|
| MIPS | fcntl | `fcntl`: 0 / 1.475 | `fcntl64`: 2.617 / 101 |
| x86 | mmap | `mmap`: 0 / 837 | `mmap2`: 2.570 / 142 |
| MIPS | pipe | `pipe`: 509 / 34 | `pipe2`: 1.688 / 0 |

Nguồn: `docs/review/tamhv14_rename/tamhv14_merged_within_arch.csv`.

Thử nghiệm so sánh bảng đặc trưng dùng tên gốc (2.160 đặc trưng) với bảng đã chuẩn hóa (2.016 đặc trưng), LightGBM bài
toán family: trên phép chia chính, kết quả kiểm định và kiểm thử đi ngược chiều nhau (0,7850 → 0,7589 và 0,7535 →
0,7951) và khoảng tin cậy chồng nhau, nên không kết luận được chuẩn hóa tốt hơn hay kém hơn; khi giữ lại một kiến trúc
làm tập kiểm thử, chuẩn hóa tăng rõ ở ARM (0,233 → 0,312, khoảng tin cậy không chồng nhau) và x86 (0,532 → 0,565), là
hai kiến trúc có nhiều tên khác biệt nhất. Nguồn: `outputs/results/offline/benchmark/summary.csv`,
`outputs/results/offline/crossarch/macro_f1_table.csv`.

### 2.1.5 Tổng hợp theo mẫu và ghép bảng bốn kiến trúc

**Tổng hợp theo mẫu.** Mô hình học máy dạng bảng cần mỗi mẫu là một dòng có số cột cố định, trong khi mỗi mẫu có số
dòng khác nhau. Vì vậy với mỗi mẫu và mỗi cột số, ba thống kê được tính trên tất cả các dòng của mẫu (Sơ đồ 2.3):

- **trung bình (mean)**: lời gọi hoặc đại lượng đó xuất hiện thường xuyên đến mức nào;
- **độ lệch chuẩn (std**, chia cho số dòng): mức dao động, ví dụ chương trình hoạt động đều hay theo từng đợt;
- **cực đại (max)**: mức cao nhất từng đạt, ví dụ một đợt gửi gói tin dày đặc.

Ví dụ cột `Call_socket` của mẫu Mirai ab6c9f36 có 2.161 giá trị (năm dòng đầu là 0, 0, 0, 0, 1), cho ra ba đặc trưng
`strace_sem_socket_mean` = 0,1758, `strace_sem_socket_std` = 0,4620 và `strace_sem_socket_max` = 2. Ở đây "cột" chỉ cột
của tệp dữ liệu thô, "đặc trưng" chỉ cột của bảng đầu vào sau khi tổng hợp.

@@giữ_hình Sơ đồ 2.3

Số đặc trưng được tính như sau: strace có 133 tên lời gọi × 3 thống kê = 399 đặc trưng; sar có 500 cột (hợp của bốn
kiến trúc sau khi bỏ cột chuỗi) × 3 = 1.500 đặc trưng; pcap có 39 cột × 3 = 117 đặc trưng. Tổng cộng 2.016 đặc trưng.
Hệ số 3 là ba thống kê, không liên quan tới số kiến trúc. Tên đặc trưng có dạng `strace_sem_<lời gọi>_<thống kê>`,
`sar_<bộ đếm>_<thống kê>`, `pcap_<trường>_<thống kê>`; chữ "sem" cho biết tên lời gọi đã được chuẩn hóa. Bảng 2.7 trích
một phần bảng đầu vào với giá trị thật của ba mẫu.

*Bảng 2.7: Trích bảng đầu vào của mô hình (giá trị thật, 6 trong 2.016 đặc trưng)*

| Hash | Nhãn | socket_mean | socket_max | read_max | cpu usr_mean | Telnet_mean | Tot size_mean |
|---|---|---|---|---|---|---|---|
| ab6c9f36… | Mirai | 0,1758 | 2 | 13 | 5,31 | 0,0843 | 228,51 |
| 09029ba1… | Benign | 0,3967 | 1 | 4 | 7,23 | 0 | 201,66 |
| e7245f61… | Gafgyt | 0,1128 | 3 | 7 | 44,13 | 0,2964 | 77,67 |

Tên đầy đủ: `strace_sem_socket_mean`, `strace_sem_socket_max`, `strace_sem_read_max`, `sar_cpu_load_0_usr_mean`,
`pcap_Telnet_mean`, `pcap_Tot_size_mean`. Nguồn: bảng đặc trưng của nhóm.

**Ghép bốn kiến trúc theo hợp cột.** Với nguồn s và kiến trúc a, ký hiệu C_a^s là tập tên cột số. Bảng đầu vào dùng hợp
U^s = C_ARM^s ∪ C_MIPS^s ∪ C_MIPSEL^s ∪ C_x86^s; giao I^s = C_ARM^s ∩ … ∩ C_x86^s là các cột có ở cả bốn kiến trúc (Bảng
2.8). Một cột thuộc U^s nhưng không có ở kiến trúc a được xử lý theo ý nghĩa của nguồn: với strace, lời gọi không có cột
nghĩa là không xảy ra, nên điền 0; với sar, bộ đếm không có cột nghĩa là không tồn tại trên phần cứng giả lập, nên để
trống (giá trị thiếu), không điền 0. Ví dụ mẫu ab6c9f36 (MIPS) có 48 đặc trưng strace bằng 0 (16 lời gọi không có ở MIPS
× 3) và 381 đặc trưng sar thiếu (127 bộ đếm không có ở MIPS × 3).

*Bảng 2.8: Số cột số theo kiến trúc, hợp và giao*

| Nguồn | ARM | MIPS | MIPSEL | x86 | Hợp U | Giao I |
|---|---|---|---|---|---|---|
| strace (tên chung) | 109 | 117 | 121 | 115 | 133 | 92 |
| sar (tên gốc) | 443 | 373 | 373 | 374 | 500 | 313 |
| pcap | 39 | 39 | 39 | 39 | 39 | 39 |

Nguồn: `docs/review/tamhv14_crossarch/tamhv14_sets.csv`.

Ghép hai cột cùng tên c của hai kiến trúc thành một đặc trưng chỉ hợp lệ khi thỏa hai điều kiện: (Đ1) cùng nghĩa: được
tính bằng cùng một công thức trên cùng một loại đối tượng (cùng lời gọi, cùng bộ đếm của cùng thiết bị, cùng trường của
gói tin); (Đ2) cùng miền giá trị: cùng kiểu, cùng đơn vị, khoảng giá trị so sánh được. Kết quả kiểm tra theo từng nguồn:

- **strace thỏa Đ1 và Đ2.** Lời gọi hệ thống là giao diện của nhân Linux, giống nhau về chức năng trên mọi kiến trúc;
  khác biệt chỉ ở tên và số hiệu, đã được chuẩn hóa ở mục 2.1.4. Tài liệu QEMU dùng chính lập luận này để dịch lời gọi
  hệ thống giữa các kiến trúc [Q1]. Mọi cột là số nguyên từ 0 đến 20 ở cả bốn kiến trúc; không cột nào có khoảng giá trị
  [phân vị 1, phân vị 99] rời nhau giữa hai kiến trúc.
- **pcap thỏa Đ1 và Đ2.** 39 cột do cùng một bộ chuyển đổi tính trên máy chủ, từ gói tin bắt ở card mạng ảo, không phụ
  thuộc kiến trúc của máy ảo; không cột nào có khoảng giá trị rời nhau.
- **sar chỉ thỏa một phần.** Tên cột do công cụ sadf sinh theo hai kiểu. *Cột vô hướng* (193 cột, ví dụ
  `memory.memfree`) là một đại lượng của cả máy nên thỏa Đ1, nhưng 24 cột không thỏa Đ2 do cấu hình máy ảo khác nhau:
  máy ảo ARM, MIPS có khoảng 128 MiB bộ nhớ, MIPSEL, x86 khoảng 512 MiB. *Cột theo chỉ số* (ví dụ
  `network.net-dev[1].rxpck`) chỉ thiết bị thứ k theo thứ tự sadf liệt kê; thiết bị cụ thể do cột định danh cùng nhóm
  cho biết, và thứ tự này khác nhau giữa các kiến trúc (Bảng 2.9). Trong 313 cột sar chung có 193 cột vô hướng, 55 cột
  theo chỉ số cùng thiết bị và 65 cột theo chỉ số khác thiết bị, tức không thỏa Đ1.

*Bảng 2.9: Thiết bị ứng với cùng một chỉ số cột sar ở bốn kiến trúc*

| Nhóm, chỉ số | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| `network.net-dev[1]` | eth1 | eth0 | eth0 | eth0 |
| `network.net-dev[2]` | br-lan | hwsim0 | hwsim0 | br-lan |
| `disk[0]` | dev254-0 | sda | sda | sda |
| `interrupts[2]` | ngắt 1 | ngắt 2 | ngắt 2 | ngắt 1 |
| `interrupts[9]` | ngắt 8 | ngắt 20 | ngắt 20 | ngắt 15 |

Nguồn: `docs/review/tamhv14_crossarch/tamhv14_sar_identity.csv` (đủ các nhóm và chỉ số); phân loại từng cột ở
`tamhv14_sar_columns.csv`.

Mã hiện tại ghép sar theo tên cột gốc, kể cả 65 cột lệch thiết bị. Ảnh hưởng tới kết quả: mô hình gọn K\* = 100 có 38
đặc trưng sar, trong đó 9 đặc trưng thuộc cột lệch thiết bị (ví dụ `sar_disk_0_avgqu_sz_mean`); 50 đặc trưng có SHAP
cao nhất của mô hình LightGBM có 4 đặc trưng loại này; mô hình trực tuyến `bo100_nosar` không dùng sar nên không bị ảnh
hưởng. Đây là hạn chế của bảng đặc trưng ngoại tuyến; hướng sửa (ghép sar theo tên thiết bị, bỏ cột định danh, quy các
cột dung lượng về tỉ lệ) được nêu ở phần hướng phát triển. Việc lệch thiết bị không phải là nguồn gốc của lối tắt sar
(mục 2.1.7): khi bỏ hết các cột lệch, sar vẫn đoán đúng kiến trúc với macro-F1 1,000.

### 2.1.6 Căn chỉnh ba nguồn và chọn mẫu

**Căn chỉnh ba nguồn.** Chỉ các Hash có đủ strace, sar, pcap và có nhãn khác Unknown được giữ lại, số Hash giảm từ
20.274 xuống 17.023. Trong 3.251 Hash bị loại, 2.647 Hash nhãn Unknown đều không có strace (2.562 Hash chỉ thiếu strace,
84 thiếu cả sar và strace, 1 thiếu cả pcap và strace), và 604 Hash có nhãn nhưng thiếu sar. Hash nhãn Unknown không dùng
được cho học có giám sát. Hash thiếu sar sẽ có 1.500 đặc trưng trống, và việc "thiếu sar" có thể trở thành lối tắt nếu
tỉ lệ thiếu khác nhau theo nhãn: tỉ lệ này là 3,67% ở Benign, 3,08% ở Mirai, 2,67% ở DarkNexus nhưng 13,04% ở Gafgyt
(9/69). Để kiểm tra 604 Hash bị loại có phải là các ca khó hay không, một mô hình LightGBM chỉ dùng strace và pcap, học
trên tập huấn luyện đã căn chỉnh, được dùng để chấm 604 Hash này: kết quả binary đúng 604/604; bài toán family đúng
Benign 355/355, Mirai 232/234, DarkNexus 5/6, Gafgyt 7/9, tương đương tỉ lệ trên tập kiểm thử. Như vậy bước căn chỉnh
không loại đi các ca khó. Bài báo công bố bộ dữ liệu ghi rằng lần chạy thiếu tệp bị loại [5, tr. 8], nhưng dữ liệu phát
hành vẫn còn 3.251 Hash thiếu nguồn; nhóm ghi nhận điểm này mà không suy đoán nguyên nhân.

**Họ dưới 10 mẫu.** Luật chọn lớp được đặt trước khi chạy thí nghiệm (`MIN_CLASS_HASHES` trong `config.py`):

> NẾU số Hash của một họ trong bảng đã căn chỉnh nhỏ hơn 10 THÌ họ đó không là một lớp của bài toán family và malfam;
> NGƯỢC LẠI họ đó là một lớp. Ở bài toán binary và ở phần trực tuyến, các Hash này vẫn mang nhãn mã độc.

Bài toán family vì vậy có 5 lớp: Benign, Mirai, DarkNexus, Gafgyt và Generic (Bảng 2.10). Ba họ Tsunami (3 Hash), Agent
(2) và Rudedevil (1) không đạt điều kiện. Vì họ nhỏ nhất còn lại (Generic) có 47 Hash, mọi ngưỡng từ 4 đến 47 cho cùng
tập lớp, nên kết quả không phụ thuộc việc chọn đúng số 10.

*Bảng 2.10: Số Hash theo nhãn qua bước căn chỉnh và chia dữ liệu*

| Nhãn | Ban đầu | Sau căn chỉnh | Tỉ lệ | Huấn luyện | Kiểm định | Kiểm thử | Là lớp family |
|---|---|---|---|---|---|---|---|
| Benign | 9.678 | 9.323 | 54,8% | 5.967 | 1.491 | 1.865 | có |
| Mirai | 7.602 | 7.368 | 43,3% | 4.715 | 1.179 | 1.474 | có |
| DarkNexus | 225 | 219 | 1,3% | 140 | 35 | 44 | có |
| Gafgyt | 69 | 60 | 0,35% | 38 | 10 | 12 | có |
| Generic | 47 | 47 | 0,28% | 29 | 8 | 10 | có |
| Tsunami | 3 | 3 | 0,02% | 2 | 1 | 0 | không |
| Agent | 2 | 2 | 0,01% | 2 | 0 | 0 | không |
| Rudedevil | 1 | 1 | 0,01% | 1 | 0 | 0 | không |
| Unknown | 2.647 | 0 | — | — | — | — | không |
| **Tổng** | **20.274** | **17.023** | **100%** | **10.894** | **2.724** | **3.405** | |

Nguồn: `docs/review/tamhv14_rare_families/tamhv14_label_counts.csv`; phép chia `outputs/results/offline/split_offline.json`.

Với 6 Hash của ba họ hiếm, một lớp riêng không đánh giá được: tập kiểm thử không có Hash nào, tập kiểm định có 1. Thử
nghiệm gộp ba họ thành một lớp "hiếm" cho thấy mô hình không nhận ra lớp này: khi bỏ lần lượt từng Hash ra khỏi tập học,
0/6 Hash được đoán đúng lớp hiếm, cả 6 bị đoán là Mirai. Ở chiều ngược lại, các mô hình phát hiện vẫn bắt được các Hash
này (Bảng 2.11): mô hình binary học không có 6 Hash vẫn xếp cả 6 là mã độc, và bộ phát hiện trực tuyến báo động 5/6;
Hash còn lại bị sót vì bản ghi strace quá ngắn, cùng nguyên nhân với các Hash Mirai bị sót (mục 3.2). Như vậy việc loại
các họ này chỉ ảnh hưởng đến khả năng gọi đúng tên họ, không ảnh hưởng đến khả năng phát hiện; rủi ro còn lại là gán
sai họ (cả 6 thành Mirai), vì hệ thống chưa có cơ chế trả lời "không thuộc họ nào đã biết". Cơ chế này được để ở hướng
phát triển, theo cách làm của [9]: dùng tỉ lệ vượt (mục 1.10) tính trên từng họ đã biết để từ chối gán họ cho mẫu khác
biệt với mọi họ.

*Bảng 2.11: Kết quả của các mô hình với 6 Hash thuộc họ dưới 10 mẫu*

| Hash | Họ | Kiến trúc | Phần | Family 5 lớp: lớp được đoán | Binary: xác suất mã độc | Trực tuyến `bo100_nosar` |
|---|---|---|---|---|---|---|
| 2e3a8f45 | Agent | ARM | huấn luyện | Mirai | 1,0000 | không báo động (strace 20 dòng, chỉ có lần chấm pcap) |
| ac32d173 | Agent | MIPSEL | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| d7aa8821 | Rudedevil | MIPSEL | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| a95e6c1f | Tsunami | ARM | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| b04de82e | Tsunami | ARM | kiểm định | Mirai | 1,0000 | báo động từ pcap-2 |
| b70614e7 | Tsunami | ARM | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |

Thử nghiệm của nhóm (`docs/review/scripts/tamhv14_rare_families.py`); xác suất làm tròn 4 chữ số, giá trị nhỏ nhất
0,999999.

### 2.1.7 Kiểm tra lối tắt

Lối tắt là dấu hiệu tách được nhãn trên bộ dữ liệu nhưng không phải hành vi của chương trình (mục 1.8). Bốn dấu hiệu tìm
được tóm tắt ở Bảng 2.12.

*Bảng 2.12: Các lối tắt phát hiện trong dữ liệu*

| Lối tắt | Bằng chứng | Cách xử lý |
|---|---|---|
| Thời điểm thu thập | Toàn bộ mẫu lành tính thu vào tháng 01/2026, toàn bộ mã độc thu trong năm 2025; luật "bắt đầu ghi sar từ 01/2026 thì là lành tính" đúng 100% (Hình 2.1) | Không dùng cột thời gian làm đặc trưng |
| Dấu vân tay khởi động | Lời gọi thứ hai là `set_thread_area` hoặc `set_tls` ở 100% mẫu lành tính nhưng chỉ ở 0,67% mẫu Mirai (Hình 2.2); luật một dòng bắt 99,3% Mirai mà không báo nhầm | Phần trực tuyến bỏ 100 lời gọi đầu tiên |
| Dấu vết môi trường trong sar | Đặc trưng sar đoán đúng kiến trúc với macro-F1 1,000; chỉ với 1 giây sar đầu tiên, khi chương trình gần như chưa chạy, sar đã tách lành tính và Mirai với macro-F1 0,991, kể cả khi chỉ dùng các cột thỏa Đ1, Đ2 | Phần trực tuyến không dùng sar |
| Độ dài bản ghi | Chỉ với ba con số độ dài (số dòng strace, sar, pcap), LightGBM đạt macro-F1 0,981 cho bài toán Mirai / lành tính | Kết quả bài toán mirai và binary ngoại tuyến chỉ dùng để tham khảo |

Nguồn: thử nghiệm kiểm tra dữ liệu (`outputs/results/offline/audit/`); dòng sar: `docs/review/tamhv14_sar_probe/`.

@@giữ_hình Hình 2.1

@@giữ_hình Hình 2.2

Các dấu hiệu này được xử lý như cột cuối của Bảng 2.12. Dấu vết môi trường trong sar là lý do không dùng sar ở phần
trực tuyến; vấn đề này độc lập với việc ghép sai thiết bị ở mục 2.1.5.

### 2.1.8 Bốn bài toán phân loại

Từ cùng một bảng đặc trưng, nhóm xây dựng bốn bài toán (Bảng 2.13). Hai bài toán phân biệt lành tính với mã độc đạt
macro-F1 từ 0,9997 trở lên với mọi mô hình học, kể cả hồi quy logistic (mục 3.1.2), và chỉ với ba con số độ dài bản ghi
đã đạt 0,981; vì vậy không thể biết kết quả cao này đến từ hành vi của chương trình hay từ các lối tắt ở Bảng 2.12, và
kết quả ngoại tuyến của hai bài toán này chỉ dùng để tham khảo. Hai bài toán family và malfam được dùng để so sánh các
mô hình. Bài toán mirai được dùng cho phần trực tuyến; Mirai chiếm 95,7% số mẫu mã độc (7.368/7.700).

*Bảng 2.13: Bốn bài toán phân loại*

| Bài toán | Các lớp | Dữ liệu dùng | Vai trò |
|---|---|---|---|
| family | 5 lớp: Benign, Mirai, DarkNexus, Gafgyt, Generic | Toàn bộ, trừ họ dưới 10 Hash | Bài toán chính của phần ngoại tuyến |
| malfam | 4 họ mã độc | Chỉ mẫu mã độc, trừ họ dưới 10 Hash | Phân biệt các họ mã độc với nhau |
| mirai | Benign, Mirai | Mẫu lành tính và Mirai | Bài toán báo động của phần trực tuyến |
| binary | Lành tính, mã độc | Toàn bộ | Chỉ để tham khảo |

Nguồn: nhóm thực hiện.

### 2.1.9 Chia dữ liệu theo tỉ lệ 64/16/20

Dữ liệu được chia theo Hash, có phân tầng theo nhãn (mỗi phần giữ tỉ lệ nhãn như toàn bộ dữ liệu). Việc chọn ngẫu nhiên
dùng hạt giống (seed) cố định bằng 42; cùng seed thì cho cùng kết quả chia, nhờ đó thí nghiệm lặp lại được. Bước 1 tách
20% làm tập kiểm thử. Bước 2 tách tiếp 20% của phần còn lại làm tập kiểm định, tức 0,8 × 0,2 = 16% tổng số mẫu; 64% còn
lại là tập huấn luyện (Bảng 2.10). Kết quả chia được lưu thành một tệp có mã định danh 12c71c5d và mọi thí nghiệm đều
dùng chung tệp này.

Nhóm không dùng tỉ lệ 70/10/20 vì hai lý do. Thứ nhất, tập hiệu chỉnh của phần trực tuyến gồm các Hash lành tính của tập
kiểm định (mục 1.10). Với 1.491 Hash lành tính, mỗi Hash bị báo nhầm làm tỉ lệ thay đổi khoảng 0,07%, đủ mịn để nhắm mức
báo nhầm 1%; với tập kiểm định 10% chỉ còn khoảng 930 Hash. Thứ hai, các họ hiếm cần đủ mẫu trong tập kiểm định để lựa
chọn đặc trưng và so sánh mô hình: Gafgyt có 10 mẫu với tỉ lệ 16%, nhưng chỉ khoảng 6 mẫu với tỉ lệ 10%. Đổi lại, tập
huấn luyện ít hơn 6 điểm phần trăm.

### 2.1.10 Huấn luyện mô hình và lựa chọn đặc trưng

**Huấn luyện.** Sáu mô hình (mục 1.5) được huấn luyện trên cùng bảng 2.016 đặc trưng và cùng phép chia, với tham số đặt
cố định trước, không tinh chỉnh: mô hình đa số; hồi quy logistic (đặc trưng chuẩn hóa về trung bình 0, độ lệch chuẩn 1);
cây quyết định độ sâu tối đa 6; Random Forest 300 cây; XGBoost và LightGBM 300 cây, độ sâu tối đa 8, tốc độ học 0,1.
Mọi mô hình trừ mô hình đa số đều dùng trọng số lớp (mục 1.5). Giá trị thiếu được XGBoost và LightGBM xử lý trực tiếp;
với ba mô hình còn lại, giá trị thiếu được điền bằng trung vị của cột tính trên tập huấn luyện. Không có bước nào loại
dòng vì giá trị thiếu; các chỗ xử lý giá trị thiếu và vô cực trong mã nguồn được liệt kê ở Phụ lục E.

**Lựa chọn đặc trưng** gồm sáu bước, thực hiện trên bài toán family (Sơ đồ 2.4):

1. *Lọc ban đầu* (tập huấn luyện): bỏ cột toàn giá trị thiếu và cột hằng không có giá trị thiếu; giữ cột hằng có giá
   trị thiếu, vì việc thiếu mang thông tin "bộ đếm không tồn tại ở kiến trúc này". Còn 1.558/2.016 đặc trưng.
2. *Xếp hạng đồng thuận* (tập huấn luyện, chia 5 phần): ở mỗi lượt, 4 phần dùng để học và 1 phần để lại; đặc trưng
   được xếp hạng theo ba tiêu chí (mục 1.7): thông tin tương hỗ (ước lượng trên 4.000 dòng của phần học), gain của
   LightGBM học trên phần học, và mean|SHAP| cân bằng theo lớp của mô hình đó trên 1.500 dòng của phần để lại. Thứ hạng
   đồng thuận là trung bình của 15 bảng xếp hạng (3 tiêu chí × 5 lượt). Sau đó, trong 600 đặc trưng đầu, lần lượt từ
   trên xuống, bỏ đặc trưng có |ρ Spearman| > 0,95 với một đặc trưng đã giữ (ρ tính trên 5.000 dòng của tập huấn luyện).
3. *Đường K* (tập kiểm định): với K = 5, 10, 20, 30, 50, 100, 200 và toàn bộ, huấn luyện LightGBM 150 cây, tốc độ học
   0,2 trên K đặc trưng đầu và đo macro-F1. K\* là K nhỏ nhất có macro-F1 không thấp hơn giá trị lớn nhất quá 0,01. Kết
   quả K\* = 100, macro-F1 kiểm định 0,803 (Hình 3.3).
4. *Độ ổn định*: chỉ số Nogueira và Jaccard trung bình giữa tập K\* đặc trưng đầu của 5 lượt (mục 1.7).
5. *Chi phí và cấu hình gọn* (tập kiểm định): đếm số loại lời gọi, bộ đếm sar và trường pcap cần thu khi triển khai;
   thử 6 cấu hình (50, 100, 300 cây × độ sâu 4, 8) trên K\* đặc trưng, chọn cấu hình nhỏ nhất có macro-F1 không thấp hơn
   cấu hình tốt nhất quá 0,01: 50 cây, độ sâu 4.
6. *Kiểm thử một lần*: so mô hình gọn với mô hình đầy đủ trên tập kiểm thử (mục 3.1.4).

@@vẽ_lại so_do_2_4 | Sơ đồ 2.4: Sáu bước lựa chọn đặc trưng

Ngoại lệ với nguyên tắc đánh giá (mục 1.8): K\* từng được sửa từ 200 xuống 100 sau khi kết quả kiểm thử của lần chạy
trước đã được xem, nên bước chọn K\* không hoàn toàn độc lập với tập kiểm thử. SHAP có hai vai trò trong đồ án: là một
trong ba tiêu chí xếp hạng ở bước 2, và là công cụ giải thích mô hình cuối để kiểm tra mô hình dựa vào đặc trưng nào
(mục 3.1.4).
