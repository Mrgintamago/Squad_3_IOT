# Rà soát phân tích đặc trưng, SHAP, lựa chọn đặc trưng (22/11/2026)

Phạm vi: code `src/offline` (exp_select, exp_explain, features, data, splits, zoo, metrics), báo cáo `DATN_Squad3_IoT_ban_day_du (1).docx`, và đối chiếu tài liệu công khai.
Không dùng LIME (theo yêu cầu). Đã sửa code (mục 7) và tạo bản docx mới; chưa commit.

Cách đọc mức độ: **Cao** = ảnh hưởng kết luận trong báo cáo. **Trung** = có thể ảnh hưởng, cần kiểm. **Thấp** = làm sạch hoặc tối ưu.
Nhận xét về code do một agent đọc code (chưa chạy) nêu ra, tôi chưa kiểm lại từng dòng trừ chỗ có ghi "đã kiểm". Phần đối chiếu nguồn ngoài chỉ dựa trên kết quả tìm kiếm, chưa đọc toàn văn.

## 1. Kết luận ngắn
- Về **thủ tục**, không thấy test bị dùng sai chỗ: mọi bước xếp hạng, chọn K\*, chọn cấu hình gọn đều học trên train hoặc val, test mở một lần (`exp_select.py:288-294`). Công thức Nogueira, Jaccard, bootstrap CI đúng. Điều này **không** chứng minh pipeline hợp lệ về nội dung: rò rỉ gần-trùng, lối tắt ngày thu/kiến trúc/độ dài là vấn đề khác (xem mục 8-10).
- Điểm yếu thật nằm ở **độ tin cậy của lựa chọn**, không phải rò rỉ: dung sai K\* (0,01) nhỏ hơn nhiễu của val; chưa chia theo nhóm bản ghi strace trùng; LightGBM chưa đặt chế độ xác định.
- **Điểm sai nặng nhất nằm ở báo cáo, không ở code:** diễn giải top-10 SHAP ở mục 4.5.1 (xem mục 3).

## 2. Code

### 2.1 Đúng/sai và rò rỉ
| # | Mức | Phát hiện | Vị trí | Cách sửa |
|---|---|---|---|---|
| 1 | Trung | Hash khác nhau nhưng strace giống hệt có thể ở hai phía split. `strace_sig` (`features.py:135-140`) không dùng để gom nhóm. Rò rỉ gần-trùng giữa train/val/test và giữa 5 fold, làm CI quá hẹp. Số liệu audit: 22,9% Hash test trùng train (ARM 71%). Báo cáo có kiểm tra bỏ trùng (0,795 → 0,796) nên tác động lên kết quả cuối nhỏ, nhưng K\*, đường K và độ ổn định chưa kiểm | `splits.py:37-44, 101-103` | `StratifiedGroupKFold` theo `strace_sig`; báo cáo thêm phép thử bỏ trùng cho bước chọn đặc trưng |
| 2 | Thấp (hạ từ Trung: thêm chỉ báo thiếu cho MI chỉ đổi 2% tập chọn, Jaccard 0,98, mục 8.2) | MI điền NaN bằng trung vị nên cột "hằng nhưng có NaN" thành hằng, MI ≈ 0. Gain và SHAP thấy NaN. Xếp hạng đồng thuận lệch cho cột SAR chỉ có ở một kiến trúc | `exp_select.py:80` | Thêm cột chỉ báo `isna` cho MI, hoặc bỏ MI khỏi đồng thuận với nhóm cột này |
| 3 | Trung | `TOL = 0,01` nhỏ hơn nhiễu val: 1 Hash lớp hiếm lệch ~0,02 macro-F1. K\* và cấu hình gọn thực chất do nhiễu quyết định. Val dùng hai lần (K rồi cấu hình) | `exp_select.py:38,159-161,279` | Quy tắc một độ lệch chuẩn trên CV trong train, hoặc bootstrap val |
| 4 | Trung | Độ ổn định đo trên quy trình khác với quy trình chọn thật: mỗi fold lấy top-K\* chưa tỉa Spearman, còn tập chọn là bản đã tỉa. Các fold chung 80% train nên Nogueira lạc quan | `exp_select.py:251-260` | Tỉa từng fold, hoặc ghi caveat |
| 5 | Trung-thấp | Mẫu SHAP/MI trong bước chọn là ngẫu nhiên không phân tầng; nếu một lớp vắng, `_shap_balanced` bỏ lớp đó, các fold không so sánh được | `exp_select.py:67-69,78,86` | Dùng `_sample` phân tầng của `exp_explain.py:97-105` |
| 6 | Trung-thấp | "STRACE top-50 (đối chiếu Zhang)" lấy 50 cột `strace_sem_*`, mỗi syscall 3 cột (mean/std/max) nên chỉ ~17 syscall; thứ hạng là đồng thuận toàn cục. Nên gọi đúng tên hoặc chọn theo 50 syscall | `exp_select.py:286` | Đổi tên cột trong bảng 4.4 hoặc chọn lại |
| 7 | Thấp | Tỉa Spearman chỉ áp cho "dong_thuan_da_tia"; các đường mi/gain/shap không tỉa nên so sánh không công bằng | `exp_select.py:241-242` | Ghi chú trong báo cáo |
| 8 | Thấp | Cột `giu_sau_tia` ghi nhãn sai (so với `order_cons[:CORR_TOP]` thay vì danh sách `kept`) | `exp_select.py:245` | Sửa |
| 9 | Thấp | `_length_flags` dùng mọi Hash train kể cả họ ngoài bài toán family | `exp_select.py:269` | Lọc theo bài toán |
| 10 | Thấp | `_compact` đọc `selected_features.json` không so `split_id`; `get_split` ghi đè split khi tập Hash đổi mà không báo | `exp_explain.py:230-241`, `splits.py:55-59` | Kiểm `split_id`, cảnh báo |
| 11 | Thấp | Permutation: macro-F1 trên val cho nhiều giá trị 0/hòa, `PERM_REPEATS=3` ít, `sort_values` không ổn định nên Jaccard với SHAP dễ lệch | `exp_explain.py:125-131` | Dùng log-loss, tăng lặp, `kind="stable"` |
| 12 | Thấp | Bootstrap CI chỉ phản ánh phương sai test, không có phương sai huấn luyện. Muốn kết luận "gọn ≈ đầy đủ" nên bootstrap hiệu số theo cặp | `metrics.py:77-88` | Thêm CI hiệu số ghép cặp |

Các phần xác nhận đúng: permutation chỉ tính cột gain>0 (đúng, vì cột chưa từng tách có importance bằng 0 chính xác); `_sample` phân tầng; xử lý đầu ra SHAP đa lớp (list hay mảng 3 chiều) và thứ tự lớp khớp `LabelEncoder`; cân bằng lớp "mean|SHAP| lớp c trên mẫu lớp c rồi trung bình đều".

### 2.2 SHAP
- **Chưa nêu chế độ TreeSHAP.** Cần ghi `TreeExplainer` đang dùng chế độ path-dependent mặc định (không có tập nền). Với đặc trưng tương quan mạnh, chế độ này chỉ xấp xỉ kỳ vọng có điều kiện; chế độ interventional (có tập nền 100–1.000 mẫu) có thể cho thứ hạng khác ([arXiv 2302.08434](https://arxiv.org/pdf/2302.08434), [tài liệu SHAP](https://shap.readthedocs.io/en/stable/generated/shap.TreeExplainer.html)). Cần kiểm tra chế độ trong code trước khi ghi vào báo cáo.
- **Log-odds, không phải xác suất.** Đóng góp SHAP là vào logit thô của từng lớp. Câu "đẩy về Mirai" chỉ đúng cho logit của lớp Mirai. Nên chú thích `exp_explain.py:273,304`.
- **Nhị phân sẽ lỗi:** bài toán mirai cho SHAP dạng (n,f), `sv[y==c,:,i]` ném IndexError. Chưa gọi nên chưa lỗi.
- Trung bình đều giữa lớp là lựa chọn thiết kế. Nó làm lớp hiếm (DarkNexus 44 mẫu test, Gafgyt 12, Generic 10) có sức nặng bằng Mirai/Benign. Đây chính là lý do `mmap_max` (DarkNexus 7,49) đứng đầu. Nên ghi trong báo cáo.

### 2.3 Hiệu quả (vệ sinh mã, không phải khoa học đặc trưng; ước tính là của agent, chưa đo từng phần. Chỉ đo tổng thời gian `explain`: 328 s xuống 216-228 s)
| Mức | Việc | Ước tính |
|---|---|---|
| Cao | `_permutation` gọi `model.predict` + `metrics.evaluate` (cả MCC, balanced accuracy, per_class) cho mỗi cột × 3 lần. Chuyển sang ndarray một lần, F1 bằng `np.bincount` | nhanh hơn 3–6 lần |
| Trung | Bootstrap 500 lần `f1_score` trên mảng `object`, gọi ~6 lần. Mã hóa nhãn số, confusion matrix vector hóa | nhanh hơn 20–50 lần |
| Trung | SHAP trong chọn đặc trưng: 1.500 dòng ngẫu nhiên × 5 lớp mỗi fold, chỉ dùng lớp đúng. Dùng mẫu phân tầng trần ~300/lớp | nhanh và ổn định hơn |
| Thấp | Dựng lại `TreeExplainer` ~14 lần; huấn luyện mô hình đầy đủ 2 lần giống nhau; đường K huấn luyện 29 mô hình tuần tự; đo độ trễ khi `n_jobs` đa luồng (số đo gồm chi phí tạo luồng, ảnh hưởng Bảng 4.4) | cache, joblib, `n_jobs=1` khi đo |

### 2.4 Tái lập
- **Trung:** `zoo.py:56-58` thiếu `deterministic=True` và `force_row_wise=True`. Theo tài liệu LightGBM, chọn row/col-wise tự động có thể lệch giữa các lần chạy. Gain và permutation chịu ảnh hưởng trực tiếp. Thực nghiệm ở mục 4 không thấy lệch giữa hai lần chạy cùng máy.
- Thấp: một `rng` dùng chung trong `exp_select.py:222` nên thêm/bớt bước đổi mẫu các bước sau; tie-break `sort_values` không ổn định; `_rank` dùng `average` ở một nơi, `min` ở nơi khác.

## 3. Báo cáo docx: chỗ không ổn (đã đối chiếu số liệu)

### 3.1 Cao: mục 4.5.1, diễn giải top-10 SHAP gán cho Mirai
Báo cáo: top-10 "phản ánh hoạt động quét cổng 23 đặc trưng của Mirai", "Hình 4.8 cho thấy giá trị cao của các đặc trưng này đẩy dự đoán về phía Mirai".

Số liệu (`explain/per_family_top.csv`, tính từ `explain/local_cases.csv` và mô hình đã huấn luyện, hướng tác động Spearman giá trị~SHAP lớp Mirai, đo ở lần chạy 20/11):

| Đặc trưng | Họ chủ yếu phục vụ (mean abs SHAP) | Hướng lên Mirai (Spearman) |
|---|---|---|
| strace_sem_mmap_max | DarkNexus 7,49 (Mirai 1,46) | −0,93 |
| strace_sem_set_tid_address_mean | Benign 6,31 | −0,88 |
| strace_sem_sigprocmask_max | DarkNexus 3,14 | −0,78 |
| sar_network_net_etcp_retrseg_mean | Gafgyt 1,73 | −0,19 |
| strace_sem_readlink_mean | DarkNexus 1,26 | +0,71 |
| sar_network_net_sock_tcpsck_mean | Gafgyt 1,18 | −0,05 |
| strace_sem_mprotect_std | Gafgyt 1,24 | −0,84 |
| pcap_Telnet_mean | Benign 0,61 / DarkNexus 0,43 | +0,76 |
| strace_sem_sendto_mean | Generic 1,03 | −0,02 |
| strace_sem_writev_std | Mirai 1,09 | −0,77 |

Hệ quả:
- Chỉ `writev_std` (và một phần `mmap_max`) là đặc trưng của Mirai; còn lại phục vụ DarkNexus (3), Gafgyt (3), Benign (1), Generic (1).
- Ba đặc trưng đầu của top-10 có hướng ngược câu hiện tại: giá trị thấp hoặc bằng 0 đẩy về Mirai. Ca Mirai ARM đúng có `mmap_max = 0`, `writev_std = 0`.
- Phù hợp với bản ghi Mirai ngắn (lối tắt độ dài, mục 3.2) hơn là hành vi quét cổng. Chỉ `pcap_Telnet_mean` khớp hành vi Telnet.
- Số Spearman tính từ mẫu 2.000 Hash test, chưa kèm khoảng tin cậy; cần chạy lại khi sửa báo cáo.

Văn bản thay thế đề xuất (đã cập nhật sau kiểm tra hướng theo tập con, mục 10.1):
> Mỗi đặc trưng trong top-10 chủ yếu phục vụ một họ: `mmap_max`, `sigprocmask_max`, `readlink_mean` cho DarkNexus; `set_tid_address_mean` cho Benign; `etcp_retrseg_mean`, `tcpsck_mean`, `mprotect_std` cho Gafgyt; `sendto_mean` cho Generic; chỉ `writev_std` thuộc Mirai (Hình 4.9). Vì độ quan trọng cân bằng lấy trung bình đều giữa năm lớp, một họ có SHAP lớn trên vài chục mẫu (DarkNexus 44 mẫu kiểm thử, Gafgyt 12, Generic 10) đủ để đưa đặc trưng lên đầu. Với lớp Mirai, hướng tác động khác giả thiết ban đầu: giá trị thấp hoặc bằng 0 của `mmap_max`, `set_tid_address_mean`, `sigprocmask_max`, `mprotect_std`, `writev_std` đẩy dự đoán về Mirai (Spearman −0,77 đến −0,93). Với `mmap_max` và `mprotect_std`, hướng này giữ nguyên khi chỉ xét bản ghi dài (≥ 500 lời gọi: −0,95 và −0,89) và trong từng kiến trúc (−0,89 đến −0,97), nên không chỉ là hiệu ứng của bản ghi ngắn; với `sigprocmask_max` hướng này biến mất ở bản ghi ngắn (+0,12). Nguyên nhân chưa xác định (có thể liên quan cách biên dịch tĩnh/động của mẫu, mục 3.2c). Chỉ `pcap_Telnet_mean` (+0,76) khớp hoạt động quét Telnet của Mirai, và hướng này đảo dấu (−0,62) khi chỉ xét các Hash Mirai dài. Các diễn giải theo hành vi vì vậy chỉ ở mức giả thuyết.

### 3.2 Trung: chọn K\* và cấu hình gọn trên val nhiễu
Mục 4.3 chọn K\*=100 bằng quy tắc "trong 0,01 so với tốt nhất". Đường K của chính báo cáo dao động ±0,05–0,09 (gain K=20: 0,836, K=30: 0,747), val chỉ có vài chục mẫu lớp hiếm. Báo cáo đã ghi "nằm trong mức dao động" nhưng vẫn dùng ngưỡng 0,01. Sửa: nêu rõ K\*=100 là điểm cực đại của đường đồng thuận (0,803) nhưng chênh lệch với các K lân cận không có ý nghĩa thống kê; thêm phép thử bootstrap hoặc CV.

### 3.3 Trung: bảng 4.4, nhận định "nhanh hơn 3,5 lần"
Lần chạy lại 20/11 cho độ trễ p50 gọn/đầy đủ: 0,99/4,75 ms (≈ 4,8 lần), báo cáo ghi 1,5/5,2 (≈ 3,5 lần). Độ trễ phụ thuộc lần đo (xem mục 2.3, `n_jobs`). Nên ghi khoảng "3,5–5 lần" kèm điều kiện đo.

### 3.4 Thấp, nhưng nên thêm
- Ghi chế độ TreeSHAP, kích thước tập nền và lựa chọn trung bình đều giữa lớp (mục 2.2).
- Chỉ số Nogueira (0,44; 0,55; 0,66; 0,93): công thức đúng ([JMLR 17-514](https://jmlr.org/papers/v18/17-514.html)) nhưng không tìm thấy nguồn cho ngưỡng diễn giải. Nếu báo cáo gán "ổn định/không ổn định" cho các con số này, ghi là quy ước kiểu thang Fleiss kappa, đừng gán cho tác giả Nogueira.
- Ngưỡng Spearman 0,95 và dung sai 0,01: là lựa chọn của đồ án, không có nguồn; thêm phân tích độ nhạy hoặc ghi rõ.
- Báo cáo Jaccard ở nhiều k kèm tương quan hạng (Jaccard phụ thuộc k) ([arXiv 2405.20200](https://arxiv.org/pdf/2405.20200)).
- Ngưỡng |ρ| > 0,8 cho cờ lối tắt độ dài bỏ sót `pcap_Telnet_mean` (ρ = 0,78 với n_pcap).
- Permutation importance với đặc trưng tương quan: nêu hạn chế (đánh giá thấp cả hai đặc trưng) ([scikit-learn](https://scikit-learn.org/1.7/_sources/modules/permutation_importance.rst.txt)).
- Mục 4.11: thêm "SHAP tính trên 2.000 Hash; họ hiếm chỉ 10–44 mẫu".

### 3.5 Đã kiểm khớp số liệu (chỉ chứng minh số tái lập và nhất quán với đầu ra, KHÔNG chứng minh đặc trưng hợp lệ)
Bảng 4.2 (precision/recall/F1 theo lớp); Bảng 4.6 (Jaccard giữa phương pháp); top-10 SHAP; 40 strace / 38 SAR / 22 PCAP; 29 lời gọi; 10/100 đặc trưng tương quan độ dài (đã kiểm: đúng); K\*=100 val 0,803; 22,9% Hash trùng; kích thước split 10.894/2.724/3.405; mục 3.2 (số ngày, tỷ lệ trùng, 0,981/0,979); số "ρ = 0,61 với nghịch đảo độ dài" (đúng: Spearman với nghịch đảo độ dài strace ở các Hash có lời gọi đó, `exp_audit.py:435`).
Lưu ý: ở bản trước của `feature_analysis_revisions.md` mục A2 nói ρ = 0,61 sai là nhầm của tôi; số đó đúng.

## 4. So sánh hai lần chạy (tái lập)
Chạy lại `audit`, `select`, `explain` lần thứ hai (22/11, cùng máy, cùng WSL, cùng cache đặc trưng) và so với lần chạy 20/11:

| Kết quả | Hai lần chạy giống nhau? |
|---|---|
| `select/test.csv`: macro-F1, MCC, recall Mirai (3 mô hình) | Giống hệt (chênh 0) |
| `select/k_curve.csv` (32 điểm), `stability.csv` (Nogueira, Jaccard) | Giống hệt |
| `selected_features.json` (K\*=100, danh sách và thứ tự) | Giống hệt |
| `explain/global_top.csv` (SHAP, gain, permutation, 2.016 cột) | Giống hệt |
| Top-10 SHAP, top-20 SHAP, top-20 permutation, Jaccard giữa phương pháp | Giống hệt |
| Độ trễ (p50) | Khác: chênh tới 0,80 ms. SHAP/dự đoán: 6,95/4,94 ms (tỷ lệ 1,41) so với 8,05/6,04 ms (1,33) |

Kết luận:
- Trên cùng một máy, kết quả **tái lập chính xác**, chỉ có độ trễ dao động. Rà soát code đã lo ngại thiếu `deterministic=True`; thực nghiệm này không thấy lệch, nên lo ngại đó chưa được xác nhận trên máy này. Nó vẫn đáng đặt để chắc chắn khi đổi máy hay số luồng.
- Lần chạy lại đầu tiên (20/11) đã khác một vài giá trị so với kết quả lưu trong Git (ví dụ gain K=50: 0,7584 → 0,7680; shap K=200: 0,7617 → 0,7695). Vậy sự khác biệt là giữa **máy hoặc môi trường** (phiên bản thư viện, số luồng), không phải giữa các lần chạy. Chưa xác định được nguyên nhân cụ thể.
- Hệ quả cho báo cáo: các số F1, MCC, K\*, danh sách đặc trưng không đổi; chỉ các số đường K và độ trễ có thể lệch nhẹ nếu người khác chạy lại. Nên ghi phiên bản `lightgbm`, `shap`, số luồng vào Phụ lục B. Phiên bản trong WSL: lightgbm 4.7.0, shap 0.54.1.

## 5. So với nguồn ngoài: kết quả có lệch không?
- Chưa tìm thấy công trình công khai nào báo cáo SHAP hoặc chọn đặc trưng trên strace của CIC-YNU-IoTMal 2026; không có số liệu đối chiếu trực tiếp cho top đặc trưng và Jaccard 0,2–0,3. Trang bộ dữ liệu: [CIC UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Không có nguồn mâu thuẫn với kết luận "đặc trưng bộ nhớ nằm đầu bảng". Một bài phân loại mã độc theo syscall dùng mmap/mprotect làm đặc trưng ([arXiv 2208.04891](https://arxiv.org/pdf/2208.04891)) nhưng không có xếp hạng. Các lời gọi này là nền của nạp tiến trình nên có thể phản ánh độ dài bản ghi hoặc kiến trúc hơn là hành vi; cách kiểm là chuẩn hóa theo tổng số syscall và phân tầng theo kiến trúc.
- Jaccard giữa các phương pháp thấp (0,2–0,3) hợp lý về định tính: bất đồng giữa các phương pháp xếp hạng là phổ biến ([arXiv 1910.08534](https://arxiv.org/pdf/1910.08534)); không có con số chuẩn để gọi là bình thường.
- Cách đánh giá khớp khuyến nghị: Arp et al. (sampling bias, spurious correlation) ([USENIX 2022](https://www.usenix.org/conference/usenixsecurity22/presentation/arp)), TESSERACT (chia theo thời gian) ([USENIX 2019](https://usenix.org/conference/usenixsecurity19/presentation/pendlebury)). Báo cáo đã làm kiểm tra theo ngày và trùng bản ghi; **chưa** có đánh giá chia theo thời gian (huấn luyện cũ, kiểm thử mới) cho bước chọn đặc trưng. Đây là hạn chế cần thừa nhận.
- Lập luận "độ dài bản ghi là lối tắt" chỉ có nguồn từ phân loại văn bản ([arXiv 2212.08399](https://arxiv.org/pdf/2212.08399)), không có nguồn cho mã độc; phần này dựa vào baseline chỉ-độ-dài của chính đồ án, không nên trích như nguồn ngoài.
- Giới hạn của rà soát nguồn: 14 lượt tìm kiếm, chưa mở toàn văn bài nào; ngưỡng Nogueira, Jaccard chuẩn, số lần lặp permutation không tìm được nguồn.

## 6. Việc đề xuất làm tiếp (theo thứ tự)
1. Sửa mục 4.5.1 (mục 3.1 ở trên); thêm bảng họ-phục-vụ và hướng tác động.
2. Đặt LightGBM xác định (`deterministic=True`, `force_row_wise=True`) rồi chạy lại hai lần để kiểm tái lập.
3. Kiểm tra trùng `strace_sig` giữa các phía split cho bước chọn đặc trưng; dùng chia nhóm nếu cần.
4. Thay dung sai 0,01 bằng quy tắc một độ lệch chuẩn; sửa MI cho cột thiếu theo kiến trúc.
5. Tối ưu `_permutation` và bootstrap.

## 7. Đã làm sau rà soát (22/11)

### 7.1 Code (kết quả giữ nguyên, đã kiểm)
| Thay đổi | File | Kết quả kiểm |
|---|---|---|
| `deterministic=True`, `force_row_wise=True` cho LightGBM | `src/offline/zoo.py` | Mọi số giống hệt lần chạy trước |
| `_permutation`: dự đoán trên ndarray, macro-F1 bằng `bincount` (hàm `_macro_f1_int`) | `src/offline/exp_explain.py` | Permutation 2.016 cột giống hệt |
| Bootstrap CI macro-F1 vector hóa | `src/offline/metrics.py` | Khớp sklearn đến 1e-12; CI các mô hình giống hệt |
| Thêm `explain/shap_direction.csv` (hướng tác động lên đầu ra Mirai, hàm `_direction`) | `src/offline/exp_explain.py` | Cột mới; các số trong docx tái lập được từ file này |

Sau khi sửa, `select` và `explain` chạy lại: macro-F1, MCC, CI, đường K, Nogueira, danh sách K\*=100, SHAP, gain, permutation đều **chênh 0** so với trước. `explain` từ 328 s xuống 216–228 s (nhanh hơn khoảng 30%). Đo thời gian chỉ một lần mỗi bên nên con số mang tính tham khảo. 31/31 test trong `src/offline/test_offline.py` đạt.

Chưa làm (vì sẽ đổi số trong báo cáo, cần bạn quyết): thay dung sai K\* 0,01 bằng quy tắc một độ lệch chuẩn; MI cho cột thiếu theo kiến trúc; chia theo nhóm `strace_sig`; tỉa Spearman cho các đường K khác; SHAP phân tầng trong bước chọn. Nên làm theo thứ tự mục 6 và chạy lại các bảng trong báo cáo.

### 7.2 Bản docx mới
`C:\Users\thuyen\Downloads\DATN_Squad3_IoT_ban_sua_2026-11-22.docx` (bản gốc không đổi). Sửa 6 đoạn và 1 ô bảng; số đoạn, bảng, hình giữ nguyên (853 đoạn, 29 bảng, 25 hình):
1. Mục 4.5.1: thay đoạn "Diễn giải theo hành vi" bằng phân tích theo họ phục vụ và hướng tác động (mục 3.1 ở trên).
2. Mục 3.6: nêu chế độ TreeSHAP (path-dependent) và logit thô.
3. Mục 4.3: nêu dung sai 0,01 nhỏ hơn nhiễu nên K\*=100 chỉ là lựa chọn hợp lý.
4. Mục 4.3 và Bảng 4.13: "nhanh hơn 3,5 lần" thành "3,5–5 lần (tùy lần đo)".
5. Mục 4.5.3: hướng tác động ở ca Mirai ARM đúng (`mmap_max = 0`, `writev_std = 0`).
6. Mục 4.11: SHAP trên 2.000 Hash, họ hiếm 10–44 Hash.

Chưa sửa trong docx: chú thích Hình 4.8 và 4.9 (nên thêm "giá trị thấp → Mirai"), mục lục tự động (cập nhật trong Word), không thêm bảng mới. Khi mở file nên xem lại định dạng 6 đoạn đã sửa (giữ định dạng của đoạn gốc).

## 8. Việc "chưa làm" ở mục 7: làm dưới dạng phân tích độ nhạy (bước mới `select_sens`)

Quyết định: **không đổi kết quả chính** (K\*=100, tập 100 đặc trưng, các bảng 4.4 và 4.6). Lý do: K\* đã từng bị sửa sau khi xem test (báo cáo mục 4.11), đổi quy tắc lần nữa sẽ thành chỉnh sau khi biết kết quả. Thay vào đó chạy lại quy trình theo từng biến thể, chỉ dùng train và val, rồi xem kết luận có đổi không. Mã: `src/offline/exp_select_sens.py`; kết quả: `outputs/results/offline/select_sens/`. Chạy: `python src/run_offline.py --steps select_sens` (khoảng 12 phút).

### 8.1 Tiền xử lý
- **Hash bị bỏ khi căn chỉnh** (`dropped_bias.csv`, chỉ tính Hash có nhãn): 604 Hash có nhãn bị loại vì thiếu SAR (3,0%). Tỷ lệ giữ theo kiến trúc: ARM 97,7%, MIPS 93,9%, MIPSEL 95,4%, x86 99,1%. Theo họ: Benign 96,3%, Mirai 96,9%, DarkNexus 97,3%, **Gafgyt 87,0% (mất 9/69)**, các họ còn lại 100%. Không thấy lệch lớn, nhưng họ hiếm mất nhiều nhất. Gần như toàn bộ Hash Unknown (2.647) thiếu strace (khớp báo cáo mục 3.1); riêng MIPSEL có 1.377 Hash Unknown (25% số Hash MIPSEL).
- **Bản ghi strace trùng** (`dup_groups.csv`): 17.023 Hash có 13.207 chữ ký khác nhau; 88 chữ ký dùng chung cho nhiều Hash, gồm 3.904 Hash (23%). 65 chữ ký nằm ở nhiều phần train/val/test. **4 nhóm có nhiều nhãn: 1.289 Hash, trong đó 285 ở test, gần như toàn bộ là Mirai (276 ở test) và DarkNexus (9)**: cùng một bản ghi mang nhãn Mirai ở Hash này và DarkNexus ở Hash khác. Báo cáo hiện không nhắc nhóm đa nhãn; đã thêm một câu vào bản docx mới.
- **Kết quả test khi bỏ các Hash trên** (`dup_test.csv`):

| Mô hình | Toàn bộ test (3.405) | Bỏ Hash trùng bản ghi với train (2.624) | Bỏ nhóm đa nhãn (3.120) |
|---|---|---|---|
| Gọn K\*=100, macro-F1 | 0,840 | 0,849 | 0,851 |
| Đầy đủ, macro-F1 | 0,795 | 0,796 | 0,798 |
| Gọn, macro-F1 ba lớp lớn | 0,970 | 0,977 | 0,980 |

Khoảng tin cậy chồng nhau nhiều; không có dấu hiệu kết quả được thổi phồng bởi bản ghi trùng.

### 8.2 Chọn đặc trưng (`variants.csv`, `k_curve_variants.csv`, `k_curve_pruned.csv`)

| Biến thể | K\* (dung sai 0,01) | K\* (1 sai số chuẩn) | F1 val tại K=100 | Jaccard top-100 so với `exp_select` | Nogueira (K=100) |
|---|---|---|---|---|---|
| V0 tái hiện `exp_select` | 100 | 100 | 0,803 | **1,00** (tái hiện đúng) | 0,655 |
| V1 chia fold theo nhóm bản ghi trùng | 100 | 50 | 0,802 | 0,68 | 0,636 |
| V2 MI có chỉ báo thiếu + SHAP phân tầng | 100 | 100 | 0,801 | 0,98 | 0,656 |

SE bootstrap của F1 val ở K tốt nhất khoảng 0,04 (rộng hơn dung sai 0,01 gấp ~4 lần).

Kết luận:
1. **Chỉ con số K\* ổn định** (100 ở cả hai biến thể theo quy tắc dung sai; 50 với 1-SE + fold theo nhóm). **Nội dung tập đặc trưng thì không bền** (điểm 2), K\* thành 30 khi chia nhóm cho cả pipeline (mục 9.6), và tiêu chí chọn K cũng quyết định K\* (mục 10.1, điểm e). Danh sách ở Phụ lục D nên coi là một trong các tập khả dĩ; K\*=100 là khoảng bão hòa, không phải điểm tối ưu.
2. **Nội dung tập đặc trưng nhạy với cách chia fold:** chia theo nhóm bản ghi trùng chỉ giữ 68% tập đã chọn. Nghĩa là khoảng 1/3 đặc trưng được chọn phụ thuộc vào việc bản ghi trùng nằm ở fold nào. Nên ghi vào báo cáo và coi danh sách top-100 ở Phụ lục D là "một trong các tập khả dĩ".
3. **MI có chỉ báo thiếu** gần như không đổi (Jaccard 0,98): lo ngại về cột "thiếu theo kiến trúc" có ảnh hưởng nhỏ.
4. **Đường K có tỉa Spearman cho cả mi/gain/shap** (`k_curve_pruned.csv`): gain, shap đạt 0,778 và 0,793 ở K=100, 0,759 và 0,798 ở K=200; đồng thuận đã tỉa 0,803 ở K=100. Khác biệt dưới SE nên không xếp hạng được các cách xếp hạng. Cách so ở báo cáo (mục 4.3) là công bằng hơn khi bổ sung bản tỉa này.
5. **Kiểm tra nhiễu theo seed LightGBM cho độ lệch chuẩn 0** (`k_seed_noise.csv`): cấu hình LightGBM mặc định không lấy mẫu con nên `random_state` không có tác dụng. Nhiễu của đường K đến từ mẫu val nhỏ (SE ~0,04), không phải từ mô hình. Đó là lý do bootstrap val là phép đo đúng; tránh trình bày "5 seed" như một thước đo nhiễu.

### 8.3 Đã đưa vào bản docx mới
Thêm 3 câu: Hash bị bỏ khi căn chỉnh (mục 3.1/3.2); kết quả bỏ trùng của mô hình gọn và nhóm đa nhãn (mục 4.1); độ nhạy chọn đặc trưng (mục 4.3). Sau mục 10: tổng cộng 14 đoạn và 1 ô bảng so với bản gốc (thêm 5 câu từ mục 9: ổn định SHAP, chia theo thời gian, chia nhóm, nhóm đa nhãn, chuẩn hóa độ dài).

### 8.4 Còn có thể làm tốt hơn (chưa làm)
- Chia train/val/test theo nhóm `strace_sig` cho toàn bộ pipeline, kèm tính lại mọi bảng. Hiện 65 chữ ký nằm ở nhiều phần (781 Hash test trùng train). Tác động lên kết quả nhỏ (mục 8.1), nên chỉ đáng làm nếu bạn muốn một split sạch hơn cho bản cuối.
- Xử lý nhóm đa nhãn: gộp nhãn hoặc loại khỏi huấn luyện/đánh giá; hiện 1.289 Hash mang nhãn mâu thuẫn với Hash cùng bản ghi. Cần xem lại nguồn nhãn (Mirai hay DarkNexus) trước khi quyết định.
- Đánh giá chia theo thời gian (huấn luyện trên tháng cũ, kiểm thử tháng mới), vì ngày thu thập tách hẳn theo nhãn (mục 3.2a); cần dữ liệu ngày ở mức Hash.
- Chuẩn hóa các đặc trưng `*_mean` theo độ dài bản ghi hoặc thêm bản "theo tỉ lệ" để giảm lối tắt độ dài; phải so với cách hiện tại bằng đúng các bảng LOAO.
- Đánh giá tính ổn định SHAP theo bootstrap mẫu (không chỉ Jaccard giữa phương pháp).

## 9. Thực hiện lần lượt các việc ở mục 8.4 (22/11)

Mỗi việc là một bước mới trong `src/run_offline.py` (`--steps ...`), kết quả ở `outputs/results/offline/<tên bước>/`. Không bước nào đổi kết quả chính.

### 9.1 Chia theo nhóm bản ghi trùng: xem mục 9.6

### 9.2 Nhóm đa nhãn (`select_sens/multilabel_*.csv`, hàm `multilabel_analysis`)
4 nhóm bản ghi strace giống hệt nhưng khác nhãn, 1.289 Hash, **toàn bộ là bản ghi rất ngắn**: 546 Hash ARM chung bản ghi 4 lời gọi (545 Mirai, 1 Gafgyt); 481 Hash ARM chung bản ghi 20 lời gọi (480 Mirai, 1 Agent); 191 Hash x86, 18 lời gọi (190 Mirai, 1 Generic); 71 Hash ARM, 22 lời gọi (49 DarkNexus, 21 Mirai, 1 Generic). Tức mẫu gần như dừng ngay sau khi chạy, strace không phân biệt được. Nhưng SAR/PCAP vẫn phân biệt: số cửa sổ PCAP của Gafgyt trong nhóm là 164, của Mirai là 26.

Kết quả (285 Hash test thuộc nhóm đa nhãn: 276 Mirai, 9 DarkNexus):
| Huấn luyện | Mô hình | Độ chính xác trong nhóm | Recall DarkNexus | macro-F1 test toàn bộ |
|---|---|---|---|---|
| đầy đủ | gọn | 0,986 | 0,889 | 0,840 |
| đầy đủ | đầy đủ | 0,990 | 1,000 | 0,795 |
| bỏ nhóm đa nhãn khỏi train | gọn | 0,990 | 1,000 | 0,847 |
| bỏ nhóm đa nhãn khỏi train | đầy đủ | 0,990 | 1,000 | 0,779 |

Kết luận: **giữ nguyên nhãn**. Mô hình phân biệt được các Hash này nhờ SAR/PCAP (độ chính xác 98,6–99,0%), bỏ chúng khỏi train không cải thiện rõ (chênh trong khoảng tin cậy). Chỉ cần ghi trong báo cáo: bản ghi strace giống hệt không bảo đảm cùng nhãn. macro-F1 riêng trong nhóm (0,36–0,37) không có ý nghĩa vì nhóm chỉ có 2 lớp.

### 9.3 Chia theo thời gian (`temporal/`, `exp_temporal.py`)
Chỉ làm được cho malfam: lành tính toàn bộ ở 01/2026, mã độc ở 04/2025 (2.044 Hash), 06/2025 (5.636), 09/2025 (14). Mốc thời gian là `sar_t0`.

| Giao thức | all | strace | sar | pcap | F1 lớp lớn (all) |
|---|---|---|---|---|---|
| R2 chia ngẫu nhiên (đối chứng) | 0,661 | 0,789 | 0,591 | 0,311 | 0,960 |
| T2 64% đầu → 20% cuối theo thời gian | 0,542 | 0,605 | 0,374 | 0,268 | 0,962 |
| T1 04/2025 → 06+09/2025 | 0,463 | 0,497 | 0,346 | 0,245 | 0,806 |

- macro-F1 giảm 0,12 (T2) và 0,20 (T1) so với chia ngẫu nhiên, nhưng **phần lớn do họ hiếm**: Gafgyt F1 0,59 → 0,25 → 0,03 (ở T1 train chỉ có 3 Gafgyt); Generic ở T2 chỉ 4 mẫu test (F1 = 0). F1 hai lớp lớn không đổi ở T2 (0,96).
- Ở T1 DarkNexus tụt: F1 0,62 (all) so với 0,81 (strace). Dùng thêm SAR/PCAP **làm xấu hơn** khi đổi thời điểm, nhất quán với giả thuyết SAR/PCAP mang dấu vết đợt thu thập (mục 4.2 của báo cáo).
- Khoảng tin cậy rộng (T2: 0,48–0,60); mã độc chỉ có 3 cụm thời gian nên "tương lai" là một đợt thu khác, có thể đã đổi cấu hình sandbox. Đây là bằng chứng bổ sung cho hạn chế đã nêu, không phải ước lượng tổng quát hóa theo thời gian đáng tin.

### 9.4 Chuẩn hóa đặc trưng strace theo độ dài (`normlen/`, `exp_normlen.py`)
Thử `share` (tỉ trọng lời gọi), `cnt` (số lần gọi = mean × n_strace), `share_only` trên cùng tập cột strace dùng chung (LightGBM mặc định):

| Đánh giá | cur | share | cnt | share_only |
|---|---|---|---|---|
| family, split chính | 0,769 | 0,783 | 0,771 | 0,767 |
| malfam, split chính | 0,723 | 0,706 | 0,704 | 0,693 |
| family, giữ lại ARM | **0,491** | 0,447 | 0,291 | 0,476 |
| family, giữ lại x86 | 0,728 | 0,739 | 0,640 | 0,660 |

Kết luận (âm tính): **chuẩn hóa không cải thiện**, và ở ARM làm tệ hơn (`cnt` 0,29). Chỉ 1 trong 276 đặc trưng strace có |Spearman| > 0,8 với độ dài, nên lối tắt độ dài không nằm ở nhiều cột riêng lẻ; cách này không giải quyết vấn đề ARM (nguyên nhân khác: ARM chạy OpenWrt khác, bản ghi 16–34 dòng). Giữ bộ đặc trưng hiện tại; có thể ghi một câu vào báo cáo như một thử nghiệm đã làm.

### 9.5 Ổn định SHAP theo bootstrap (`shapstab/`, `exp_shapstab.py`)
8 mô hình LightGBM trên 8 mẫu bootstrap phân tầng của train, SHAP cân bằng theo lớp trên cùng mẫu test 2.000 Hash:
- Jaccard top-20 giữa các bản sao: **0,33** (thấp nhất 0,21); top-10: 0,37 (thấp nhất 0,18). So với top-20 của mô hình chính: 0,37.
- Spearman trên toàn vector 2.016 độ quan trọng: **0,90**.
- Chỉ 5 đặc trưng nằm trong top-20 của cả 8 bản sao; 15 đặc trưng nằm trong ≥ nửa số bản sao. Năm đặc trưng ổn định tuyệt đối: `mmap_max`, `set_tid_address_mean`, `sigprocmask_max`, `readlink_mean`, `mmap_std` (hệ số biến thiên 5–43%). `mprotect_std` (hạng 7 ở mô hình chính) chỉ có mặt ở 50% bản sao (CV 106%).

**Hệ quả quan trọng cho báo cáo:** Jaccard giữa SHAP và gain/permutation (0,29, 0,29) **không khác** mức nhiễu của chính SHAP khi đổi dữ liệu huấn luyện (0,33). Câu ở mục 4.5.2 ("ba phương pháp bất đồng đáng kể") nên đổi thành: bất đồng giữa phương pháp không vượt mức nhiễu của riêng SHAP; xếp hạng toàn bộ ổn định (Spearman 0,90) còn lựa chọn top-20 thì không (nhiều đặc trưng có độ quan trọng sát nhau). Tương tự, Jaccard giữa kiến trúc (0,11) so với nền nhiễu 0,14–0,21 và nhiễu bootstrap 0,33: không kết luận được khác biệt giữa các kiến trúc (báo cáo đã nói đúng điều này).

### 9.6 Chia train/val/test theo nhóm bản ghi trùng cho cả pipeline (`offline_grouped/`)
Cách bật: `IOT_OFFLINE_SPLIT=grouped python src/run_offline.py --steps benchmark select explain` (kết quả ghi vào `outputs/results/offline_grouped/`, **không đè kết quả chính**; mã: `make_group_split` trong `src/offline/splits.py`, biến `OFFLINE_SPLIT_MODE` trong `src/config.py`). Chia theo `strace_sig`, phân tầng (họ, kiến trúc); nhóm > 100 Hash (1.662 Hash lành tính ARM chung bản ghi 16 dòng, v.v.) ép vào train. Kích thước thực tế 12.030 / 2.205 / 2.788 (khác 64/16/20), không chữ ký nào ở hai phần. Test ít ARM hơn (386) vì thiếu các bản ghi trùng cỡ lớn.

Hai lỗi của cách chia nhóm được phát hiện và sửa trong lúc làm: (1) lần đầu cả nhóm 71 Hash (49 DarkNexus ARM + 21 Mirai + 1 Generic, bản ghi 22 lời gọi) rơi vào test; (2) `StratifiedGroupKFold` luôn xếp nhóm lớn vào cùng vị trí fold nên đổi seed không đổi kết quả. Đã chọn fold test ngẫu nhiên theo seed. Seed 42 (mặc định) vẫn xếp nhóm 71 Hash vào test, nên kết quả dưới đây là trường hợp bất lợi; bảng dao động theo seed là bằng chứng chính.

**Dao động theo seed** (mô hình đầy đủ, 8 seed, `select_sens/grouped_seed_variance.csv`):
| | Chia theo Hash | Chia theo nhóm |
|---|---|---|
| macro-F1 5 lớp (trung bình ± độ lệch chuẩn) | 0,772 ± 0,044 | 0,784 ± 0,061 |
| macro-F1 3 lớp lớn | 0,976 ± 0,008 (0,970–0,996) | 0,956 ± 0,057 (0,819–0,988) |
| Recall DarkNexus | 0,977 ± 0,024 | 0,893 ± 0,231 (0,324–1,000) |

macro-F1 5 lớp không đổi có hệ thống khi chia theo nhóm. Trong 8 seed có 2 seed (42, 202) đặt nhóm 71 Hash vào test; seed 202 cho macro-F1 ba lớp lớn 0,819 và recall DarkNexus 0,324, kéo trung bình xuống. Sáu seed còn lại: ba lớp lớn 0,976–0,988, ngang chia theo Hash. Tức tác động của bản ghi trùng lên kết quả chung nhỏ; ngoại lệ là một nhóm đa nhãn Mirai/DarkNexus.

**Chạy cả pipeline với seed 42** (`offline_grouped/select/test.csv`): K\* chọn được là **30** (không phải 100), val 0,852 (bằng mô hình đầy đủ 0,852), tập top-K trùng 25% với tập chính (K khác nhau nên chỉ tham khảo), Nogueira 0,62.
| Mô hình (test, 2.788 Hash) | macro-F1 [CI] | 3 lớp lớn | MCC |
|---|---|---|---|
| Gọn K\*=30 (100 cây, sâu 4) | 0,691 [0,621–0,754] | 0,802 | 0,945 |
| Đầy đủ | 0,764 [0,679–0,845] | 0,941 | 0,971 |
| strace top-50 | 0,687 [0,603–0,761] | 0,801 | 0,947 |

Nguyên nhân (đã kiểm): mô hình gọn nhận đúng **0/49** DarkNexus của nhóm 71 Hash, mô hình đầy đủ nhận **49/49**; ngoài nhóm này hai mô hình đều recall 0,84 (25 mẫu). **Bỏ nhóm 71 Hash khỏi test (2.716 Hash): gọn 0,789, đầy đủ 0,778; ba lớp lớn 0,961 và 0,956, tức tương đương.** Nhóm này gần như là một mẫu độc lập (cùng một bản ghi 22 lời gọi), nhưng chiếm 49 trong 74 mẫu DarkNexus của test.

SHAP trong lần chạy này: top-10 vẫn có `mmap_max`, `set_tid_address_mean`, `mprotect_std`, `readlink_mean`, `pcap_Telnet_mean`, `sendto_mean`, `writev_max`; Jaccard top-20 SHAP~gain 0,38, SHAP~permutation 0,25 (chính: 0,29, 0,29).

Kết luận cho báo cáo:
1. Số liệu chính (chia theo Hash) **không bị bản ghi trùng thổi phồng** ở mức macro-F1 5 lớp.
2. Kết luận "mô hình gọn không kém đầy đủ" **phụ thuộc vào cách chia**: nó đúng khi test không chứa nhóm bản ghi ngắn đa nhãn mà mô hình gọn bỏ lỡ. Nên diễn đạt "tương đương trên chia theo Hash, và kém hơn khi test gồm một nhóm bản ghi ngắn mà chỉ mô hình đầy đủ nhận ra".
3. K\* và tập đặc trưng nhạy với cách chia (100 so với 30; Jaccard thấp), phù hợp với kết quả mục 8.2.


## 10. Phản biện của bản rà soát này và kiểm chứng (22/11)

> Cập nhật: một số kết luận ở mục 8-10 đã bị thay thế bởi mục 11 (kiểm chứng lần 2 và 3). Khi có mâu thuẫn, đọc mục 11.

Một người đọc đã phản biện bản rà soát (phần "đánh giá lệch" và các điểm a-i). Mỗi điểm được kiểm bằng mã hoặc số liệu mới (bước `validity`, `src/offline/exp_validity.py`, kết quả `outputs/results/offline/validity/`; chạy khoảng 11 phút). Kết luận từng điểm: **đúng** (bản rà soát sai và đã sửa), **một phần**, hoặc **không đúng** (kèm bằng chứng).

### 10.1 Phản biện về các điểm bản rà soát nêu
| Điểm phản biện | Kết luận | Bằng chứng / đã sửa |
|---|---|---|
| "Không rò rỉ test" chỉ đúng theo nghĩa hẹp | **Đúng** | Đã đổi lời văn mục 1; rò rỉ nội dung nằm ở mục 8-10 |
| Mục #2 (MI với cột hằng-có-NaN) bị thổi phồng | **Đúng** | Jaccard 0,98 khi sửa; hạ xuống "Thấp" trong bảng 2.1 |
| "K\*=100 bền" che số xấu hơn | **Đúng** | Chỉ con số K bền, nội dung tập thì không (Jaccard 0,68; chia nhóm cho K\*=30). Đã sửa mục 8.2 điểm 1 |
| #8, #9, #10, #13 và mục 2.3 là vệ sinh mã; ước tính tốc độ chưa đo | **Đúng** | Đã xóa #13 (không có bằng chứng); mục 2.3 gắn nhãn "vệ sinh mã, chưa đo từng phần" |
| Đối chiếu nguồn ngoài yếu | **Đúng** | 14 lượt tìm kiếm, không đọc toàn văn; "chưa tìm thấy" là vắng bằng chứng. Mục 5 nên đọc theo hướng đó |
| "Đã kiểm khớp" không chứng minh hợp lệ | **Đúng** | Đã đổi tên mục 3.5 |
| Lời giải thích "Mirai thường không có các lời gọi đó" chưa kiểm bằng Mirai dài hoặc từng kiến trúc | **Đúng một phần, đã kiểm** | Hướng SHAP lên Mirai (Spearman giá trị~SHAP), `shap_direction_subsets.csv`: `mmap_max` −0,93 (tất cả), −0,82 (ngắn), **−0,95 (dài ≥ 500)**, −0,89 đến −0,97 (từng kiến trúc), −0,68 (Mirai thật, dài). `mprotect_std`: −0,84, −0,63 (ngắn), −0,89 (dài). Tức hướng **không** chỉ do bản ghi ngắn. Nhưng `sigprocmask_max`: +0,12 ở bản ghi ngắn (−0,78 tổng); `pcap_Telnet_mean` đảo thành −0,62 trong các Hash Mirai dài; `writev_std` về 0,04. Đã sửa văn bản thay thế 4.5.1 (mục 3.1) và bỏ câu "nhất quán với bản ghi ngắn hơn" |

### 10.2 Các vấn đề nghiêm trọng hơn mà phản biện nêu

**a. Giữ cột hằng-có-NaN cho phép mô hình học kiến trúc: phần lớn không đúng.**
- Tỉ lệ Mirai theo kiến trúc: ARM 56,8%, MIPS 38,2%, MIPSEL 37,8%, x86 38,0% (đúng như phản biện nêu), tức có chênh lệch tiên nghiệm.
- Nhưng mô hình chỉ dùng 561 chỉ báo "thiếu" dự đoán họ ở mức không có thông tin: macro-F1 **0,004**, MCC **0,004**. Chỉ dùng one-hot kiến trúc cũng 0,004. Kiến trúc tự nó không dự báo được họ.
- Ablation đã làm: bỏ mọi cột chỉ có ở một số kiến trúc (`all:common`, 1.329 cột) cho macro-F1 **0,787** so với 0,795 (3 lớp lớn 0,974 so với 0,971): không mất chất lượng, cũng không được lợi. LOAO (Bảng 4.7 của báo cáo) cùng hướng: ARM 0,293 so với 0,312, x86 0,569 so với 0,565.
- Phần đúng của phản biện: báo cáo chưa ghi việc giữ cột này cùng ablation. Đã thêm câu vào bản docx.

**b. `*_mean` của syscall khởi động là nghịch đảo độ dài; ngưỡng 0,8 tùy ý: đúng phần ngưỡng.**
- Tương quan **trong từng kiến trúc** (`length_per_arch.csv`): **18/20** đặc trưng top SHAP có |ρ| ≥ 0,6 với số cửa sổ PCAP hoặc số lời gọi strace ở ít nhất một kiến trúc. Ví dụ `pcap_Telnet_mean` 0,85 với n_pcap (MIPS, x86), `set_tid_address_mean` −0,78, `mprotect_std` −0,75, `sigprocmask_max` 0,74 (ARM, với n_strace). Ngưỡng 0,8 gộp bỏ sót phần lớn; con số "10/100 |ρ| > 0,8" trong báo cáo đánh giá thấp mức phụ thuộc độ dài.
- Nhưng **ablation** (`length_ablation.csv`): bỏ 98 cột strace có |ρ| > 0,5 với độ dài ở ít nhất một kiến trúc cho macro-F1 **0,808** (so với 0,795) trên split chính, ARM 0,293 (so với 0,298), x86 0,568 (so với 0,574). Hiệu năng không phụ thuộc riêng vào các cột strace này. Hạn chế: chưa kiểm sar/pcap (chúng tương quan với n_pcap), và thông tin độ dài thừa ở nhiều cột nên bỏ một nhóm không loại được hiệu ứng.
- Bảng tiền tố: phát hiện sớm (Bảng 4.8) cho strace N = 1.000 gần cả lần chạy (malfam 0,684 so với 0,688), đúng như phản biện nói. Nhưng N = 1.000 chỉ cắt độ dài với bản ghi dài hơn 1.000 dòng, còn ARM (16-34 dòng) vẫn nguyên, nên không loại được hiệu ứng ở nơi mạnh nhất.

**c. std và max cũng phụ thuộc độ dài: đúng một phần.** Tỉ lệ cột strace có |ρ| > 0,5 với n_strace (`length_stat_type.csv`): gộp max 14,3%, mean 5,3%, std 5,3%; ARM 22,6%, 21,1%, 21,1%; MIPS 9,0%, 6,8%, 6,8%. Max phụ thuộc độ dài nhiều hơn mean ở số liệu gộp (đúng hướng phản biện), nhưng top-1 `mmap_max` có ρ với n_strace chỉ −0,02 (gộp, `length_flags.csv`), −0,14 đến −0,31 trong MIPS, MIPSEL, x86 (ARM +0,16): không phải đặc trưng độ dài.

**d. Ba thống kê cộng tuyến làm yếu SHAP; nên gộp theo syscall: đúng cơ chế, kết luận chính không đổi.** Gộp SHAP cân bằng của mean + std + max (`shap_by_syscall.csv`): top-3 vẫn là `mmap` (2,08), `set_tid_address` (1,40), `sigprocmask` (0,80). `writev` từ hạng 10 (theo cột) lên hạng 4 (0,385) vì SHAP bị chia cho `writev_std` và `writev_max`. Cần báo cáo cả hai cách khi diễn giải.

**e. Tiêu chí chọn K\* sai từ gốc: đúng một phần.** K\* theo từng tiêu chí trên cùng thứ hạng (`k_criteria.csv`, dung sai 0,01; log-loss 5%):

| Tiêu chí (trên val) | K tốt nhất | K\* theo dung sai |
|---|---|---|
| macro-F1 5 lớp (tiêu chí gốc) | 100 | 100 |
| macro-F1 3 lớp lớn | 1.558 | 100 |
| MCC | 1.558 | **10** |
| log-loss | 1.558 | **1.558** |
| macro-F1 malfam (chỉ mã độc) | 100 | **50** |
| macro-F1 malfam, 3 lớp lớn | 200 | 100 |

Ba trong sáu tiêu chí cho 100, ba tiêu chí còn lại cho 10, 50 và toàn bộ cột. Log-loss, MCC, macro-F1 lớp lớn đều tăng đơn điệu đến bộ đầy đủ: **không có bằng chứng "nén không mất" dưới khoảng 100 theo các thước đo ổn định hơn**. Đỉnh 0,803 (K=100) so với 0,766 (đầy đủ) của macro-F1 5 lớp nằm trong nhiễu (SE khoảng 0,04). Vậy K\* = 100 là khoảng bão hòa hợp lý, nhưng "mô hình gọn không mất chất lượng" nên diễn đạt "gần bằng" và ghi rõ phụ thuộc tiêu chí. Việc lấy trung bình hạng ba bộ xếp hạng chưa được biện minh: đường K có tỉa (`select_sens/k_curve_pruned.csv`) cho đồng thuận 0,803, shap 0,793, gain 0,778, mi 0,759 tại K=100, chênh dưới SE nên không phân biệt được.

**f. p ≫ n ở các lớp hiếm: đúng, nay có số liệu.** Jaccard top-10 SHAP theo họ giữa 6 bản sao bootstrap (`shap_per_class_stability.csv`): DarkNexus **0,23** (140 Hash train), Gafgyt **0,29** (thấp nhất 0,11; 38 Hash), Generic **0,18** (29 Hash), so với Benign 0,41 và Mirai 0,38. Ngay cả họ lớn chỉ 0,38-0,41. Danh sách top-10 theo họ (Hình 4.9) cần ghi rõ là không tái lập được cho họ hiếm. Đã thêm vào bản docx.

**g. Hồi quy logistic: tiền xử lý không công bằng: đúng về thiết kế, không ảnh hưởng kết quả.** `zoo.py` điền trung vị không kèm cột chỉ báo thiếu. Thử thêm `add_indicator=True` (`logreg_indicator.csv`): macro-F1 0,655 so với 0,652, ba lớp lớn 0,934 so với 0,935. Sai khác 0,003, nên cách điền không giải thích khoảng cách giữa hồi quy logistic và cây. Chưa thử tinh chỉnh siêu tham số của hồi quy logistic, nên chưa loại được yếu tố đó.

**h. LOAO cần chọn đặc trưng lại trong từng lần giữ lại: không đúng.** `exp_crossarch.py` không đọc `selected_features.json` và không có bước chọn đặc trưng nào; nó dùng các bộ cố định (`repo`, `all`, `all:common`, `strace:common`, `pcap`). Danh sách "cột chung" lấy từ lược đồ cột của từng kiến trúc (`feature_meta.json`), không dùng nhãn. Không có rò rỉ lựa chọn sang kiến trúc bị giữ lại.

**i. Chuẩn hóa tên syscall chưa kiểm hết: hai ví dụ đã được xử lý; có một chỗ sót thật.** `semantic_name` (`features.py:47-53`) bỏ `rt_`, hậu tố `_time64` và hậu tố `32`/`64`, nên `rt_sigprocmask` gộp vào `sigprocmask`, `stat64` vào `stat`; bảng `_ALIASES` còn gộp `mmap2`, `openat`, `_llseek`, `set_tls`, `fstatat` và các tên khác. Trong 133 tên, 92 có ở cả 4 kiến trúc, 41 không. Sót: `syscall_0x193` trên ARM (số 403, theo tôi là `clock_gettime64`, chưa xác minh bằng tài liệu ARM) không gộp vào `clock_gettime`; các cặp tương đương chức năng nhưng khác tên (`time`/`gettimeofday`/`clock_gettime`, `tgkill`/`tkill`, `vfork`/`fork`, `statx`/`stat`) cũng không gộp. Tác động ước tính nhỏ (khoảng 1 cột chắc chắn bị ảnh hưởng). Sửa cần dựng lại bảng đặc trưng (khoảng 12 phút) và đổi mọi số, nên chưa áp dụng vào bản chính; ghi vào danh sách việc nên làm.

### 10.3 Điều rút ra
- Về bản rà soát: 6/7 điểm phản biện đúng, 1 điểm đúng một phần (giải thích hướng SHAP). Về các vấn đề a-i: đúng ở b (phần ngưỡng), d (cơ chế), f, g (về thiết kế); đúng một phần ở c, e, i; không đúng ở a và h.
- Hai kết quả mới đáng đưa vào báo cáo: (1) độ dài phụ thuộc phổ biến trong từng kiến trúc (18/20 đặc trưng top) nhưng bỏ cột strace tương quan không đổi macro-F1; (2) K\* phụ thuộc tiêu chí, và không có thước đo ổn định nào cho thấy nén dưới khoảng 100 là không mất.
- Hạn chế còn lại của phép kiểm: ablation độ dài chỉ trên cột strace; chưa residualize toàn bộ đặc trưng theo độ dài; chưa thử hồi quy logistic có tinh chỉnh; chưa sửa bí danh syscall.


## 11. Kiểm chứng phản biện lần 2 và 3, và ảnh hưởng tới phần việc của người khác (22/11, cập nhật)

Mục này thay thế các kết luận cũ trong mục 8-10 ở những chỗ mâu thuẫn. Các phép thử mới nằm ở `outputs/results/offline/validity2/` và `validity3/` (mã `exp_validity2.py`, `exp_validity3.py`). Mọi kết luận dưới đây đã được chỉnh theo số đo.

### 11.1 Các kết luận trước đây phải sửa
| Kết luận cũ | Trạng thái | Số đo mới |
|---|---|---|
| "Phần lớn không đúng" (kiến trúc là lối tắt) | Hạ giọng thành "chưa phát hiện trong phép chia ngẫu nhiên" | Chỉ báo thiếu và one-hot kiến trúc cho điểm 0,004 (thấp hơn đoán lớp đa số): phép thử suy biến. Phép thử đúng là LOAO; `crossarch/loao.csv` đã có (ARM: all 0,312 [0,298; 0,324], all:common 0,293 [0,280; 0,307], strace:common 0,506 [0,485; 0,527], sar:common 0,145): bỏ cột thiếu không cải thiện, nguồn sụp đổ là SAR/PCAP |
| "Bỏ 98 cột strace không đổi F1 nên độ dài vô can" | **Sai**, đã sửa | Bỏ 574 cột ở mọi nguồn (SAR 359, strace 134, PCAP 81): split chính 0,795 → 0,713 [0,604; 0,795]; LOAO ARM 0,298 → 0,372 [0,346; 0,396]; LOAO x86 0,574 → 0,495 [0,421; 0,553] |
| "Top-1 mmap_max chỉ −0,02 với độ dài" | Chỉ đúng với n_strace gộp | Với n_pcap: −0,64 đến −0,66 ở MIPS, MIPSEL, x86 |
| "Hướng ngược là hiệu ứng bản ghi ngắn; Mirai thường không có các lời gọi này" | Thay bằng diễn giải chỉ báo có/không | mmap_max khác 0: Benign 100%, DarkNexus 100%, Generic 100%, Mirai 44%, Gafgyt 10%; set_tid_address_mean: Benign 100%, các họ khác 2-6%; pcap_Telnet_mean: Benign 0%, mã độc 85-97%. Hướng giữ nguyên ở bản ghi dài (mmap_max −0,95; mprotect_std −0,89). Giả thuyết liên kết động chưa kiểm chứng trực tiếp |
| "K* phụ thuộc tiêu chí (10 đến toàn bộ cột)" | Phần lớn là do dung sai tuyệt đối trên thước đo bão hòa | Dung sai bằng một sai số chuẩn của chính thước đo: cả 4 thước đo (macro-F1 5 lớp, 3 lớp lớn, MCC, log-loss) cho K* = 100. Nhưng phép so cặp: K = 10 (macro-F1 5 lớp) và K = 20 (3 lớp lớn) chưa phân biệt được với tốt nhất: độ phân giải thấp |
| "Log-loss kém 15% nên mất hiệu chuẩn" | Không được ủng hộ | Hiệu số K=100 so với đầy đủ: +0,0075, CI 95% [−0,0028; 0,0179] chứa 0. Trên test (2x2) log-loss của mô hình gọn 0,0315 tốt hơn mô hình đầy đủ 0,0517; Brier 0,0128 so với 0,0115; ECE Mirai 0,0076 so với 0,0058 (chênh dưới 0,002) |
| "Gọn nhỏ hơn 5,4 lần và nhanh hơn 3,5-5 lần nhờ chọn đặc trưng" | Chỉ đúng một phần | 2x2: kích thước do cấu hình (50 cây sâu 4: 394-446 KB so với 2.142-2.207 KB), độ trễ do số đặc trưng (p50 1,45-1,51 ms với 100 cột so với 4,45-4,57 ms với 1.558 cột). Tỉ lệ p50 và p99 cũng khác nhau (3,2 và 4,8 lần ở hai lần đo) |
| "Bất đồng giữa phương pháp không vượt nhiễu SHAP" | Phát biểu trước so lệch; đã đo đủ cặp (gain) | Jaccard top-20 giữa các bản sao: SHAP 0,331, gain 0,269; SHAP~gain cùng bản sao 0,319. Bất đồng không lớn hơn nhiễu của từng phương pháp; permutation chưa đo |
| "Hồi quy logistic không bị ảnh hưởng" | Chỉ đúng với chỉ báo thiếu | Công bằng hơn (log1p có dấu, chỉ báo thiếu, C chọn trên kiểm định = 0,01, hội tụ): 0,692 [0,630; 0,742], MCC 0,955; LightGBM 0,795 [0,678; 0,870], MCC 0,987: khoảng cách thu hẹp, khoảng tin cậy chồng nhau |
| "SAR/PCAP phân biệt các Hash đa nhãn" | Hạ giọng | Chỉ có 9 mẫu DarkNexus (8/9 và 9/9); độ chính xác 0,986-0,990 chỉ hơn tỉ lệ lớp Mirai (276/285 = 0,968) một chút; SAR/PCAP cũng mang dấu vết đợt thu |
| "Kiểm thử mở một lần, không thấy test bị dùng sai chỗ" | Thêm ngoại lệ | K* từng được sửa 200 → 100 sau khi xem kết quả test (đã có trong báo cáo, mục 4.11); đã ghi ở 3.5, 4.3, 4.12 |

### 11.2 Các điểm phản biện mới được xác nhận hoặc bác bỏ
- **Cụm 49 DarkNexus nhân bản chi phối SHAP DarkNexus:** bác bỏ với độ quan trọng của mmap_max (7,49 → 7,53 khi bỏ nhóm 71 Hash). Nhưng top-20 chỉ còn trùng 0,67 với bản đầy đủ: nhạy với thay đổi nhỏ của dữ liệu.
- **malfam không có lối tắt:** không đúng hẳn. Gafgyt có 3 Hash ở 04/2025 và 57 ở 06/2025, Generic 20 và 27, DarkNexus 67 và 152, Mirai 1.954, 5.400 và 14 (09/2025). Họ và đợt thu có thể lẫn nhau. Đã sửa câu trong bảng 3.3 và 4.11.3.
- **Pipeline chọn trên family, malfam mới là thước đo chính:** đã chạy trên malfam. K* = 50 (dung sai) hoặc 30 (1 sai số chuẩn), F1 kiểm định tốt nhất 0,795 ở K=100 (SE 0,059), Jaccard top-100 với tập family 0,30; top-100 của malfam có SAR 48, strace 43, PCAP 9, nên tập chọn vẫn nghiêng về SAR/PCAP (family K*=100: strace 40, SAR 38, PCAP 22).
- **T1 chỉ nhấn mạnh hai lớp lớn không đổi:** đúng; ở T1 hai lớp lớn giảm từ 0,96 xuống 0,81 (0,90 nếu chỉ dùng strace). Đã sửa câu.
- **Lỗi số:** mprotect_std theo kiến trúc là −0,69 đến −0,88 (mmap_max mới là −0,89 đến −0,97); log-loss không đơn điệu (K=20: 0,078, K=30: 0,084); mô hình đầy đủ 1.558 là số cột sau lọc, trong tổng 2.016; 687 cột không chung = 561 cột có NaN + 126 cột không NaN (123 cột strace của các syscall chỉ có ở một số kiến trúc điền 0, và 3 cột SAR).
- **Hạng permutation 1.993-2.007 là giá trị hòa:** đúng; bảng đã thay bằng permutation importance.
- **Bootstrap SHAP chạy trên dữ liệu có 23% Hash trùng:** đúng; đã ghi vào mục 4.5.2 và 4.5.5.
- **Hình thức:** đã chuyển rà soát nội bộ sang Phụ lục F của file trích; bỏ ngôi thứ nhất; sửa `np.int64` và "shap 0.54.1"; bỏ mã arXiv 2405.20200 (trang tóm tắt không nói về Jaccard hay phụ thuộc k); các mã còn lại đã mở trang tóm tắt, ghi rõ chưa đọc toàn văn.

### 11.3 Ảnh hưởng tới phần việc của Tâm (realtime) và Quang (sandbox)
Đã kiểm bằng git và chạy test:
- **Mã tôi đã sửa:** `config.py` (chỉ thêm biến môi trường `IOT_OFFLINE_SPLIT`, mặc định không đổi), `splits.py` (chỉ thêm hàm và import), `zoo.py` (LightGBM deterministic), `metrics.py` (bootstrap vector hóa), `exp_explain.py`, `run_offline.py`; thêm các file `exp_select_sens.py`, `exp_temporal.py`, `exp_normlen.py`, `exp_shapstab.py`, `exp_validity.py`, `exp_validity2.py`, `exp_validity3.py`.
- **Không sửa:** `src/realtime/`, `features.py`, `data.py`, `exp_stream.py`, `exp_persist.py`, `exp_shortcut.py`, `exp_shift.py` (git diff trống). Code của Tâm dùng `offline.data`, `offline.splits`, `offline.features` (chỉ gọi hàm có sẵn).
- **Mô hình của Tâm:** cờ `deterministic` không đổi xác suất dự đoán của các mô hình tương ứng với cấu hình luồng (mirai, malfam; 150 cây tốc độ 0,2 và 300 cây): chênh tối đa 0,0. Bundle `bo100_nosar` đã lưu không bị huấn luyện lại.
- **Đầu ra Tâm/Quang đọc:** các thư mục `shortcut`, `stream`, `shift`, `persist`, `cv`, `sandbox`, `outputs/models` không thay đổi. `select/selected_features.json` (exp_robust đọc) giống hệt bản trong HEAD (cùng K\*, cùng danh sách, cùng cấu hình gọn).
- **Test:** 31 test của offline và 7 test của realtime đều đạt (38/38).
- **Pipeline mặc định:** các bước phân tích bổ sung không nằm trong lần chạy mặc định (`DEFAULT_STEPS`), nên `python src/run_offline.py` không chạy thêm gì so với trước.
- **Cần lưu ý khi commit:** 25 file `outputs/` chỉ đổi do chạy lại (chủ yếu nhiễu thời gian đo, vài giá trị đường K), cộng các thư mục kết quả mới. Nên commit `src/` và `docs/` riêng, và không đẩy số độ trễ mới đè số cũ trong báo cáo.

Điểm các kết quả mới chạm tới phần việc của họ (chưa kiểm chứng trên bundle của họ; cần thảo luận):
- **Đặc trưng thời gian thực dùng bảng tiền tố của `offline.features`:** nếu sửa bí danh syscall, chuẩn hóa độ dài hoặc bỏ cột thì bảng đặc trưng và mọi bundle phải dựng lại, luồng sống phải tái tạo đúng đặc trưng. Vì vậy không áp dụng đề xuất nào trong số đó vào bản chính; cần thống nhất với Tâm trước.
- **Luật không sar (D18/D20) và bundle `bo100_nosar` (bỏ 100 syscall đầu, có pcap):** kết quả chia theo thời gian (thêm SAR/PCAP làm xấu hơn) và LOAO ARM (SAR/PCAP là nguồn sụp đổ) nhất quán với việc bỏ sar. Nhưng bundle vẫn dùng pcap, mà `pcap_Telnet_mean` tương quan 0,85 với n_pcap và Benign có 0% giá trị khác 0; liệu điều này góp phần vào báo nhầm lành tính ở sandbox (10/40) là một giả thuyết chưa kiểm chứng.
- **Câu hỏi mở của Tâm trong `docs/journal/tam.md`** ("`set_tid_address_mean` có phải chỉ phản ánh độ dài bản ghi không?") có thêm số liệu: ρ(1/n_strace) = 0,61 khi có mặt, và đặc trưng này khác 0 ở 100% lành tính nhưng 2-6% các họ khác, tức nó cũng là chỉ báo liên kết động.
- **Quang (sandbox):** phần của Quang là bản xuất dữ liệu sandbox, tài liệu và chạy sống; không phụ thuộc vào các file tôi sửa. Các phát hiện về lối tắt môi trường (SAR/PCAP mang dấu vết đợt thu) liên quan tới điều kiện review D19 của Quang (báo cáo số sandbox theo phiên), chưa kiểm tra.
- **Không sửa file chung:** tôi chỉ sửa `docs/worklog/thuyen.md` (của mình) và `docs/` mới. `DECISIONS.md`, journal và worklog của Tâm và Quang không bị đụng. Nếu cần ghi quyết định mới (VD thống nhất cách diễn giải top-10 SHAP), cần thảo luận với họ.

### 11.4 Còn tồn tại
Chưa chạy: chuẩn hóa theo tiền tố cố định N cho toàn bộ 2.016 cột; chia train/val/test theo nhóm cho cả pipeline; kiểm định chéo lồng để chọn K; đo nhiễu của permutation importance; LOAO cho bộ K\* (cần chọn lại K\* trong từng lần giữ lại để không rò rỉ); kiểm chứng giả thuyết liên kết động trực tiếp trên tệp ELF; đọc toàn văn các nguồn ngoài. Các phép thử mới đều chỉ có một lần chạy và khoảng tin cậy bootstrap trên tập kiểm thử nhỏ; chênh lệch nhỏ hơn khoảng tin cậy chỉ nên đọc là chưa phát hiện được khác biệt.

## 12. Kiểm chứng phản biện lần 4 và 5

Phép thử mới: `src/offline/exp_validity4.py` (`--steps validity4`, kết quả ở `outputs/results/offline/validity4/`), và giao thức T3/R3 trong `exp_temporal.py`. Mỗi luận điểm được kiểm bằng số liệu trước khi đưa vào báo cáo; luận điểm đúng thì sửa, luận điểm đúng một phần thì ghi rõ phần sai.

### 12.1 Phản biện lần 4 (chỉnh sửa bản trích)

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| T1 lẫn kiến trúc với thời gian | Đúng | Tháng 04/2025 chỉ có ARM (2.044 Hash, khớp số Hash train của T1). Thêm T3 (chỉ ARM, 04 sang 06) và R3: 0,735 [0,498; 0,860] so với 0,815 [0,471; 0,895]; khoảng tin cậy chồng nhau, nên chưa thấy tác động thời gian lớn hơn nhiễu. Câu "thêm SAR/PCAP làm xấu hơn khi đổi thời điểm" bị bỏ vì ở T3 cả ba nguồn và strace đều 0,71-0,74 |
| Hai bộ số LOAO cho cùng một nhãn | Đúng | Bảng LOAO dùng LightGBM nhanh (150 cây, lr 0,2: ARM ba nguồn 0,312), bảng bỏ cột dùng mặc định (0,298). Đã ghi cấu hình ở cả hai bảng và chỉ so trong cùng cấu hình; PL.7 không còn trong bản trích |
| Con số FPR của LOAO ARM | Đúng, nhưng mẫu số là 1.945, không phải 1.925 | 1.911/1.945 = 98,3% (ba nguồn), 99,4% (cột chung), 0 (strace chung); đã thêm cột vào bảng LOAO |
| "Vừa mang thông tin vừa mang lối tắt" là suy diễn | Đúng | Đổi thành "độ dài không vô can"; phép thử không tách được hai vai trò |
| Bảng 4.4 so với baseline yếu | Đúng | Thêm dòng "đầy đủ, 50 cây, sâu 4" vào Bảng 4.4: 0,822 [0,727; 0,888], log-loss 0,0302 |
| 4.3.6 chưa rút bài học | Đúng | Thêm: malfam chỉ strace 0,789 so với ba nguồn 0,661 ở R2, trong khi top-100 chọn trên malfam có 48 SAR; K* chưa từng chạy LOAO |
| 4.8.1 lỗi thời; mục kết luận trống; "mở một lần" ở 4.8.2 | Đúng | 4.8.1 nói "chưa tổng hợp", trong khi `shift/summary.json` có 90,2% (367 lượt lành tính), 100% mã độc (22 lượt), độ chính xác họ 0,73-0,74. Thuộc phần của Tâm và Quang nên chưa sửa; cần báo họ |
| Tham chiếu "bảng M13" trong 4.5.1 của báo cáo chính | Đúng | Đã đổi thành đường dẫn tới `presence_top10.csv` |

### 12.2 Phản biện lần 5 (dữ liệu)

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| Độ dài là số lời gọi trong cửa sổ cố định, phụ thuộc kết thúc sớm | Đúng | Xem 12.3 |
| Bằng chứng "Incomplete output" cho thấy bản ghi bị cắt | Sai một phần | Đó là 23 tên cột bị cắt; cột này khác 0 ở dưới 2,5% số Hash của mọi nhóm (cao nhất DarkNexus MIPS 2,4%). Con số 57/214 dòng thuộc đợt sandbox, không phải dữ liệu CIC |
| Mirai ARM 545 Hash cùng 4 dòng là chương trình chết ngay | Đúng một phần | Cả 545 Hash cùng bản ghi execve, getpid, writev, exit_group: thoát bình thường, không bị cắt; "không chạy đúng" là khả năng cao nhưng chưa khẳng định được vì không có mã thoát |
| Nhóm cột SAR môi trường là đồng hồ môi trường | Đúng, mạnh | Bỏ 129 cột (đĩa, cổng nối tiếp, filesystems, bảng trang, file_nr): LOAO ARM từ 0,298 lên 0,547 [0,533; 0,559], Benign bị báo nhầm từ 99,2% xuống 0%; split chính 0,795 thành 0,797; x86 0,574 thành 0,569. Phản biện một phần: chỉ 11/129 cột trong K*; 22% số cột tương quan |ρ| ≥ 0,5 với n_strace (trung vị 0,36), không phải toàn bộ |
| Cửa sổ trượt 20 lời gọi làm các cột mean mã hóa độ dài | Đúng, chứng minh được | 100% Hash có cửa sổ đầu thiếu lời gọi; tổng 133 cột `strace_sem_*_mean` bằng đúng (n(n+1)/2 nếu n ≤ 20, 210 + 20(n − 20) nếu n > 20)/n: Spearman 1,000, 100% Hash lệch dưới 0,5. Bỏ cột `n_strace` không loại được độ dài |
| Gộp theo Hash bỏ mất cấu trúc pha | Hợp lý, chưa kiểm | Đưa vào hướng làm tiếp (số lời gọi khác nhau, entropy, thời điểm socket) |
| Generic là nhãn phần dư của phần mềm diệt vi-rút | Chưa kiểm chứng nguồn | Báo cáo đã có macro-F1 ba lớp lớn (không Gafgyt, Generic); ghi vào hạn chế |
| So với Zhang chưa cùng điều kiện | Đúng về mặt rủi ro, báo cáo chính chưa sai | `exp_crossarch.py` đã ghi "chỉ đối chiếu định tính"; báo cáo chính chỉ trích dẫn Zhang ở bảng tài liệu liên quan, không kết luận "kém hơn". Hình LOAO vẽ sao tham chiếu Zhang cạnh số của nhóm: nên ghi chú thang đo khác nếu dùng hình |
| Lớp Benign không đại diện (mô hình ngôn ngữ sinh, không có daemon) | Đúng, có thêm số liệu | 94-99% Hash lành tính kết thúc bằng exit trong thời gian quan sát, so với 6-25% Mirai và 0-1% DarkNexus; "kết thúc đúng hạn" gần như tách hai lớp |

### 12.3 Kết quả chính của validity4

- Mean cột bằng hàm của độ dài (12.2): bản ghi ARM lành tính có trung vị 16 dòng; 1.662/1.945 Hash lành tính ARM cùng một bản ghi.
- Chia tập test theo trạng thái chạy không dùng được để đánh giá "tập chạy được", vì nhóm có exit chỉ 9,5% Mirai còn nhóm không có exit 90,6% Mirai.
- Ảnh hưởng tới Tâm: bundle `bo100_nosar` không dùng SAR nên kết quả SAR môi trường không đổi bundle này; pcap vẫn trong bundle và là nguồn thứ hai gây sụp đổ ở ARM (`pcap` ARM FPR 86%), chưa kiểm trên bundle của Tâm.

### 12.4 Chưa làm
Chọn lại K* và tính lại SHAP sau khi bỏ nhóm SAR môi trường; đặc trưng bất biến độ dài và có thứ tự; xác định bản ghi chạy hỏng bằng mã thoát (dữ liệu không có).

## 13. Khắc phục các điểm phản biện đúng

| Điểm đúng | Việc đã làm | Kết quả |
|---|---|---|
| SAR môi trường chưa loại trước khi chọn K* và SHAP | `IOT_OFFLINE_FEATURES=noenv` (config.py, data.py), chạy `select explain`, kết quả ở `offline_noenv/` | K* đổi 100 sang 200, Jaccard tập chọn 0,40, 103/200 cột SAR (tập cũ 38/100); mô hình gọn 0,792, đầy đủ 0,797; top-20 SHAP trùng 0,60, ba đặc trưng đầu không đổi. Kết luận: K* và danh sách đặc trưng không ổn định; diễn giải SHAP không phụ thuộc nhóm môi trường |
| Đặc trưng có thứ tự, bất biến độ dài chưa thử | `exp_ordfeat.py` (`--steps ordfeat`) | Không bất biến thật (vị trí socket |ρ| 0,74-0,85 với độ dài); không cải thiện split chính (0,769 sang 0,772) và LOAO ARM (0,491 sang 0,490); LOAO x86 0,728 sang 0,778 nhưng khoảng tin cậy chồng nhau. Phản biện đề xuất này không được chứng minh |
| Generic làm nhiễu macro-F1 | Thêm cột macro-F1 không Generic | split chính 0,795 sang 0,894; LOAO ARM 0,298 sang 0,372; thứ tự các bộ đặc trưng đảo ngược khi bỏ Generic (xem mục 14) |
| Báo cáo chính: 4.8.1, 4.8.2, Kết luận | Sửa trong bản sửa (`ban_sua_2026-11-22.docx`): số liệu sandbox 90,2% / 367 lượt và 100% / 22 lượt; ngoại lệ "mở một lần"; viết bản nháp Kết luận | Cần Tâm và Quang xem lại 4.8 và Kết luận trước khi dùng |
| Tham chiếu "bảng M13" | Đã thay | Xem mục 12 |

Chưa làm: xác định bản ghi chạy hỏng bằng mã thoát (dữ liệu không có); chuẩn hóa đặc trưng có thứ tự theo tiền tố cố định N; ghi chú thang đo khác ở hình LOAO có sao tham chiếu Zhang (cần chạy lại `crossarch`).

## 14. Kiểm chứng phản biện lần 6 (sau khi khắc phục)

Phép thử mới: `exp_loaosets.py` (`--steps loaosets`), `exp_ordfeat.py` làm lại (toàn bản ghi và tiền tố 100, ba cách tính điểm có CI).

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| "Thứ tự các bộ đặc trưng không đổi khi bỏ Generic" sai | Đúng, câu ở mục 13 sai và đã sửa | split chính, bộ ba nguồn / strace dùng chung: 5 lớp 0,795 / 0,769; 4 lớp 0,894 / 0,926; 3 lớp lớn 0,971 / 0,970; mọi chênh lệch nằm trong CI. Kết luận đúng: SAR/PCAP không chứng minh được đóng góp ngoài Generic |
| Bỏ riêng Generic là tùy ý | Đúng | Báo cả 5 lớp, 4 lớp, 3 lớp lớn kèm CI (cột trong `ordfeat/eval.csv`) |
| K*=200 chưa dùng làm bộ chính | Đúng | LOAO với cột cố định (lạc quan): ARM K*=100 0,276 (89,2% lành tính báo nhầm), K*=200 0,491 (0%); MIPS, MIPSEL, x86 tương đương. 103/200 cột SAR; cấu hình gọn đổi sang 50 cây sâu 8 (867 KB); chưa chạy sandbox |
| Top-3 SHAP là lối tắt thứ hai độc lập SAR | Phù hợp số liệu, chưa kiểm trực tiếp trên ELF | top-3 không đổi khi bỏ nhóm môi trường (top-20 trùng 0,60) |
| ordfeat không nhân quả, suy biến với bản ghi ngắn | Đúng | Làm lại trên 100 lời gọi đầu: strace tiền tố 100 0,696 thành 0,702 (+ thứ tự), ARM 0,145 thành 0,158, x86 0,624 thành 0,626: không cải thiện. Đáng chú ý: bộ tiền tố 100 sụp đổ ở ARM (0,145) |
| 8 đặc trưng x86 0,633 > đầy đủ 0,574 | Đúng, CI chồng nhau | Ghi như gợi ý |
| Kết luận trộn 0,298 / 98% / 99,2% | Đúng | Đã tách cấu hình mặc định (0,298; 99,2%) và nhanh (0,312; 98,3%) |
| Câu sandbox "phù hợp" | Đúng, đã hạ; sau đó phát hiện thêm kết quả có sẵn | `nonet`, `robust`, `engineered`, `lowshift` (bỏ cột mạng hoặc chọn cột ít lệch) không giảm báo động (92,9-95,1%), nhưng thí nghiệm bỏ lối tắt của Tâm và Quang (`exp_shortcut`) đã bỏ SAR: 90,2% sang 72,8%, và thêm bỏ 119 lời gọi đầu: 59,9%. Mục 20 |
| 22% cột môi trường tương quan độ dài nên cơ chế chưa đủ | Đúng, kiểm KS | KS trung vị 0,73 (môi trường) so với 0,00 (còn lại). Nhưng bỏ riêng filesystems (KS 1,00), memory, kernel, serial không cải thiện ARM; chỉ bỏ nhóm đĩa (39 cột, KS 0,68) đưa ARM 0,298 lên 0,543 và báo nhầm về 0. Mức lệch miền không dự đoán được nhóm gây hại |
| Chưa chạy sandbox cho K*=200 | Đúng, chưa làm | Cần chạy lại pipeline sandbox của Quang với bộ này |

Lưu ý: phản biện nói trùng 85/100; đúng là Jaccard 0,395 giữa tập 100 và tập 200 (không phải 85/100 phần tử trùng).

## 15. Kiểm chứng phản biện lần 7

Phép thử mới: `exp_loaosets2.py` (`--steps loaosets2`).

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| "129 cột môi trường" quá rộng, chỉ 39 cột đĩa có tác dụng | Đúng | Giữ lại ARM: chỉ bỏ đĩa 0,298 sang 0,543 (báo nhầm 99,2% sang 0%); bỏ 90 cột môi trường còn lại 0,299 (98,5%); bỏ cả 129 cột 0,547 |
| Thí nghiệm bỏ từng nhóm (loaosets) không sạch | Đúng | Đã làm lại chỉ bỏ cột khớp mẫu tên; thay bảng cũ |
| "SAR và PCAP là nguồn gây sụp đổ" | Đúng, đã sửa | Nhóm đĩa SAR là phần quyết định; PCAP chưa tách (PCAP riêng báo nhầm 86% ARM, kết hợp strace thì không) |
| KS gộp (0,73 so với 0,00) pha loãng | Đúng | Báo theo từng nhóm: io, kernel, memory, paging, process, queue đều 0,47-0,61, ngang đĩa 0,68; mức lệch miền không dự đoán nhóm gây hại |
| Cơ chế nhóm đĩa chưa giải thích | Đã giải thích | `sar_disk_0_avgqu_sz_mean`: 80% gain nhóm đĩa, 23% tổng gain; ở MIPS/MIPSEL/x86 Benign 0,017-0,019 so với Mirai 0,004 (tách bằng ngưỡng), ở ARM luôn bằng 0 cho cả hai nhãn; huấn luyện chỉ 39 cột đĩa, giữ lại ARM: 0,148, báo nhầm 99,1% |
| Giả thuyết độ đầy cửa sổ gây sụp đổ ở tiền tố 100 | Bác bỏ | ARM giữ lại: N=5 0,296; N=10 0,365; N=20 0,267; N≥50 0,145-0,156; 100% lành tính báo nhầm ở mọi N kể cả N ≤ 16. x86 tăng theo N (0,36 sang 0,62). Nguyên nhân là nội dung chuỗi lời gọi của lành tính ARM |
| 4.12 docx chính mâu thuẫn Kết luận | Đúng | Đã sửa tóm tắt chương 4 |
| LOAO chọn lại K* trong từng lần giữ lại | Đã làm bản đơn giản (top-K theo gain trên train, K cố định) | ARM 0,291 (K=100), 0,274 (K=200), báo nhầm 99,5%: sụp đổ vẫn còn; 0,491 của bộ noenv đến từ việc loại nhóm theo kiến thức hệ thống, không từ cách chọn. Chưa chạy toàn bộ quy trình 6 bước |
| K*=200 trên sandbox | Chưa làm | Cần pipeline sandbox của Quang |
| `dataset_guide.md`, `survey_datasets.md` chưa commit | Chưa | Hai file có sẵn trong working tree từ đầu phiên, chưa rõ do ai tạo; chờ xác nhận |

## 16. Kiểm chứng phản biện lần 8

Phép thử mới: `exp_diskproxy.py` (`--steps diskproxy`).

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| Cơ chế đĩa có bằng chứng nhưng chưa phải nguyên nhân gốc | Đúng | Thêm: huấn luyện chỉ 39 cột đĩa trên split chính đạt 0,468 (báo nhầm 3%), tức tín hiệu nhãn mạnh trong cùng phân phối |
| Giả thuyết: cột đĩa là đại diện vòng đời/độ dài chương trình | Không được ủng hộ | AUC lành tính so với Mirai của riêng `sar_disk_0_avgqu_sz_mean` là 1,000 / 1,000 / 0,998 trong ba khoảng n_strace (1-34, 35-1000, trên 1000), kiến trúc không phải ARM; Spearman với n_strace chỉ từ −0,36 đến −0,16. Phù hợp hơn với hiệu ứng đợt thu (chưa kiểm chứng trực tiếp) |
| Docstring `exp_loaosets2.py` nêu giả thuyết bị chính kết quả bác | Đúng | Đã sửa docstring |
| So 5 lời gọi đầu theo kiến trúc x nhãn | Đã làm | Lành tính ARM: execve, set_thread_area, set_tid_address, open; lành tính MIPS/MIPSEL/x86: cùng ba lời gọi đầu nhưng brk thay cho open. Mirai ARM: execve, brk 0,59, cacheflush, mmap. Khác biệt nhỏ ở bước nạp chương trình đủ để cây đẩy lành tính ARM sang phía mã độc (chưa kiểm trên ELF) |
| K*=200 một phần là hậu kiến | Đúng | Đã nêu trong 4.11.6 và Kết luận: quyết định bỏ nhóm môi trường đưa ra sau khi thấy ARM sụp đổ; chọn lại trong từng lần giữ lại vẫn sụp đổ (0,291; 0,274); không có tiêu chí không dùng nhãn tách riêng nhóm đĩa (KS 0,68) |
| Chọn lại không miễn phí (x86 K=100 0,523 thấp hơn 0,574) | Đúng | `reselect_loao.csv`: 0,523 [0,491; 0,547]; MIPS, MIPSEL không bị ảnh hưởng. Đã ghi |
| "38 test đạt" chưa kiểm được | Đã kiểm lại | 31 test trong `test_offline.py` + 7 trong `src/realtime`: 38 passed (pytest chạy trong WSL) |
| "Còn 1 file chưa commit" | Sai số lượng | Còn hai file: `docs/dataset_guide.md`, `docs/survey_datasets.md`. Ngoài ra `src/debug_model_input.py` đã bị đưa nhầm vào commit `bf626be` bởi `git add src`; đã gỡ khỏi chỉ mục ở commit sau (file vẫn nằm trong thư mục làm việc) |
| Docx chưa mở bằng Word | Đã kiểm | Mở bằng Word (COM) và xuất PDF được: bản trích 50 trang, 48 bảng, 9 hình; bản sửa 82 trang, 29 bảng, 25 hình (khớp bản gốc 29 bảng, 25 hình). Phát hiện 27 bảng rộng hơn lề 16 cm (đến 17,2 cm), đã co lại cho vừa lề |

## 17. Ảnh hưởng tới model của Tâm và pipeline của Quang

**Không cần sửa mã.** `src/realtime/` (replay, exp_sandbox_live, stream_features) chỉ import `offline.data`, `offline.splits`, `offline.features` và đọc `offline/stream/`, `offline/shortcut/`; mặc định các hàm này không đổi (`noenv` và `grouped` chỉ bật bằng biến môi trường). `exp_robust.py` đọc `select/selected_features.json`: danh sách K*=100 không đổi. `exp_shift`, `exp_stream`, `exp_persist` dùng `zoo.build("lgbm")`, nay có `deterministic=True, force_row_wise=True`: xác suất của hai cấu hình đã kiểm (150 và 300 cây) không đổi; chưa kiểm mọi cấu hình.

**Điều hai bạn cần biết (kết quả mới):**
- Giữ lại ARM: bộ K*=100 sụp đổ (0,276; 89,2% lành tính báo nhầm). Nguyên nhân chính: cột `sar_disk_0_avgqu_sz_mean` luôn 0 ở ARM, tách lành tính khỏi Mirai ở ba kiến trúc còn lại.
- Bundle `bo100_nosar` không dùng SAR nên không dính cột này; PCAP vẫn có và vai trò chưa tách (PCAP riêng báo nhầm 86% lành tính ARM).
- strace tiền tố N (đầu vào phát hiện sớm) sụp đổ ở ARM với mọi N (100% lành tính báo nhầm); các mục phát hiện sớm và thời gian thực hiện đo trên tập có đủ bốn kiến trúc nên không thấy.
- Sandbox (exp_shortcut, Tâm và Quang; mô hình Mirai/Benign; 367 lượt lành tính): báo động ít nhất một lần 90,2% (main), 72,8% khi bỏ SAR (`activity`, `main_nosar`), 73,3% khi bỏ thêm nhóm đĩa, 59,9% khi bỏ SAR và 119 lời gọi đầu (`bo100_nosar`; mã độc 90,9%); strace riêng 63,2% còn 29,7%, pcap riêng giữ 67,3%. Bỏ SAR giảm báo động nhưng chưa đủ; các bộ `nonet`, `robust`, `engineered`, `lowshift` của `exp_shift` (bỏ cột mạng, chọn cột ít lệch) không giảm (92,9-95,1%).
- Cột `disk[0].avgqu-sz` trong dữ liệu sandbox (trung bình theo cửa sổ của từng lượt): lành tính 0,0011 (ARM), 0,0037 (MIPS), 0,0063 (MIPSEL), 0,0084 (x86); mã độc 0,0001, 0,0021, 0,0019, 0,0021. Trong CIC, lành tính ở ba kiến trúc không phải ARM là 0,017-0,019 và Mirai 0,004. Giá trị sandbox của lành tính thấp hơn CIC 2-5 lần, cùng hướng với báo nhầm nhưng chưa đủ để kết luận; ARM sandbox gần như luôn 0 (98,7% cửa sổ) giống ARM của CIC.

**Cần làm cùng hai bạn:** xem lại mục 4.8.1, 4.8.2 và Kết luận nháp trong bản sửa của báo cáo chính; chạy bộ K*=200 (noenv) và bộ bỏ cột đĩa trên pipeline sandbox; quyết định có dựng lại bundle hay không (không bắt buộc, chưa có bằng chứng bundle hiện tại sai).

## 18. Khắc phục các hạn chế ở phần phân tích đặc trưng

Mã mới: `exp_archinv.py`, `exp_archinv_eval.py`, `exp_remedy.py`; chế độ `IOT_OFFLINE_FEATURES=archinv` (config.py, data.py) ghi vào `offline_archinv/`. Chạy: `--steps archinv`, rồi `IOT_OFFLINE_FEATURES=archinv ... --steps select explain`, rồi `--steps archinv_eval`.

| Hạn chế | Cách khắc phục | Kết quả | Còn lại |
|---|---|---|---|
| K*=100 sụp đổ khi giữ lại ARM (0,276; 89,2% báo nhầm) | Lọc cột lệch phân phối giữa các kiến trúc (KS một-so-với-còn-lại ≥ 0,8, không nhãn): bỏ 758/2.016 cột, toàn bộ là SAR (96/129 cột môi trường) | ARM 0,298 sang 0,510, báo nhầm 99,2% sang 0%; MIPS 0,757/0,748, MIPSEL 0,748/0,750, x86 0,574/0,571; split chính 0,795 sang 0,779 (CI chồng nhau). Chọn lại K*: vẫn 100, 30 SAR/100, Jaccard 0,59 với tập cũ; LOAO bộ mới ARM 0,490 (0% báo nhầm), x86 0,650; chọn lại trong từng lần giữ lại trên cột đã lọc: ARM 0,511 / 0,474 | Ngưỡng 0,8 chọn trong {0,95; 0,8; 0,6} sau khi thấy 0,8 và 0,6 hiệu quả (0,95 không: 0,284): có yếu tố hậu kiến. Bộ lọc cần dữ liệu không nhãn của kiến trúc đích (thiết lập chuyển đổi). Cấu hình gọn đổi sang 50 cây sâu 8 (859 KB) |
| PCAP chưa tách | Bộ K* bỏ SAR: strace + pcap, chỉ strace, chỉ pcap | ARM: 0,536 (0% báo nhầm), 0,328 (93,0%), 0,250 (80,6%); x86: 0,679, 0,669, 0,485 | Cột cố định của K* (lạc quan); chưa kiểm trên bundle của Tâm |
| strace tiền tố sụp đổ ở ARM (0,145) | Học thêm 0,5-2% mẫu có nhãn của ARM | 0,527 / 0,581 / 0,591 (báo nhầm 0,3-0,5%); toàn bản ghi 0,296 sang 0,572 | Cần ít nhãn của kiến trúc mới |
| Sandbox báo nhầm 90,2% | Đã có kết quả của Tâm và Quang (mục 20) | Bỏ SAR còn 72,8%, bỏ thêm 119 lời gọi đầu còn 59,9%; strace riêng 63,2% còn 29,7%, pcap riêng 67,3% | Bộ C và bộ lọc archinv chưa chấm riêng trên sandbox; pcap còn báo động nhiều |

Tóm lại ba trong bốn hạn chế được khắc phục một phần bằng thực nghiệm; sandbox chưa. Quyết định cần nhóm thống nhất: có đưa bộ lọc `archinv` thành bước mặc định của quy trình chọn đặc trưng hay không (hiện là chế độ tùy chọn, bộ chính vẫn là K*=100 cũ).

## 19. Bộ đặc trưng khuyến nghị

`exp_chooseset.py` (`--steps chooseset`), kết quả ở `outputs/results/offline/final_features/` (`comparison.csv`, `final_features.json`). Quy tắc đặt trước: loại bộ có macro-F1 split chính thấp hơn bộ tốt nhất quá 0,05; chọn bộ có macro-F1 LOAO xấu nhất cao nhất; chênh dưới 0,02 thì ưu tiên bộ không cần dữ liệu không nhãn, rồi ít cột hơn.

| Bộ | Số cột | Split chính | LOAO ARM | MIPS | MIPSEL | x86 | Xấu nhất |
|---|---|---|---|---|---|---|---|
| A: K* gốc | 100 | 0,824 | 0,276 | 0,748 | 0,754 | 0,573 | 0,276 |
| B: K* trên cột lọc archinv | 100 | 0,758 | 0,490 | 0,754 | 0,742 | 0,650 | 0,490 |
| **C: K* gốc bỏ SAR (được chọn)** | 62 | 0,783 | 0,536 | 0,747 | 0,742 | 0,679 | 0,536 |
| D: top-100 gain strace + pcap, chọn lại từng lần | 100 | 0,758 | 0,509 | 0,738 | 0,753 | 0,680 | 0,509 |
| E: B bỏ SAR | 70 | 0,790 | 0,528 | 0,737 | 0,738 | 0,685 | 0,528 |
| F: strace dùng chung (tham chiếu) | 276 | 0,769 | 0,491 | 0,755 | 0,770 | 0,728 | 0,491 |

Ràng buộc split chính loại B và D (0,758 < 0,774, nhưng trong CI của A). Còn A, C, E; C có LOAO xấu nhất cao nhất; E kém dưới 0,02 nhưng cần dữ liệu không nhãn nên C thắng. C = 40 strace + 22 pcap, không SAR.

Điều kiện kèm theo: bỏ SAR được quyết định sau khi thấy ARM sụp đổ (nhưng nhất quán với chia theo thời gian, nhóm cột môi trường và bundle không SAR); cột cố định lạc quan (D, chọn lại từng lần, thấp hơn khoảng 0,03); mô hình gọn và độ trễ của C chưa đo lại, Bảng 4.4 vẫn là bộ A; chưa chấm riêng trên sandbox. Nhóm cần thống nhất có thay bộ chính bằng C hay không; `selected_features.json` không bị đổi.

## 20. Kiểm chứng phản biện lần 9, và đính chính về kết quả sandbox

Phép thử: `exp_chooseset.py` bản mới (khoảng tin cậy theo cụm `strace_sig`, ba thước đo, độ bền quy tắc, kiểm tra B so với D). Bản mới của file này do người khác sửa (đã ghi trong docstring là chưa chạy thử); tôi đọc lại, chạy và dùng kết quả.

**Đính chính hai sai sót của tôi ở các mục trước:**
1. Cột đĩa SAR (`avgqu-sz`, `await`) là lối tắt theo đợt thu **đã được Quang xác định từ 29/10** (`data.SAR_BATCH_GROUPS`, `emu/sandbox/experiments/dataset_audit_20261029/`), và Tâm, Quang đã định nghĩa các nhóm trạng thái máy `data.SAR_STATE_GROUPS` (memory, filesystems, kernel, hugepages, swap, power, serial). Kết quả LOAO của tôi xác nhận độc lập và bổ sung: riêng nhóm đĩa quyết định ở ARM. Định nghĩa `ENV_SAR_RE` của tôi là một định nghĩa song song, không trùng hoàn toàn với của nhóm.
2. Tôi viết "bỏ cột môi trường chưa được kiểm chứng trên sandbox; nonet, robust, lowshift làm tăng báo động". Sai: `exp_shortcut.py` đã thí nghiệm đúng điều đó. Kết quả: Sandbox (exp_shortcut, Tâm và Quang; mô hình Mirai/Benign; 367 lượt lành tính): báo động ít nhất một lần 90,2% (main), 72,8% khi bỏ SAR (`activity`, `main_nosar`), 73,3% khi bỏ thêm nhóm đĩa, 59,9% khi bỏ SAR và 119 lời gọi đầu (`bo100_nosar`; mã độc 90,9%); strace riêng 63,2% còn 29,7%, pcap riêng giữ 67,3%. Các bộ `nonet`, `robust`, `lowshift` là các thí nghiệm khác (bỏ cột mạng, chọn cột ít lệch).

| Luận điểm | Kết luận | Bằng chứng |
|---|---|---|
| LOAO không thấy lối tắt giống nhau ở mọi kiến trúc; C là bộ các chỉ báo khởi động | Đúng một phần | Lành tính thu 01/2026 ở cả bốn kiến trúc; hạng đầu của C: set_tid_address_mean, mmap_max, pcap_Telnet_mean, mmap_std,... Đã ghi vào hạn chế |
| C và bo100_nosar của Tâm là hai thiết kế khác nhau, chưa so | Đúng | bo100_nosar = strace bỏ 119 lời gọi đầu + pcap; C tính trên toàn bản ghi. Với bo100, bản ghi ngắn không chấm được (lành tính ARM trung vị 16 dòng). Trước đó tôi gọi C "cùng hướng" với bundle: chỉ đúng ở việc bỏ SAR |
| CI theo Hash hẹp giả tạo (69% Hash ARM trùng bản ghi) | Đúng | CI theo cụm LOAO ARM: A [0,174; 0,509], B [0,412; 0,566], C [0,487; 0,588], D [0,456; 0,560], E [0,476; 0,580], F [0,427; 0,564]; B, C, D, E, F không phân biệt được; A vẫn chạm các bộ khác ở cận trên |
| C thắng chỉ nhờ quy tắc thiên về bộ có SAR và loại D | Quy tắc bền | Áp lại 18 tổ hợp (5/4/3 lớp x có/không F x ngưỡng 0,05/0,10/không loại): đều chọn C. Theo 4 lớp và 3 lớp lớn ở LOAO ARM: C 0,670 / 0,895 cao nhất |
| B và D trùng đến 4 chữ số | Đã kiểm, không phải lỗi | Dự đoán giống nhau trên cả 3.405 Hash dù chỉ trùng 51/100 cột |
| Kỳ vọng thực khoảng 0,5, không phải 0,536 | Đúng | D (không lạc quan) 0,509; F (không chọn) 0,491 |
| F không dự thi và trượt cổng 0,005 | Đúng, đã kiểm | Cho F dự thi hoặc không loại ngưỡng: vẫn chọn C |
| "Riêng strace hoặc riêng pcap đều sụp đổ ở ARM" sai | Đúng | Chỉ 40 cột strace của K* (0,328) và 399 cột strace (0,296) sụp đổ; strace dùng chung F 0,491, báo nhầm 0% |
| "Giảm được" cho phát hiện sớm | Đúng, hạ lại | Học thêm 0,5% mẫu cần nhãn của kiến trúc đích; không phải biện pháp cho môi trường mới không nhãn |

**Kết luận chọn bộ:** C được chọn theo quy tắc nhưng C, D, F hòa về thống kê; dùng F (strace dùng chung, không chọn cột) làm bộ nền và C làm ứng viên gọn, chưa khóa C. Chưa chạy lại cấu hình gọn trên C vì lựa chọn chưa chốt. Việc còn lại: chấm C và F trên sandbox theo cách của `exp_shortcut` (kèm biến thể bỏ 119 lời gọi đầu); so danh sách cột C với bundle `bo100_nosar`.
