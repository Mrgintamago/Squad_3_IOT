# CHƯƠNG 2: MÔ HÌNH ĐỀ XUẤT (bản nháp theo từng mục, 20/12/2026)

> Tệp gộp các nội dung đã duyệt ở `ghi_chu_thong_nhat_sua_bao_cao.md` (bước 2–7, 9) với phần còn đúng của báo cáo
> ngắn, viết theo quy ước văn phong và bảng thuật ngữ đã chốt. Duyệt theo từng mục cấp hai (2.1, 2.2); mục nào duyệt
> xong mới đưa vào docx. Dòng `@@giữ_hình …` nghĩa là giữ nguyên hình / sơ đồ của báo cáo hiện tại; `@@vẽ_lại …` là
> hình vẽ lại từ dữ liệu (script `docs/review/scripts/tamhv14_figures.py`). Số tài liệu tham khảo [Nx], [Mx], [Gx],
> [Q1] được đánh số lại ở đợt cuối.

Mô hình đề xuất gồm hai phần (Sơ đồ 2.1). Phần ngoại tuyến dùng dữ liệu đã thu xong của bộ dữ liệu: tiền xử
lý, chia dữ liệu, huấn luyện, so sánh mô hình, lựa chọn đặc trưng và giải thích bằng SHAP. Phần trực tuyến phát hiện
mã độc trong lúc mẫu đang chạy. Mọi mô hình đều được huấn luyện ngoại tuyến; phần trực tuyến chỉ nạp mô hình, tập hiệu
chỉnh và ngưỡng α đã chọn để chấm các mẫu đang chạy (mục 1.8).

@@vẽ_lại so_do_2_1 | Sơ đồ 2.1: Tổng quan mô hình đề xuất: phần ngoại tuyến và phần trực tuyến | Nguồn: nhóm thực hiện (vẽ bằng docs/review/scripts/tamhv14_figures.py).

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

@@vẽ_lại so_do_2_2 | Sơ đồ 2.2: Cấu trúc dữ liệu: mỗi mẫu là một khối dòng liên tiếp trong tệp | Nguồn: nhóm thực hiện, số dòng lấy từ tệp mips/strace.parquet (vẽ bằng `docs/review/scripts/tamhv14_figures.py`).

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

Tiền xử lý biến nhiều dòng dữ liệu thô của mỗi mẫu thành một dòng của bảng đặc trưng. Quy trình gồm sáu bước, trình bày theo
đúng thứ tự trong mã nguồn (Bảng 2.2); các mục 2.1.4 đến 2.1.6 trình bày chi tiết từng bước. Bước 1–4 chỉ dùng dữ liệu
của chính từng Hash (riêng việc lấy hợp tên cột ở bước 4 chỉ dùng tên cột, không dùng giá trị hay nhãn), nên kết quả không
phụ thuộc vào việc chia dữ liệu và không gây rò rỉ.

*Bảng 2.2: Sáu bước tiền xử lý*

| Bước | Việc thực hiện | Ví dụ (mẫu ab6c9f36, MIPS) hoặc kết quả | Mã nguồn |
|---|---|---|---|
| 1. Đọc dữ liệu thô | Đọc 12 tệp bằng DuckDB; kiểm tra các dòng của mỗi Hash nằm liền nhau; chỉ giữ cột số (bỏ cột chuỗi của sar và cột thời gian) | 2.161 dòng strace, 91 dòng sar, 51 dòng pcap | `features.py`: `_check_contiguous`, `_numeric_cols` |
| 2. Làm sạch cột strace | Bỏ 23 cột bị cắt cụt tên; chuẩn hóa tên cột lời gọi hệ thống, cộng số đếm của các biến thể theo từng dòng | MIPS: 127 → 124 → 117 cột `Call_*` | `truncated_calls`, `semantic_name`, `_sem_expr` |
| 3. Tổng hợp theo Hash | Mỗi cột số → ba đặc trưng mean, std, max; với sar, pcap, giá trị vô cực hoặc NaN được coi là thiếu trước khi tính | cột `Call_socket` → mean 0,1758, std 0,4620, max 2 | `_aggs`, `_full_strace`, `_full_sar`, `_full_pcap` |
| 4. Ghép bốn kiến trúc theo hợp cột | Ghép ba nguồn theo Hash; ghép bốn kiến trúc theo hợp cột (∪); lời gọi không có ở kiến trúc → 0, bộ đếm sar không có → giá trị thiếu | 48 đặc trưng strace = 0, 381 đặc trưng sar thiếu | `_merge_modalities`, `build_full` |
| 5. Căn chỉnh và chọn mẫu | Giữ Hash có đủ ba nguồn và nhãn khác Unknown; bài toán family, malfam bỏ họ dưới 10 Hash | 20.274 → 17.023 Hash | `data.py`: `aligned`, `frequent_families` |
| 6. Đầu vào mô hình | Bảng 17.023 × 2.016; chia 64/16/20; xử lý giá trị thiếu theo từng mô hình | — | `splits.py`, `zoo.py` |

Nguồn: mã nguồn `src/offline/` của nhóm; số dòng mã ghi ở Phụ lục E.

### 2.1.4 Làm sạch cột strace: cột bị cắt cụt và chuẩn hóa tên

**Cột bị cắt cụt tên.** Tệp mô tả `description.xlsx` của bộ dữ liệu đánh dấu 23 cột strace là "Incomplete output due
to program termination", ví dụ `Call_g`, `Call_gett`, `Call_wri`. Nguyên nhân nằm ở quy trình thu: khi hết thời gian
phân tích, sandbox dừng strace bằng lệnh `kill -9` [32], nên dòng cuối của nhật ký có thể bị cắt giữa tên lời gọi, và
bộ chuyển đổi nhật ký thành bảng của tác giả tạo ra một cột mới mang tên bị cắt. Kiểm tra trên dữ liệu gốc (Bảng 2.3) cho thấy 23 cột này chỉ nhận giá
trị 0 hoặc 1, khác 0 ở tổng cộng 28 dòng trên 77,8 triệu dòng strace của ba kiến trúc có cột bị cắt, thuộc 28 Hash (24 Mirai, 2 DarkNexus, 2 Benign), và cả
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

Các cột này không bị loại vì ít khi khác 0: dữ liệu còn 304 cặp cột – kiến trúc khác chỉ khác 0 ở không quá 70 Hash
(ví dụ `shmget`, `shmat` ở Mirai) và vẫn được giữ, vì đó là lời gọi hoặc bộ đếm hợp lệ. 23 cột bị loại vì thỏa đồng thời
hai điều kiện: tên không phải tên lời gọi hệ thống hợp lệ, và giá trị khác 0 luôn nằm ở dòng cuối của Hash (100%, so
với 11,2% ở các cột rải rác được giữ), khớp với việc strace bị dừng giữa chừng. Chỉ cột bị loại; không dòng hay mẫu nào bị loại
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
| Mã định danh người dùng, nhóm (UID, GID) 32 bit; bản cũ chỉ 16 bit | 7 | `chown32`, `getuid32`, `setgid32` | man-pages chown, getuid, setgid |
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

Thử nghiệm so sánh bảng đặc trưng dùng tên gốc (2.160 đặc trưng, còn cả 23 cột cắt cụt) với bảng đã chuẩn hóa (2.016
đặc trưng), LightGBM bài toán family: trên phép chia chính, kết quả kiểm định và kiểm thử đi ngược chiều nhau (0,7850 → 0,7589 và 0,7535 →
0,7951) và khoảng tin cậy chồng nhau, nên không kết luận được chuẩn hóa tốt hơn hay kém hơn; khi giữ lại một kiến trúc
làm tập kiểm thử, macro-F1 tăng rõ ở ARM (0,233 → 0,312, khoảng tin cậy không chồng nhau) và x86 (0,532 → 0,565), là
hai kiến trúc có nhiều tên khác biệt nhất. Nguồn: `outputs/results/offline/benchmark/summary.csv`,
`outputs/results/offline/crossarch/macro_f1_table.csv`.

### 2.1.5 Tổng hợp theo mẫu và ghép bốn kiến trúc theo hợp cột

**Tổng hợp theo mẫu.** Mô hình học máy dạng bảng cần mỗi mẫu là một dòng có số cột cố định, trong khi mỗi mẫu có số
dòng khác nhau. Vì vậy với mỗi mẫu và mỗi cột số, ba thống kê được tính trên tất cả các dòng của mẫu (Sơ đồ 2.3):

- **trung bình (mean)**: lời gọi hoặc đại lượng đó xuất hiện thường xuyên đến mức nào;
- **độ lệch chuẩn (std)**, với mẫu số là số dòng: mức dao động, ví dụ chương trình hoạt động đều hay theo từng đợt;
- **cực đại (max)**: mức cao nhất từng đạt, ví dụ một đợt gửi gói tin dày đặc.

Ví dụ cột `Call_socket` của mẫu Mirai ab6c9f36 có 2.161 giá trị (năm dòng đầu là 0, 0, 0, 0, 1), cho ra ba đặc trưng
`strace_sem_socket_mean` = 0,1758, `strace_sem_socket_std` = 0,4620 và `strace_sem_socket_max` = 2. Ở đây "cột" chỉ cột
của tệp dữ liệu thô, "đặc trưng" chỉ cột của bảng đầu vào sau khi tổng hợp.

@@vẽ_lại so_do_2_3 | Sơ đồ 2.3: Tổng hợp các dòng của một mẫu thành một vector 2.016 đặc trưng | Nguồn: nhóm thực hiện; giá trị ví dụ lấy từ bảng đặc trưng (vẽ bằng `docs/review/scripts/tamhv14_figures.py`).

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
cột U^s = C_ARM^s ∪ C_MIPS^s ∪ C_MIPSEL^s ∪ C_x86^s; giao cột I^s = C_ARM^s ∩ … ∩ C_x86^s là các cột có ở cả bốn kiến trúc (Bảng
2.8). Một cột thuộc U^s nhưng không có ở kiến trúc a được xử lý theo ý nghĩa của nguồn: với strace, lời gọi không có cột
nghĩa là không xảy ra, nên điền 0; với sar, bộ đếm không có cột nghĩa là không tồn tại trên phần cứng giả lập, nên để
trống (giá trị thiếu), không điền 0. Ví dụ mẫu ab6c9f36 (MIPS) có 48 đặc trưng strace bằng 0 (16 lời gọi không có ở MIPS
× 3) và 381 đặc trưng sar thiếu (127 bộ đếm không có ở MIPS × 3).

*Bảng 2.8: Số cột số theo kiến trúc, hợp và giao*

| Nguồn | ARM | MIPS | MIPSEL | x86 | Hợp cột (∪) | Giao cột (∩) |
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
  cho biết, và thứ tự này khác nhau giữa các kiến trúc (Bảng 2.9). Trong 313 cột sar thuộc giao cột có 193 cột vô hướng, 55
  cột theo chỉ số cùng thiết bị và 65 cột theo chỉ số khác thiết bị (gọi tắt là cột lệch thiết bị), tức không thỏa Đ1.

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

Bảng đặc trưng hiện tại ghép sar theo tên cột gốc, kể cả 65 cột lệch thiết bị. Ảnh hưởng tới kết quả: mô hình gọn K\* = 100 có 38
đặc trưng sar, trong đó 9 đặc trưng thuộc cột lệch thiết bị (ví dụ `sar_disk_0_avgqu_sz_mean`); 50 đặc trưng có SHAP
cao nhất của mô hình LightGBM có 4 đặc trưng loại này; mô hình trực tuyến `bo100_nosar` không dùng sar nên không bị ảnh
hưởng. Đây là hạn chế của bảng đặc trưng ngoại tuyến; hướng sửa (ghép sar theo tên thiết bị, bỏ cột định danh, quy các
cột dung lượng về tỉ lệ) được nêu ở phần hướng phát triển. Việc lệch thiết bị không phải là nguồn gốc của lối tắt sar
(mục 2.1.7): khi bỏ hết các cột lệch thiết bị, mô hình chỉ dùng sar vẫn đoán kiến trúc với macro-F1 1,0000.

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
Hash còn lại bị sót vì chỉ có 20 dòng strace, không đủ 119 dòng để có lần chấm strace, cùng nguyên nhân với các Hash
Mirai bị sót (mục 3.2). Như vậy việc loại
các họ này chỉ ảnh hưởng đến khả năng gọi đúng tên họ, không ảnh hưởng đến khả năng phát hiện; rủi ro còn lại là gán
sai họ (cả 6 thành Mirai), vì hệ thống chưa có cơ chế trả lời "không thuộc họ nào đã biết". Cơ chế này được để ở hướng
phát triển, theo cách làm của [9]: dùng tỉ lệ vượt (mục 1.10) tính trên từng họ đã biết để từ chối gán họ cho mẫu khác
biệt với mọi họ.

*Bảng 2.11: Kết quả của các mô hình với 6 Hash thuộc họ dưới 10 mẫu*

| Hash | Họ | Kiến trúc | Tập | Family 5 lớp: lớp được đoán | Binary: xác suất mã độc | Trực tuyến `bo100_nosar` |
|---|---|---|---|---|---|---|
| 2e3a8f45 | Agent | ARM | huấn luyện | Mirai | 1,0000 | không báo động (strace 20 dòng, chỉ có lần chấm pcap) |
| ac32d173 | Agent | MIPSEL | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| d7aa8821 | Rudedevil | MIPSEL | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| a95e6c1f | Tsunami | ARM | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |
| b04de82e | Tsunami | ARM | kiểm định | Mirai | 1,0000 | báo động từ pcap-2 |
| b70614e7 | Tsunami | ARM | huấn luyện | Mirai | 1,0000 | báo động từ pcap-1 |

Nguồn: thử nghiệm của nhóm (`docs/review/scripts/tamhv14_rare_families.py`); xác suất làm tròn 4 chữ số, giá trị nhỏ nhất
0,999999.

### 2.1.7 Kiểm tra lối tắt

Lối tắt là dấu hiệu tách được nhãn trên bộ dữ liệu nhưng không phải hành vi của chương trình (mục 1.8). Bốn dấu hiệu tìm
được tóm tắt ở Bảng 2.12.

*Bảng 2.12: Các lối tắt phát hiện trong dữ liệu*

| Lối tắt | Bằng chứng | Cách xử lý |
|---|---|---|
| Thời điểm thu thập | Toàn bộ mẫu lành tính thu vào tháng 01/2026, toàn bộ mã độc thu trong năm 2025; luật "bắt đầu ghi sar từ 01/2026 thì là lành tính" đúng 100% (Hình 2.1) | Không dùng cột thời gian làm đặc trưng |
| Dấu vân tay khởi động | Lời gọi thứ hai là `set_thread_area` hoặc `set_tls` ở 100% mẫu lành tính nhưng chỉ ở 0,67% mẫu Mirai (Hình 2.2); một luật đơn (lời gọi thứ hai khác hai tên này thì là Mirai) phát hiện 99,3% Mirai, không báo nhầm | Phần trực tuyến bỏ 100 lời gọi đầu tiên |
| Dấu vết môi trường trong sar | Mô hình chỉ dùng sar đoán kiến trúc với macro-F1 1,0000; chỉ với 1 giây sar đầu tiên, khi chương trình gần như chưa chạy, sar đã tách lành tính và Mirai với macro-F1 0,991, kể cả khi chỉ dùng các cột thỏa Đ1, Đ2 | Phần trực tuyến không dùng sar |
| Độ dài bản ghi (số dòng mỗi nguồn của Hash) | Chỉ với ba con số độ dài (số dòng strace, sar, pcap), LightGBM đạt macro-F1 0,981 cho bài toán Mirai / lành tính | Kết quả bài toán mirai và binary ngoại tuyến chỉ dùng để tham khảo |

Nguồn: thử nghiệm kiểm tra dữ liệu (`outputs/results/offline/audit/`); dòng sar: `docs/review/tamhv14_sar_probe/`.

@@vẽ_lại hinh_2_1 | Hình 2.1: Thời điểm bắt đầu ghi sar theo kiến trúc và nhãn | Nguồn: thử nghiệm kiểm tra dữ liệu (`outputs/results/offline/audit/2_dates_by_arch_label.csv`) (vẽ bằng `docs/review/scripts/tamhv14_figures.py`).

@@vẽ_lại hinh_2_2 | Hình 2.2: Hai lời gọi hệ thống đầu tiên của mỗi mẫu theo nhãn | Nguồn: tệp strace của bộ dữ liệu, tên đã chuẩn hóa (mục 2.1.4); số liệu ở `docs/review/tamhv14_figures/tamhv14_hinh_2_2.csv` (vẽ bằng `docs/review/scripts/tamhv14_figures.py`).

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
kiểm định (mục 1.10). Với 1.491 Hash lành tính, mỗi Hash bị báo nhầm làm tỉ lệ thay đổi khoảng 0,07 điểm phần trăm, đủ mịn để nhắm mức
báo nhầm 1%; với tập kiểm định 10% chỉ còn khoảng 930 Hash. Thứ hai, các họ hiếm cần đủ mẫu trong tập kiểm định để lựa
chọn đặc trưng và so sánh mô hình: Gafgyt có 10 mẫu với tỉ lệ 16%, nhưng chỉ khoảng 6 mẫu với tỉ lệ 10%. Đổi lại, tập
huấn luyện ít hơn 6 điểm phần trăm.

### 2.1.10 Huấn luyện mô hình và lựa chọn đặc trưng

**Huấn luyện.** Sáu mô hình (mục 1.5) được huấn luyện trên cùng bảng 2.016 đặc trưng và cùng phép chia, với tham số đặt
cố định trước, không tinh chỉnh: mô hình đa số; hồi quy logistic (đặc trưng được đưa về trung bình 0, độ lệch chuẩn 1);
cây quyết định độ sâu tối đa 6; Random Forest 300 cây; XGBoost và LightGBM 300 cây, độ sâu tối đa 8, tốc độ học 0,1.
Mọi mô hình trừ mô hình đa số đều dùng trọng số lớp (mục 1.5). Giá trị thiếu được XGBoost và LightGBM xử lý trực tiếp;
với ba mô hình còn lại, giá trị thiếu được điền bằng trung vị của cột tính trên tập huấn luyện. Không có bước nào loại
dòng vì giá trị thiếu; các chỗ xử lý giá trị thiếu và vô cực trong mã nguồn được liệt kê ở Phụ lục E.

**Lựa chọn đặc trưng** gồm sáu bước, thực hiện trên bài toán family (Sơ đồ 2.4):

1. *Lọc ban đầu* (tập huấn luyện): bỏ đặc trưng toàn giá trị thiếu và đặc trưng hằng không có giá trị thiếu; giữ đặc
   trưng hằng có giá trị thiếu, vì việc thiếu mang thông tin "bộ đếm không tồn tại ở kiến trúc này". Còn 1.558/2.016 đặc trưng.
2. *Xếp hạng đồng thuận* (tập huấn luyện, chia 5 phần): ở mỗi lượt, 4 phần dùng để học và 1 phần để lại; đặc trưng
   được xếp hạng theo ba tiêu chí (mục 1.7): thông tin tương hỗ (ước lượng trên 4.000 Hash của phần học), gain của
   LightGBM học trên phần học, và mean|SHAP| cân bằng theo lớp của mô hình đó trên 1.500 Hash của phần để lại. Thứ hạng
   đồng thuận là trung bình của 15 bảng xếp hạng (3 tiêu chí × 5 lượt). Sau đó, trong 600 đặc trưng đầu, lần lượt từ
   trên xuống, bỏ đặc trưng có |ρ Spearman| > 0,95 với một đặc trưng đã giữ (ρ tính trên 5.000 Hash của tập huấn luyện).
3. *Đường K* (tập kiểm định): với K = 5, 10, 20, 30, 50, 100, 200 và toàn bộ, huấn luyện LightGBM 150 cây, tốc độ học
   0,2 trên K đặc trưng đầu và đo macro-F1. K\* là K nhỏ nhất có macro-F1 không thấp hơn giá trị lớn nhất quá 0,01. Kết
   quả K\* = 100, macro-F1 kiểm định 0,803 (Hình 3.3).
4. *Độ ổn định*: chỉ số Nogueira và Jaccard trung bình giữa tập K\* đặc trưng đầu của 5 lượt (mục 1.7).
5. *Chi phí và cấu hình gọn* (tập kiểm định): đếm số loại lời gọi, bộ đếm sar và trường pcap cần thu khi triển khai;
   thử 6 cấu hình (50, 100, 300 cây × độ sâu 4, 8) trên K\* đặc trưng, chọn cấu hình nhỏ nhất có macro-F1 không thấp hơn
   cấu hình tốt nhất quá 0,01: 50 cây, độ sâu 4.
6. *Kiểm thử một lần*: so mô hình gọn với mô hình đầy đủ trên tập kiểm thử (mục 3.1.4).

@@vẽ_lại so_do_2_4 | Sơ đồ 2.4: Sáu bước lựa chọn đặc trưng | Nguồn: nhóm thực hiện; số liệu từ outputs/results/offline/select/ (vẽ bằng docs/review/scripts/tamhv14_figures.py).

Ngoại lệ với nguyên tắc đánh giá (mục 1.8): K\* từng được sửa từ 200 xuống 100 sau khi kết quả kiểm thử của một lần thực
hiện thí nghiệm trước đó đã được xem, nên bước chọn K\* không hoàn toàn độc lập với tập kiểm thử. SHAP có hai vai trò trong đồ án: là một
trong ba tiêu chí xếp hạng ở bước 2, và là công cụ giải thích mô hình cuối để kiểm tra mô hình dựa vào đặc trưng nào
(mục 3.1.4).

## 2.2 Mô hình phát hiện trực tuyến

Mục tiêu của phần trực tuyến là phát hiện Mirai trong lúc mẫu đang chạy, càng sớm càng tốt, với điều kiện tỉ lệ Hash
lành tính bị báo nhầm trên tập kiểm định không vượt quá τ = 1%. Kết quả cuối của phần này là cấu hình `bo100_nosar`:
16 mô hình LightGBM theo mốc quan sát, tập hiệu chỉnh và ngưỡng α, lưu trong một tệp
(`outputs/models/shortcut/bo100_nosar/bundle_mirai.pkl`).

### 2.2.1 Bài học từ thực nghiệm ngoại tuyến và lựa chọn cấu hình

Thiết kế trực tuyến được rút ra từ bốn kết quả ngoại tuyến:

- **Mô hình học trên toàn bộ dữ liệu của mỗi Hash không dùng được cho những lời gọi đầu.** Khi áp mô hình này cho 10
  lời gọi đầu tiên, 100% Hash lành tính bị báo nhầm, do đầu vào lúc chấm khác phân bố với đầu vào lúc học (mục 1.9). Vì
  vậy đồ án dùng mô hình riêng cho từng mốc quan sát.
- **Không cần chờ mẫu chạy xong.** Macro-F1 bài toán family tăng nhanh theo số lời gọi quan sát được: 0,47 ở 2 lời gọi,
  0,69 ở 50 lời gọi, 0,77 ở 1.000 lời gọi, ngang với dùng toàn bộ dữ liệu strace của Hash (0,763; Hình 3.4).
- **Dấu vân tay khởi động.** Chỉ riêng lời gọi thứ hai đã tách được 99,3% Mirai mà không báo nhầm (mục 2.1.7). Để mô
  hình không dựa vào dấu hiệu này, strace chỉ được chấm sau khi bỏ 100 lời gọi đầu tiên (ký hiệu bo100).
- **Dấu vết môi trường trong sar.** Chỉ với 1 giây sar đầu tiên, sar đã tách lành tính và Mirai với macro-F1 0,991
  (mục 2.1.7); khi phát lại tập kiểm định, mô hình sar báo động 99,8% Mirai ngay trong giây đầu tiên. Đồ án không dùng sar
  (ký hiệu nosar).

Thử nghiệm E11 (`src/offline/exp_shortcut.py`) huấn luyện các mô hình theo mốc cho từng nguồn và một bộ mô hình strace
sau khi bỏ 100 lời gọi đầu; các cấu hình được so sánh bằng cách kết hợp các bộ mô hình này, mỗi cấu hình dùng α riêng chọn
trên tập kiểm định theo cùng quy tắc τ = 1% (Bảng 2.14). Cấu hình `bo100_nosar` gồm 10 mô hình strace (bỏ 100 lời gọi
đầu) và 6 mô hình pcap.

*Bảng 2.14: Thử nghiệm các cấu hình trực tuyến trên tập kiểm định*

| Cấu hình (thử nghiệm) | Luật báo động | Báo nhầm (/1.491 Hash lành tính) | Phát hiện ≤ 1 s | ≤ 10 s | Tổng (/1.179 Hash Mirai) |
|---|---|---|---|---|---|
| main (có sar, giữ lời gọi đầu) | any | 14 | 100% | 100% | 100% |
| main | chỉ sar | 13 | 99,8% | 100% | 100% |
| main | chỉ strace | 14 | 68,9% | 76,1% | 100% |
| bo100 | chỉ strace | 10 | 11,2% | 64,8% | 70,4% |
| main_nosar | any | 8 | 71,8% | 85,1% | 100% |
| **bo100_nosar (kết quả cuối)** | any | **10** | **27,0%** | **81,6%** | **91,3%** |

Nguồn: thử nghiệm E11, `outputs/results/offline/shortcut/alarm_val.csv`; lát cắt ở `docs/review/tamhv14_online/tamhv14_variants.csv`.
Bộ dữ liệu không ghi thời điểm của từng dòng strace; E11 giả định các dòng strace trải đều trên thời lượng sar của Hash,
và tính thời điểm cửa sổ pcap bằng cách cộng dồn trường Number × IAT; vì vậy các cột ≤ 1 s, ≤ 10 s là ước lượng.

Các cấu hình còn giữ lối tắt (có sar, giữ lời gọi khởi động) phát hiện gần như mọi Mirai ngay trong giây đầu tiên, khi
chương trình gần như chưa thực hiện hành vi nào; kết quả này phản ánh lối tắt, không phản ánh khả năng phát hiện hành
vi. Bỏ cả hai lối tắt làm tỉ lệ phát hiện trong 1 giây giảm từ 100% xuống 27,0% và tổng tỉ lệ phát hiện còn 91,3%; đây
là cái giá của việc không dựa vào lối tắt. Cấu hình được chốt là `bo100_nosar`: bài toán mirai, dùng strace sau 100
lời gọi đầu và pcap, không dùng sar.

### 2.2.2 Mô hình theo mốc quan sát

Mốc quan sát là lượng dữ liệu đã nhận được của một nguồn: N dòng cửa sổ strace, hoặc N cửa sổ 10 gói pcap. Ở mỗi mốc có
một mô hình riêng, được huấn luyện trên đúng N dòng đầu của mỗi mẫu trong tập huấn luyện, với đặc trưng mean, std, max
tính trên N dòng đó (mục 1.9). Khi chấm ở mốc N, đầu vào có cùng dạng với đầu vào lúc học. Tổng cộng có 16 mô hình,
đặt tên theo nguồn và mốc: pcap-1 … pcap-50 và strace-1 … strace-1000 (Bảng 2.15).

*Bảng 2.15: Các mô hình theo mốc quan sát của cấu hình bo100_nosar*

| Nguồn | Các mốc | Số mô hình | Số đặc trưng mỗi mô hình | Mô hình |
|---|---|---|---|---|
| strace | 1, 2, 5, 10, 20, 50, 100, 200, 500, 1.000 dòng (tính sau khi bỏ 100 lời gọi đầu) | 10 | 399 (133 × 3) | LightGBM, 150 cây, tốc độ học 0,2 |
| pcap | 1, 2, 5, 10, 20, 50 cửa sổ 10 gói | 6 | 117 (39 × 3) | LightGBM, 150 cây, tốc độ học 0,2 |

Tham số LightGBM đặt theo hướng dẫn [24]. Nguồn: `src/config.py`, `src/offline/exp_stream.py`;
`docs/review/tamhv14_online/tamhv14_models.csv`.

"Bỏ 100 lời gọi đầu" được thực hiện trên dòng cửa sổ: vì dòng thứ k của strace là cửa sổ 20 lời gọi kết thúc tại lời
gọi thứ k (mục 1.3), dòng đầu tiên nằm hẳn sau 100 lời gọi đầu là dòng 120, nên 100 + 20 − 1 = 119 dòng đầu bị bỏ
(`SKIP_ROWS` trong `src/realtime/stream_policy.py`); cửa sổ đầu tiên được dùng gồm các lời gọi thứ 101 đến 120. Lưới mốc
dày ở đầu và thưa dần về sau để có nhiều lần chấm trong những giây đầu; lưới được đặt trong tệp cấu hình trước khi chạy
thực nghiệm. Mỗi mô hình dùng toàn bộ đặc trưng của nguồn tương ứng; bộ K\* = 100 không được dùng vì được chọn trên
toàn bộ dữ liệu của mỗi Hash và có chứa đặc trưng sar.

@@vẽ_lại so_do_2_5 | Sơ đồ 2.5: Các lần chấm của một lần chạy Mirai thật trên MIPSEL (thời điểm t và tỉ lệ vượt r ghi trong ô) | Nguồn: nhật ký máy biên ngày 03/11, lần chạy mipsel-2-20261103052117-001b26c1 (vẽ bằng docs/review/scripts/tamhv14_figures.py).

### 2.2.3 Quyết định báo động bằng tỉ lệ vượt r và ngưỡng α

Phương pháp ở mục 1.10 được áp dụng như sau.

**Tập hiệu chỉnh.** Với mỗi mô hình, tập hiệu chỉnh gồm các Hash lành tính của tập kiểm định, được chính mô hình đó
chấm: n = 1.491 Hash với các mô hình pcap; n = 1.167 Hash với các mô hình strace, vì chỉ những Hash lành tính có hơn
119 dòng strace mới có lần chấm strace sau khi bỏ 100 lời gọi đầu. Giá trị nhỏ nhất của tỉ lệ vượt là 1/1.492 ≈ 0,00067
với pcap và 1/1.168 ≈ 0,00086 với strace.

**Chấm một mẫu.** Mỗi lần chấm cho ra xác suất Mirai p; b là số Hash của tập hiệu chỉnh được cùng mô hình chấm xác suất
lớn hơn hoặc bằng p; tỉ lệ vượt r = (1 + b)/(1 + n) theo công thức (1.1). Luật báo động `any`: báo động ngay khi một
lần chấm bất kỳ, của strace hay pcap, có r ≤ α.

**Chọn α.** Theo ba bước ở mục 1.10, với τ = 1% và n = 1.491: tính r_min của mỗi Hash lành tính qua mọi lần chấm của
Hash đó (khi tính r cho một Hash của tập hiệu chỉnh, bản thân Hash đó không được đếm, mẫu số giữ là 1 + n); số Hash
lành tính tối đa được phép bị báo động là k = ⌊0,01 × 1.491⌋ = 14; α là số lớn nhất nhỏ hơn r_min thứ k + 1 = 15. Bảng
2.16 cho các giá trị r_min nhỏ nhất.

*Bảng 2.16: Các giá trị r_min nhỏ nhất của Hash lành tính trong tập kiểm định*

| Hạng | r_min | Ý nghĩa |
|---|---|---|
| 1–5 | 1/1.492 ≈ 0,00067 | b = 0 ở một mô hình pcap |
| 6–10 | 1/1.168 ≈ 0,00086 | b = 0 ở một mô hình strace |
| 11–15 | 2/1.492 ≈ 0,00134 | b = 1 ở một mô hình pcap |
| 16–17 | 2/1.168 ≈ 0,00171 | b = 1 ở một mô hình strace |

Nguồn: `docs/review/tamhv14_online/tamhv14_alpha_steps.csv`, tính lại từ mô hình đã lưu bằng đúng mã của máy biên.

Giá trị thứ 15 là 2/1.492, nên α là số liền dưới 2/1.492, xấp xỉ 0,00134 (giá trị đã lưu 0,0013404825737265414). Với α
này, đúng 10 Hash lành tính (hạng 1–10) bị báo động: tỉ lệ báo nhầm trên tập kiểm định 10/1.491 = 0,67%; cũng với α
này, 1.076/1.179 Hash Mirai (91,3%) bị phát hiện (Hình 2.3). Vì α nhỏ hơn 2/1.492 và nhỏ hơn 2/1.168, điều kiện r ≤ α
tương đương b = 0, tức xác suất p của mẫu lớn hơn xác suất lớn nhất mà cùng mô hình cho mọi Hash của tập hiệu chỉnh
(ký hiệu t_h). Kiểm tra trên 35.117 lần chấm của 2.670 Hash Benign và Mirai trong tập kiểm định cho thấy hai cách viết
cho cùng kết quả ở mọi lần chấm. Bảng 2.17 minh họa với hai mô hình.

*Bảng 2.17: Minh họa quyết định với mô hình pcap-20 và strace-2 (tập kiểm định)*

| Mô hình (n, t_h) | Hash | Nhãn | p | b | r | r ≤ α |
|---|---|---|---|---|---|---|
| pcap-20 (1.491; 0,9936) | 01233770 | Mirai | 1,0000 | 0 | 0,00067 | báo động |
| | 0a12a110 | Mirai | 0,8057 | 11 | 0,0080 | không |
| | 03451da0 | Mirai | 0,1919 | 97 | 0,0657 | không |
| | 2afcc732 | Benign (trong tập hiệu chỉnh) | 0,9655 | 2 | 0,0020 | không |
| | 00cabfa8 | Benign | < 0,0001 | 822 | 0,5516 | không |
| strace-2 (1.167; 0,9991) | 01233770 | Mirai | 1,0000 | 0 | 0,00086 | báo động |
| | 0a12a110 | Mirai | 0,9997 | 0 | 0,00086 | báo động |
| | 00cabfa8 | Benign | < 0,0001 | 532 | 0,4563 | không |
| | 03451da0, 2afcc732 | | — | — | — | không có lần chấm strace (≤ 119 dòng strace) |

Nguồn: `docs/review/tamhv14_online/tamhv14_example_groups.csv`. t_h là xác suất Mirai lớn nhất của tập hiệu chỉnh;
với Hash 2afcc732 (thuộc tập hiệu chỉnh), b được đếm khi không tính chính Hash đó.

@@vẽ_lại hinh_2_3 | Hình 2.3: Phân bố r_min của Hash lành tính và Hash Mirai trong tập kiểm định và ngưỡng α | Nguồn: docs/review/tamhv14_online/tamhv14_val_runs.csv, tính lại từ mô hình đã lưu (vẽ bằng docs/review/scripts/tamhv14_figures.py).

So với ngưỡng cố định trên xác suất, cách làm này có hai đặc điểm: (i) sau khi đổi p thành r, 16 mô hình dùng chung một
ngưỡng α; (ii) α được chọn trên r_min của mỗi Hash, tức giá trị nhỏ nhất qua mọi lần chấm, nên tỉ lệ báo nhầm trên tập kiểm định đã tính tới việc một Hash
được chấm nhiều lần. Mức τ = 1% do nhóm chọn; thử nghiệm với τ = 2% cho α ≈ 0,00335, báo nhầm 28/1.491 và phát hiện
1.096/1.179; với τ = 5%, α ≈ 0,00685, báo nhầm 72/1.491 và phát hiện 1.108/1.179 (`tamhv14_alpha_by_target.csv`).
103 Hash Mirai bị sót ở τ = 1% đều không có lần chấm strace nào (không quá 119 dòng strace; 99/103 thuộc ARM),
nên chỉ còn các mô hình pcap.

Bảng 2.18 minh họa một lần chạy thật trên sandbox (Sơ đồ 2.5): Mirai bị phát hiện ở giây 4,36 khi pcap đạt mốc 2 cửa
sổ.

*Bảng 2.18: Các lần chấm của một lần chạy Mirai thật trên MIPSEL*

| Thời điểm (s) | Nguồn và mốc | r | Kết quả |
|---|---|---|---|
| 1,67 | pcap, 1 cửa sổ | 0,98190 | không báo động |
| 4,36 | pcap, 2 cửa sổ | 0,00067 | **báo động** (r ≤ α ≈ 0,00134) |
| 7,57 | strace, 1 đến 20 dòng sau khi bỏ 100 lời gọi đầu | 0,00086 | đã báo động trước đó |
| 8,42 – 29,69 | strace 50 đến 1.000 dòng; pcap 5, 10 cửa sổ | 0,00067 – 0,00086 | tiếp tục chấm, ghi nhật ký |
| 68,38 – 86,65 | pcap 20, 50 cửa sổ | 0,00067 | kết thúc các mốc |

Lần chạy `mipsel-2-20261103052117-001b26c1`. Nguồn: nhật ký máy biên
`outputs/results/sandbox/20261103/live/live_20261103_111349.jsonl` (trường `pi` trong nhật ký là tỉ lệ vượt r).

### 2.2.4 Môi trường thực nghiệm

Để chạy mẫu thật và đo thời gian phát hiện, nhóm tái lập sandbox thu thập của bộ dữ liệu [32] (Sơ đồ 2.6). Toàn bộ
sandbox chạy trong một máy ảo Ubuntu 24.04 trên VMware (8 vCPU, 12 GB RAM), không kết nối Internet trong lúc chạy mẫu.
Bên trong Ubuntu, mỗi thiết bị IoT là một máy ảo QEMU chạy đúng ảnh OpenWrt và mã điều khiển của bộ dữ liệu cho kiến
trúc đó; strace và sar chạy bên trong máy ảo, tshark bắt gói trên card mạng ảo tap0, như cách bộ dữ liệu thu thập.
Nguyên tắc thiết kế là giữ nguyên mọi yếu tố có thể làm thay đổi số đo: dùng nguyên ảnh hệ điều hành và mỗi mẫu chạy
trên một bản sạch; giữ cấu hình QEMU (thêm card mạng hay CPU làm thay đổi tập cột sar); dùng QEMU 6.2 và tshark 3.6 như
sandbox của tác giả; chạy mỗi mẫu 120 giây, suy ra từ số dòng sar mỗi Hash trong bộ dữ liệu (mục 1.4), vì mã nguồn
công bố đặt 30 giây. Số máy ảo chạy đồng thời là 2 với ARM, 3 với MIPS và MIPSEL, 1 với x86; mỗi máy chạy một mẫu một
lúc. Mã cài đặt và hướng dẫn dựng môi trường ở Phụ lục B.

Mỗi máy ảo nằm trong một không gian mạng riêng (network namespace). Tường lửa (iptables) chỉ cho máy ảo liên lạc với
chương trình điều khiển để nhận mẫu; trước mỗi lần chạy, sandbox tự thử kết nối ra ngoài và hủy lần chạy nếu có một lần
thử thành công. Vì mã độc không được ra Internet, phần Internet được giả lập: DNS giả trả lời mọi tên miền, và bộ phản
hồi giả lập (responder) trả lời một phần các kết nối như máy thật ngoài Internet (SYN-ACK, RST hoặc ICMP unreachable)
theo tỉ lệ đo được trong bộ dữ liệu. Tệp mã độc được tra theo Hash trên các kho mẫu công khai: tìm được tệp cho
4.211/7.949 Hash có nhãn (bỏ Unknown), trong đó các họ ngoài Mirai chỉ có 176/347 Hash. Mỗi đợt chạy dùng 10 chương
trình lành tính cho mỗi kiến trúc do nhóm biên dịch, vì cách sinh mẫu lành tính của bộ dữ liệu chưa được công bố đủ để
tái lập. Dữ liệu sandbox chỉ dùng để đánh giá, không dùng để huấn luyện hay chọn ngưỡng; mẫu mã độc chạy trong
sandbox không lấy từ tập kiểm thử của bộ dữ liệu, và dữ liệu của các đợt chạy khác nhau không trộn với nhau.

**Hiệu chỉnh sandbox theo bộ dữ liệu.** Mô hình học trên bộ dữ liệu, nên sandbox phải tạo ra dữ liệu mà mô hình nhìn
thấy gần như dữ liệu gốc. Thước đo là |Δlogit|: cho mô hình phát hiện chấm cùng một Hash hai lần, trên dữ liệu sandbox và trên dữ
liệu gốc, rồi lấy trung bình trị tuyệt đối chênh lệch đầu ra thô (logit) của lớp Mirai; mỗi vòng hiệu chỉnh chỉ đổi một
yếu tố, trên 20–44 Hash mỗi kiến trúc. Làm mốc so sánh, chạy lại cùng một Hash với cùng cấu hình đã cho độ
lệch 1,4–3,7 ở sar, 0,8–1,9 ở pcap và không quá 0,2 ở strace. Bảng 2.19 tóm tắt các thay đổi được giữ lại.

*Bảng 2.19: Các thay đổi hiệu chỉnh sandbox được giữ lại*

| Yếu tố | Thiết lập được giữ | \|Δlogit\| sar trước → sau (pcap nếu có) | Số Hash |
|---|---|---|---|
| Truy vấn DNS IPv6 (AAAA) | Trả lời NODATA thay vì từ chối, trên mọi kiến trúc | MIPS 7,35 → 3,31; MIPSEL 6,88 → 4,48; x86 13,03 → 10,14; ARM 2,06 → 2,47 | 37; 31; 20; 31 |
| Dịch vụ đồng bộ giờ trên x86 | Tắt trước khi đo | 11,00 → 9,05 (pcap 4,90 → 2,86) | 44 |
| Lưu lượng của thiết bị lân cận | Sao chép gói quét giữa các máy MIPS, MIPSEL theo xác suất đo từ bộ dữ liệu; tắt với ARM, x86 | Bật với ARM và x86 làm độ lệch tăng | — |
| Trạng thái máy ảo Ubuntu | Tắt hẳn rồi bật lại trước mỗi đợt thu | Khi Ubuntu chạy tiếp từ trạng thái tạm dừng, độ lệch sar tăng gần gấp đôi với cùng cấu hình (x86: 9,05 → 18,42) | 44 |

Nguồn: thử nghiệm hiệu chỉnh của nhóm (`emu/sandbox/experiments/dns_aaaa_20261029/compare.md`,
`ntp_x86_20261030/compare.md`, `ntp_x86_20261030/README.md` mục 4 và 6, `broadcast_20261029/compare.md`).

Sau hiệu chỉnh, độ lệch sar giảm rõ ở MIPS và MIPSEL, giảm ít hơn ở x86 và vẫn lớn hơn mức chạy lại; ở ARM, thay đổi
DNS không làm giảm độ lệch. Độ lệch strace nằm trong mức chạy lại ở mọi kiến trúc. Phần pcap còn khác chủ yếu do
Internet chỉ được giả lập và không có máy chủ điều khiển (C&C) thật.

**Thu thập trong lúc mẫu đang chạy.** Nhật ký strace và sar được bộ thu thập đọc trực tiếp từ vùng nhớ của tiến trình
QEMU (`/proc/<pid>/mem`) ngay khi dòng mới xuất hiện, thay vì chờ ghi xuống ảnh đĩa, nên không cần cài thêm chương
trình vào máy ảo; các dòng sar dựng lại theo cách này khớp với kết quả lệnh sadf chạy trong máy ảo. Đổi lại, việc đọc vùng
nhớ tốn 40–75% một nhân CPU cho mỗi máy ảo. Dữ liệu được chuyển thành sự kiện NDJSON và gửi qua đường hầm SSH (cổng
9900) tới chương trình `live.py` trên máy Windows, đóng vai trò máy biên. Máy biên không đặt trong máy ảo Ubuntu
vì CPU của máy ảo dành cho các thiết bị giả lập và bộ thu thập.

@@vẽ_lại so_do_2_6 | Sơ đồ 2.6: Môi trường thực nghiệm phát hiện trực tuyến | Nguồn: nhóm thực hiện (vẽ bằng `docs/review/scripts/tamhv14_figures.py`).

### 2.2.5 Luồng dữ liệu NDJSON và xử lý tại máy biên

NDJSON [25] là định dạng mà mỗi dòng là một đối tượng JSON độc lập. Máy biên có thể xử lý từng dòng ngay khi nhận, không
cần chờ hết tệp, và một dòng lỗi không làm hỏng các dòng khác. Mọi sự kiện đều mang mã lần chạy (`run_id`), số thứ tự và
thời điểm nhận theo đồng hồ của máy Ubuntu (Bảng 2.20); định dạng đầy đủ ở Phụ lục L.

*Bảng 2.20: Các loại sự kiện trong luồng NDJSON*

| Sự kiện | Nội dung |
|---|---|
| run_start | Bắt đầu lần chạy: run_id, kiến trúc, Hash; thời điểm gửi lệnh chạy mẫu là mốc 0 của thời gian phát hiện |
| strace | Một dòng nhật ký strace nguyên văn |
| sar | Một dòng sar (một giây) đã giải mã, tên cột như bộ dữ liệu (được gửi nhưng không dùng trong bo100_nosar) |
| pcap_window | 39 đặc trưng của một cửa sổ 10 gói, tính bằng cùng mã với bộ dữ liệu |
| heartbeat | Tín hiệu định kỳ cho biết kết nối còn hoạt động |
| run_end | Kết thúc lần chạy |

Nguồn: `emu/sandbox/cli/edge_ndjson.py`.

Máy biên xử lý mỗi lần chạy theo sáu bước (Sơ đồ 2.7): (1) nhận sự kiện và tách theo `run_id`; (2) với strace, dựng lại
cửa sổ 20 lời gọi và bỏ 119 dòng đầu (100 lời gọi đầu), với pcap nhận trực tiếp vector đặc trưng; (3) khi đủ một mốc,
tính mean, std, max trên phần dữ liệu đã nhận; (4) chấm bằng mô hình của mốc đó để có xác suất Mirai p; (5) tính tỉ lệ
vượt r so với tập hiệu chỉnh của mô hình đó; (6) nếu r ≤ α thì báo động; mọi lần chấm đều được ghi nhật ký JSONL để
phát lại và kiểm tra. Nếu lần chạy kết thúc khi một nguồn chưa đạt mốc kế tiếp, máy biên chấm thêm một lần cho nguồn đó
bằng mô hình của mốc kế tiếp, trên toàn bộ dữ liệu đã nhận; đây cũng là cách bảng đặc trưng theo mốc được tạo lúc huấn
luyện (mẫu ngắn hơn mốc thì dùng toàn bộ dữ liệu của mẫu).

@@vẽ_lại so_do_2_7 | Sơ đồ 2.7: Luồng xử lý một lần chạy tại máy biên | Nguồn: nhóm thực hiện; độ trễ từ docs/review/tamhv14_online_results/tamhv14_live_summary.json.

### 2.2.6 Đảm bảo đầu vào trực tuyến giống đầu vào ngoại tuyến

Dữ liệu lúc chạy thật cần có cùng dạng với dữ liệu lúc huấn luyện. Bảng 2.21 liệt kê các điểm cần khớp và cách kiểm tra.

*Bảng 2.21: Các biện pháp giữ đầu vào trực tuyến giống ngoại tuyến*

| Thành phần | Ngoại tuyến | Trực tuyến | Cách đảm bảo |
|---|---|---|---|
| strace | Cửa sổ 20 lời gọi có sẵn trong parquet | Dòng nhật ký strace thô | Bộ chuyển đổi dựng lại cửa sổ; dựng lại cửa sổ của 1.200 Hash từ dữ liệu gốc: 1.288.681/1.288.681 dòng khớp |
| pcap | 39 đặc trưng mỗi 10 gói (pcap2csv) | Gói tin bắt bằng tshark | Dùng chung một đoạn mã tính đặc trưng |
| Đặc trưng theo mốc | Tính trên N dòng đầu của mẫu | Tính trên N dòng đầu đã nhận | Cùng một mã tính đặc trưng; kiểm tra khớp từng giá trị với bảng ngoại tuyến trên 2.724 Hash kiểm định (strace, sar khớp tuyệt đối; pcap lệch tối đa 6·10⁻⁸ do kiểu float32) |
| Tên và thứ tự đặc trưng | Bản đặc tả đặc trưng | Đọc cùng bản đặc tả | Kiểm tra khi nạp mô hình |
| Tập hiệu chỉnh, α | Tính trên tập kiểm định | Dùng lại nguyên giá trị đã lưu | Phát lại nhật ký chạy thật qua cùng mã chấm: 80/80 lần chạy cho cùng kết quả |

Nguồn: kiểm tra khớp đặc trưng `outputs/results/realtime/stream_parity.json`; phát lại nhật ký chạy thật
`docs/review/tamhv14_online_results/`.
