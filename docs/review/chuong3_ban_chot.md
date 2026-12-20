# CHƯƠNG 3: KẾT QUẢ THỰC NGHIỆM (bản nháp theo từng mục, 20/12/2026)

> Tệp gộp nội dung đã duyệt (bước 8, 10 trong `ghi_chu_thong_nhat_sua_bao_cao.md`) với phần còn đúng của báo cáo ngắn,
> có tham khảo báo cáo đầy đủ (mục 3.1–3.7). Duyệt theo từng mục cấp hai (3.1, 3.2). Quy ước `@@giữ_hình`, `@@vẽ_lại`
> như ở `chuong2_ban_chot.md`. Số liệu nào khác báo cáo đầy đủ đều đã đối chiếu lại tệp gốc và ghi nguồn.

Chương này trình bày kết quả của phần ngoại tuyến trên tập kiểm thử (mục 3.1) và kết quả của phần trực tuyến khi phát
lại dữ liệu và khi chạy mẫu thật trong sandbox (mục 3.2). Mỗi bảng ghi rõ kết quả thuộc mô hình kết quả cuối hay thuộc
thử nghiệm.

## 3.1 Kết quả ngoại tuyến

Hai mô hình kết quả cuối của phần ngoại tuyến (mục 2.1) là LightGBM trên bảng 2.016 đặc trưng (300 cây, độ sâu 8) và
mô hình gọn K\* = 100 (50 cây, độ sâu 4). Các mục 3.1.2, 3.1.6 và 3.1.7 là thử nghiệm dùng để lựa chọn mô hình, kiểm tra
độ ổn định và kiểm tra khả năng dùng cho kiến trúc chưa thấy.

### 3.1.1 Lựa chọn chỉ số macro-F1

Các chỉ số được định nghĩa ở mục 1.8. Lớp Benign chiếm 54,8% tập kiểm thử của bài toán family, nên mô hình đa số, luôn
dự đoán Benign, vẫn đạt accuracy 54,8%, trong khi macro-F1 chỉ 0,142: F1 của lớp Benign là 0,708 (precision 0,548,
recall 1), F1 của bốn lớp còn lại bằng 0, và trung bình của năm giá trị là 0,142. Macro-F1 cho mỗi lớp trọng số như
nhau, nên một mô hình chỉ đạt giá trị cao khi nhận ra được cả các họ ít mẫu như Gafgyt, Generic. Vì vậy macro-F1 là chỉ
số chính; precision, recall theo từng lớp được báo cáo kèm để thấy mô hình sai ở lớp nào.

### 3.1.2 So sánh sáu mô hình

*Bảng 3.1: Macro-F1 trên tập kiểm thử theo mô hình và bài toán*

| Mô hình | family | Khoảng tin cậy 95% (family) | malfam | mirai | binary |
|---|---|---|---|---|---|
| Đa số | 0,142 | 0,139–0,144 | 0,245 | 0,3584 | 0,3539 |
| Hồi quy logistic | 0,663 | 0,598–0,724 | 0,609 | 1,0000 | 1,0000 |
| Cây quyết định | 0,637 | 0,604–0,668 | 0,636 | 1,0000 | 1,0000 |
| Random Forest | 0,725 | 0,628–0,806 | 0,665 | 0,9997 | 0,9997 |
| XGBoost | **0,827** | 0,735–0,896 | **0,836** | 1,0000 | 1,0000 |
| LightGBM | 0,795 | 0,684–0,870 | 0,746 | 0,9997 | 0,9997 |

Thử nghiệm so sánh mô hình (`src/offline/exp_benchmark.py`), bảng 2.016 đặc trưng; nguồn:
`outputs/results/offline/benchmark/summary.csv`. Bài toán mirai và binary ghi 4 chữ số vì các giá trị gần 1.

Ba nhận xét từ Bảng 3.1. Thứ nhất, hai bài toán mirai và binary đạt từ 0,9997 trở lên với mọi mô hình học, kể cả hồi
quy logistic, nên chỉ dùng để tham khảo (mục 2.1.8). Thứ hai, ở hai bài toán có họ ít mẫu, hai mô hình tăng cường
gradient vượt rõ Random Forest và cây quyết định. Thứ ba, XGBoost cao hơn LightGBM trên tập kiểm thử, nhưng khoảng tin
cậy 95% của hai mô hình chồng lên nhau (family: 0,735–0,896 so với 0,684–0,870), nên với 3.405 mẫu kiểm thử chưa thể
kết luận mô hình nào tốt hơn. Nhóm dùng LightGBM cho các bước sau; trên cùng máy, thời gian huấn luyện của LightGBM là
35 giây, của XGBoost là 88 giây.

Độ dao động do cách chia dữ liệu được đo bằng cách chia lại với 8 seed khác nhau (cùng cách phân tầng): macro-F1 bài
toán family của LightGBM nằm trong khoảng 0,710–0,828 (trung bình 0,772, độ lệch chuẩn 0,044), trong khi macro-F1 của ba
lớp lớn Benign, Mirai, DarkNexus nằm trong khoảng 0,970–0,996 và MCC trong khoảng 0,986–0,992. Gần như toàn bộ dao động
đến từ hai lớp Gafgyt và Generic, mỗi lớp chỉ có 9–12 mẫu kiểm thử. Vì vậy chênh lệch macro-F1 năm lớp nhỏ hơn khoảng
0,03 giữa hai mô hình không được dùng để xếp hạng. Nguồn: `outputs/results/offline/select_sens/grouped_seed_variance.csv`
(dòng "theo Hash").

Trọng số lớp (mục 1.5) cũng được so với các cách xử lý mất cân bằng khác bằng kiểm định chéo 5 phần trên tập huấn luyện
và tập kiểm định: macro-F1 trung bình 0,792 với trọng số cân bằng, 0,760 khi không dùng trọng số, 0,768 với trọng số căn
bậc hai và 0,774 khi lặp mẫu các lớp nhỏ; macro-F1 ba lớp lớn không đổi (0,969–0,970). Nguồn:
`outputs/results/offline/robust/summary.csv`.

### 3.1.3 Kết quả theo từng lớp

*Bảng 3.2: Precision, recall, F1 theo lớp của LightGBM, bài toán family (tập kiểm thử)*

| Lớp | Precision | Recall | F1 | Số mẫu kiểm thử |
|---|---|---|---|---|
| Benign | 1,0000 | 1,0000 | 1,0000 | 1.865 |
| Mirai | 0,9912 | 0,9932 | 0,9922 | 1.474 |
| DarkNexus | 0,8462 | 1,0000 | 0,9167 | 44 |
| Gafgyt | 1,0000 | 0,5000 | 0,6667 | 12 |
| Generic | 0,6000 | 0,3000 | 0,4000 | 10 |

Mô hình kết quả cuối (LightGBM, 2.016 đặc trưng); nguồn: `outputs/results/offline/benchmark/per_class.csv`.

Hai lớp lớn Benign và Mirai gần như không có lỗi, DarkNexus được nhận ra đủ 44/44 mẫu. Điểm yếu nằm ở hai lớp ít mẫu
nhất: Gafgyt chỉ được nhận đúng 6/12 mẫu, Generic 3/10 mẫu. Ma trận nhầm lẫn chuẩn hóa theo hàng (Hình 3.1) cho thấy
mọi mẫu bị nhầm của hai lớp này đều bị dự đoán là Mirai; ở chiều ngược lại, 8 mẫu Mirai bị dự đoán là DarkNexus và 2 mẫu
là Generic. Gafgyt và Generic cũng là hai lớp có ít mẫu huấn luyện nhất (38 và 29 mẫu).

@@vẽ_lại hinh_3_1 | Hình 3.1: Ma trận nhầm lẫn chuẩn hóa theo hàng của LightGBM, bài toán family (tập kiểm thử) | Nguồn: outputs/results/offline/benchmark/confusion_lgbm_family.csv (vẽ bằng docs/review/scripts/tamhv14_figures.py).

### 3.1.4 Lựa chọn đặc trưng và mô hình gọn

Quy trình sáu bước được trình bày ở mục 2.1.10; mục này trình bày kết quả.

**Đường K và độ ổn định.** Sau bước lọc ban đầu còn 1.558 đặc trưng. Trên đường K của thứ hạng đồng thuận (Hình 3.3),
macro-F1 kiểm định cao nhất ở K = 100 (0,803), nên K\* = 100. Đường K của gain đạt giá trị cao nhất ở K = 20 (0,836)
nhưng không đơn điệu (0,747 ở K = 30), nên giá trị này không đáng tin bằng; quy tắc chọn K\* theo thứ hạng đồng thuận
được đặt trước khi chạy. Độ ổn định của tập 100 đặc trưng đầu qua 5 lượt (chỉ số Nogueira; Jaccard trong ngoặc) là 0,93
(0,87) với thông tin tương hỗ, 0,44 (0,31) với gain, 0,55 (0,41) với mean|SHAP| và 0,65 (0,51) với thứ hạng đồng thuận.
Thông tin tương hỗ ổn định nhất nhưng cho macro-F1 thấp nhất ở hầu hết các K; thứ hạng đồng thuận ổn định hơn gain và
SHAP khi dùng riêng. Với Jaccard 0,51, hai lượt có chung khoảng 67 trong 100 đặc trưng.

@@vẽ_lại hinh_3_3 | Hình 3.3: Macro-F1 trên tập kiểm định theo số đặc trưng K và cách xếp hạng | Nguồn: outputs/results/offline/select/k_curve.csv (vẽ bằng docs/review/scripts/tamhv14_figures.py).

**Thành phần bộ K\* = 100.** Bộ gồm 40 đặc trưng strace thuộc 29 lời gọi hệ thống, 38 đặc trưng sar và 22 đặc trưng
pcap; theo thống kê có 54 đặc trưng mean, 32 std, 14 max. Khi triển khai cần thu 29 loại lời gọi, 29 bộ đếm sar và 15
trường pcap. Trên tập kiểm định, cấu hình gọn được chọn là 50 cây, độ sâu 4 (macro-F1 kiểm định 0,810, cao nhất trong 6
cấu hình thử).

**Mô hình gọn so với mô hình đầy đủ.** Bảng 3.3 so sánh trên tập kiểm thử theo thiết kế 2 × 2: số đặc trưng (100 hoặc
1.558) và cấu hình cây (50 cây độ sâu 4, hoặc 300 cây độ sâu 8). Ô 100 đặc trưng, 50 cây là mô hình gọn kết quả cuối; ô
1.558 đặc trưng, 300 cây là mô hình LightGBM đầy đủ (cùng mô hình ở Bảng 3.1).

*Bảng 3.3: Mô hình gọn và mô hình đầy đủ (bài toán family, tập kiểm thử)*

| Số đặc trưng | Cấu hình cây | Macro-F1 [khoảng tin cậy 95%] | Macro-F1 ba lớp lớn | Kích thước | Độ trễ p50 |
|---|---|---|---|---|---|
| 100 (K\*) | 50 cây, độ sâu 4 | **0,840** [0,740–0,901] | 0,970 | 394 KB | 1,4 ms |
| 100 (K\*) | 300 cây, độ sâu 8 | 0,824 [0,702–0,895] | 0,975 | 2.207 KB | 1,5 ms |
| 1.558 | 50 cây, độ sâu 4 | 0,822 [0,727–0,888] | 0,970 | 446 KB | 4,5 ms |
| 1.558 | 300 cây, độ sâu 8 | 0,795 [0,678–0,870] | 0,971 | 2.142 KB | 4,6 ms |

Thử nghiệm thiết kế 2 × 2 (`src/offline/exp_validity3.py`); nguồn: `outputs/results/offline/validity3/design_2x2.csv`.
Độ trễ dự đoán một mẫu đo bằng Python trên máy trạm, không phải thiết bị IoT.

Ba con số dễ nhầm được phân biệt như sau: 0,803 là macro-F1 **kiểm định** của K = 100 trên đường K (LightGBM 150 cây,
tốc độ học 0,2); 0,824 là macro-F1 kiểm thử của 100 đặc trưng với cấu hình 300 cây, độ sâu 8; 0,840 là macro-F1 kiểm
thử của mô hình gọn kết quả cuối. Đọc Bảng 3.3: kích thước giảm chủ yếu nhờ cấu hình cây (2.142 KB xuống 446 KB khi giữ
nguyên 1.558 đặc trưng), độ trễ giảm chủ yếu nhờ số đặc trưng (4,5 ms xuống 1,4 ms khi giữ nguyên cấu hình 50 cây).
Chênh lệch macro-F1 năm lớp giữa bốn ô nằm trong khoảng tin cậy và chỉ đến từ hai lớp nhỏ: macro-F1 ba lớp lớn là
0,970–0,975 ở cả bốn ô. Vì vậy mô hình gọn được hiểu là tương đương mô hình đầy đủ về chất lượng, nhỏ hơn khoảng 5,4 lần
và nhanh hơn khoảng 3 lần; so riêng mô hình gọn với mô hình 300 cây, 1.558 đặc trưng sẽ đánh giá quá cao lợi ích của
việc lựa chọn đặc trưng.

**Hạn chế.** (i) 10/100 đặc trưng của bộ K\* có tương quan Spearman lớn hơn 0,8 với số dòng của Hash ở ít nhất một
nguồn (`select/length_flags.csv`), nên cần thận trọng khi diễn giải các đặc trưng này. (ii) 9 trong 38 đặc trưng sar
thuộc cột lệch thiết bị (mục 2.1.5). (iii) Bộ K\* = 100 giảm mạnh khi giữ lại ARM (mục 3.1.6). (iv) K\* từng được sửa từ
200 xuống 100 sau khi đã xem kết quả kiểm thử của một lần thực hiện thí nghiệm trước đó (mục 2.1.10).

### 3.1.5 Giải thích bằng SHAP

Hình 3.2 là 20 đặc trưng có mean|SHAP| cân bằng theo lớp (mục 1.6) cao nhất của mô hình LightGBM, tính trên tập kiểm
thử; trong đó có 11 đặc trưng strace, 6 đặc trưng sar và 3 đặc trưng pcap. Xét mean|SHAP| riêng của từng lớp, 16/20 đặc
trưng có hơn 80% độ quan trọng thuộc về một lớp, ví dụ `strace_sem_mmap_max`, `strace_sem_sigprocmask_max`,
`strace_sem_readlink_mean` thuộc về DarkNexus; `strace_sem_set_tid_address_mean` thuộc về Benign;
`sar_network_net_etcp_retrseg_mean`, `strace_sem_mprotect_std` thuộc về Gafgyt; `strace_sem_sendto_mean` thuộc về
Generic; `strace_sem_writev_std` thuộc về Mirai. SHAP giải thích mô hình đã học, không chứng minh quan hệ nhân quả giữa
đặc trưng và hành vi độc hại (mục 1.6).

@@vẽ_lại hinh_3_2 | Hình 3.2: 20 đặc trưng có mean|SHAP| cân bằng theo lớp cao nhất (LightGBM, bài toán family, tập kiểm thử) | Nguồn: outputs/results/offline/explain/global_top.csv (vẽ bằng docs/review/scripts/tamhv14_figures.py).

### 3.1.6 Kiểm tra trên kiến trúc chưa thấy

Để kiểm tra mô hình có dùng được cho kiến trúc chưa có trong tập huấn luyện hay không, nhóm làm thử nghiệm giữ lại một
kiến trúc: toàn bộ mẫu của một kiến trúc làm tập kiểm thử, LightGBM (300 cây, độ sâu 8) được huấn luyện trên mẫu của ba
kiến trúc còn lại; lặp lại cho cả bốn kiến trúc (Bảng 3.4). Cột "Phép chia chính" là kết quả trên tập kiểm thử của phép
chia 64/16/20.

*Bảng 3.4: Macro-F1 bài toán family theo bộ đặc trưng, phép chia chính và giữ lại một kiến trúc*

| Bộ đặc trưng | Số đặc trưng | Phép chia chính | Giữ ARM | Giữ MIPS | Giữ MIPSEL | Giữ x86 |
|---|---|---|---|---|---|---|
| Đầy đủ (ba nguồn) | 2.016 | 0,795 | 0,298 | 0,757 | 0,748 | 0,574 |
| A: K\* = 100 (ba nguồn) | 100 | 0,824 | 0,276 | 0,748 | 0,754 | 0,573 |
| C: K\* bỏ đặc trưng sar | 62 | 0,783 | 0,536 | 0,747 | 0,742 | 0,679 |
| F: strace chung bốn kiến trúc | 276 | 0,769 | 0,491 | 0,755 | 0,770 | 0,728 |

Thử nghiệm (`src/offline/exp_chooseset.py`, `exp_loaosets.py`); nguồn: `outputs/results/offline/final_features/comparison.csv`,
dòng "Đầy đủ" từ `outputs/results/offline/loaosets/loao_sets.csv`. Bộ F gồm 92 lời gọi có ở cả bốn kiến trúc × 3 thống
kê, không qua lựa chọn đặc trưng. Cột "Phép chia chính" dùng LightGBM 300 cây, độ sâu 8 với 100 đặc trưng nên giá trị
của bộ A là 0,824, khác 0,840 của mô hình gọn (Bảng 3.3).

Kết quả giảm mạnh khi giữ lại ARM: bộ K\* = 100 chỉ đạt 0,276, và 89% mẫu lành tính ARM bị dự đoán là một họ mã độc.
Bộ C (bỏ đặc trưng sar) và bộ F (chỉ lời gọi chung) cho kết quả ở ARM và x86 cao hơn, còn kết quả trên phép chia chính
thấp hơn. Điều này phù hợp với hai đặc điểm đã nêu: mỗi Hash ARM có rất ít dòng strace (mục 1.4) và sar mang dấu vết kiến
trúc (mục 2.1.7). Các bộ C và F là thử nghiệm; việc dùng chúng làm bộ đặc trưng chính được để ở hướng phát triển. Thử
nghiệm này dùng cấu hình LightGBM khác thử nghiệm so sánh tên gốc và tên chuẩn hóa ở mục 2.1.4 (150 cây, tốc độ học 0,2),
nên giá trị giữ ARM của bộ đầy đủ là 0,298 ở đây và 0,312 ở mục 2.1.4.

### 3.1.7 Chất lượng theo số lời gọi quan sát

Hình 3.4 là macro-F1 bài toán family khi mô hình chỉ dùng N dòng strace đầu tiên của mỗi Hash (một mô hình riêng cho mỗi
N, mục 1.9). Với 1 dòng, mô hình không phân biệt được các lớp (0,001); từ 2 dòng đã đạt 0,469; sau đó tăng dần lên 0,689
ở 50 dòng và 0,768 ở 1.000 dòng, ngang với khi dùng toàn bộ dữ liệu strace của Hash (0,763). Kết quả này là cơ sở để
dùng mô hình theo mốc ở phần trực tuyến (mục 2.2.1).

@@vẽ_lại hinh_3_4 | Hình 3.4: Macro-F1 bài toán family theo số dòng strace đầu tiên (tập kiểm thử) | Nguồn: outputs/results/offline/early/horizon_family.csv (vẽ bằng docs/review/scripts/tamhv14_figures.py).
