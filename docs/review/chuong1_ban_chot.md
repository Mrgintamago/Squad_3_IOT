# CHƯƠNG 1: CƠ SỞ LÝ THUYẾT (bản chốt 20/12/2026)

> Tệp gộp các mục đã duyệt trong `ghi_chu_thong_nhat_sua_bao_cao.md`, viết theo quy ước văn phong học thuật. Dùng để
> nhóm đọc lại một lượt trước khi đưa vào báo cáo (docx). Số tài liệu tham khảo [1]–[32] giữ theo báo cáo ngắn hiện
> hành; nguồn mới ghi dạng [Nx] và liệt kê ở cuối tệp (phải kiểm trước khi đưa vào). Đánh số bảng, công thức, tham chiếu
> mục Chương 2 sẽ cập nhật khi chốt Chương 2.

Chương này trình bày các khái niệm được sử dụng ở các chương sau: mã độc IoT, kiến trúc vi xử lý và lời gọi hệ thống,
ba nguồn dữ liệu hành vi, bộ dữ liệu CIC-YNU-IoTMal 2026, mô hình học máy dạng cây, phương pháp giải thích SHAP, lựa
chọn đặc trưng, các chỉ số và nguyên tắc đánh giá, phát hiện trực tuyến, và phương pháp đặt ngưỡng báo động dựa trên
dữ liệu lành tính.

## 1.1 Mã độc IoT và các họ mã độc trong đồ án

Nhiều thiết bị IoT chạy Linux nhúng trên các vi xử lý ARM, MIPS hoặc x86. Mã độc IoT thường ở dạng tệp thực thi ELF,
xâm nhập thiết bị qua dịch vụ Telnet hoặc SSH có mật khẩu yếu, sau đó kết nối về máy chủ điều khiển (C&C) để nhận lệnh.
Các thiết bị bị chiếm tạo thành mạng botnet, được dùng để tấn công từ chối dịch vụ phân tán (DDoS) và dò quét lây lan
sang thiết bị khác. Bốn họ chính có trong dữ liệu của đồ án:

- **Mirai**: dò mật khẩu Telnet bằng danh sách mật khẩu mặc định, lây lan rất nhanh; mã nguồn bị công bố năm 2016 nên
  có nhiều biến thể [1].
- **Gafgyt** (còn gọi là Bashlite): botnet lây lan qua dò mật khẩu Telnet [1].
- **DarkNexus**: xuất hiện năm 2020, dùng lại một phần mã của Mirai, có cơ chế bám trụ và loại bỏ mã độc khác trên
  thiết bị [22].
- **Generic**: nhãn chung cho các mẫu độc hại chưa xác định được họ cụ thể.

Ngoài bốn họ trên, bộ dữ liệu còn có các nhãn Tsunami, Agent và Rudedevil, mỗi nhãn chỉ có từ 1 đến 3 mẫu (mục 1.4).
Tsunami (còn gọi là Kaiten) là bot DDoS điều khiển qua giao thức IRC [N1]. Agent và Generic là các nhãn tổng quát của
công cụ gán nhãn, không ứng với một họ mã độc cụ thể.

Có hai cách phân tích mã độc. Phân tích tĩnh đọc nội dung tệp mà không chạy, nhanh nhưng dễ bị qua mặt bởi kỹ thuật
làm rối mã. Phân tích động chạy mẫu trong môi trường cách ly (sandbox) và ghi lại hành vi, chậm hơn nhưng quan sát được
những gì chương trình thực sự thực hiện. Đồ án sử dụng phân tích động.

## 1.2 Kiến trúc vi xử lý và lời gọi hệ thống

**Kiến trúc vi xử lý.** Thiết bị IoT sử dụng nhiều loại vi xử lý khác nhau. Đồ án xét bốn kiến trúc 32 bit: ARM; MIPS
và MIPSEL, hai kiến trúc dùng cùng tập lệnh MIPS nhưng khác thứ tự lưu byte trong bộ nhớ (MIPS lưu byte cao trước, gọi
là big-endian; MIPSEL lưu byte thấp trước, gọi là little-endian); và x86 bản 32 bit. Tệp thực thi ELF ghi kiến trúc
đích trong phần đầu tệp (header). Một tệp được biên dịch cho kiến trúc này không chạy được trên kiến trúc khác, vì vậy
mã độc IoT thường được biên dịch thành nhiều bản; DarkNexus là một ví dụ, với các bản cho 12 kiến trúc [22].

**Liên kết tĩnh và liên kết động.** Tệp liên kết tĩnh chứa sẵn mã của thư viện C bên trong, còn tệp liên kết động nạp
thư viện C khi bắt đầu chạy. Ngay sau lời gọi `execve`, chương trình thực hiện một chuỗi lời gọi chuẩn bị, chẳng hạn
thiết lập vùng nhớ riêng cho luồng (thread-local storage, TLS). Chuỗi chuẩn bị này do cách biên dịch và thư viện C quyết
định, không phản ánh hoạt động của chương trình sau đó.

**Tên lời gọi hệ thống khác nhau giữa các kiến trúc.** Nhân Linux định nghĩa một bảng lời gọi hệ thống riêng cho mỗi
kiến trúc [N2]. Do đó cùng một chức năng có thể xuất hiện dưới các tên khác nhau, theo ba trường hợp (Bảng 1.1).

*Bảng 1.1: Các trường hợp một chức năng mang nhiều tên lời gọi hệ thống*

| Trường hợp | Ví dụ trong bộ dữ liệu | Nguồn |
|---|---|---|
| Biến thể cho số 64 bit trên kiến trúc 32 bit (tệp lớn, độ dời lớn, thời gian 64 bit) | `fcntl64`, `stat64`, `_llseek`, `mmap2`, `clock_gettime64` | [N2] |
| Phiên bản mới có thêm tham số, khi để giá trị mặc định thì tương đương phiên bản gốc | `openat` / `open`, `pipe2` / `pipe`, `rt_sigaction` / `sigaction` | [N2] |
| Tên riêng của một kiến trúc | `set_tls` (chỉ ARM) tương ứng `set_thread_area` (MIPS, MIPSEL, x86); `chown32` (ARM, x86) tương ứng `chown` (MIPS, MIPSEL) | [N3], [N2] |

Nguồn: tài liệu Linux man-pages và mã nguồn glibc; tên lời gọi đối chiếu với các tệp strace của bộ dữ liệu.

Biến thể nào được sử dụng là do thư viện C và kiến trúc quyết định, không do chương trình lựa chọn. Chẳng hạn, trên ARM
32 bit, glibc thực hiện hàm `fstat()` bằng lời gọi `fstatat64` [N3]. Hai biến thể cũng có thể cùng xuất hiện trên một
kiến trúc: cả bốn kiến trúc trong bộ dữ liệu đều có cả `mmap` lẫn `mmap2`. Vì vậy, để so sánh dữ liệu lời gọi hệ thống
giữa các kiến trúc, các tên này cần được đưa về một tên chung (mục 2.1.4).

## 1.3 Ba nguồn dữ liệu hành vi và cửa sổ trượt

**Lời gọi hệ thống (strace).** Lời gọi hệ thống là yêu cầu mà chương trình gửi tới nhân hệ điều hành, ví dụ mở tệp
(`open`), cấp phát bộ nhớ (`mmap`), tạo kết nối mạng (`socket`), gửi dữ liệu (`sendto`). Công cụ strace ghi lại các
lời gọi này theo thứ tự [30]. Nguồn này ghi trực tiếp các yêu cầu do chính chương trình gửi tới hệ điều hành. Bộ dữ
liệu được ghi bằng lệnh `strace -f -tt -T -y -yy` [32]; tùy chọn `-f` ghi cả lời gọi của các tiến trình con do chương
trình tạo ra, các tùy chọn còn lại ghi thời điểm, thời lượng và tên tệp của từng lời gọi. Bộ dữ liệu chỉ giữ lại tên
lời gọi (mục 1.4).

**Tài nguyên hệ thống (sar).** Công cụ sar thuộc bộ sysstat ghi mỗi giây một bản ghi gồm hàng trăm bộ đếm: mức dùng
CPU, bộ nhớ, ngắt, lưu lượng qua card mạng, đĩa [31]. Nguồn này mô tả trạng thái của cả máy, không riêng chương trình
đang chạy. Tập bộ đếm phụ thuộc phần cứng của máy, như số CPU, số đường ngắt và số card mạng, nên số cột sar khác nhau
giữa các kiến trúc (mục 1.4). Một số trường do công cụ sadf xuất ra là chuỗi định danh (tên card mạng, số hiệu ngắt)
chứ không phải số đo.

**Lưu lượng mạng (pcap).** Gói tin mạng được bắt bằng tshark trên card mạng ảo phía máy chủ, bên ngoài máy ảo, nên không
cần cài thêm phần mềm vào thiết bị. Công cụ pcap2csv của bộ CICIoT2023 tính các đặc trưng trên từng nhóm 10 gói liên
tiếp: kích thước gói, tốc độ gói, khoảng thời gian giữa các gói, số cờ TCP, tỉ lệ các giao thức như TCP, UDP, DNS,
Telnet [15].

**Cửa sổ trượt.** Để biến chuỗi sự kiện thành bảng số, dữ liệu strace được biểu diễn bằng cửa sổ trượt: mỗi dòng đếm
số lần xuất hiện của từng loại lời gọi trong 20 lời gọi gần nhất, sau đó cửa sổ trượt thêm một lời gọi để tạo dòng
tiếp theo. Dòng thứ k là cửa sổ kết thúc tại lời gọi thứ k; 19 dòng đầu chưa đủ 20 lời gọi nên có tổng số đếm lần lượt
là 1, 2, …, 19; hai dòng liên tiếp khác nhau đúng một lời gọi đi vào và một lời gọi đi ra. Vì vậy số dòng strace xấp xỉ
số lời gọi của lần chạy. Tương tự, mỗi dòng pcap tương ứng một nhóm 10 gói, mỗi dòng sar tương ứng một giây.

**Ba nguồn không đồng bộ thời gian.** Mỗi nguồn ghi theo nhịp riêng: strace theo từng lời gọi, sar theo từng giây,
pcap theo từng nhóm 10 gói. Trong bộ dữ liệu, chỉ sar giữ dấu thời gian; strace và pcap chỉ giữ thứ tự dòng. Do đó ba
nguồn không thể được ghép theo thời điểm, và mỗi nguồn được tổng hợp riêng (mục 2.1.5).

## 1.4 Bộ dữ liệu CIC-YNU-IoTMal 2026

**Đơn vị công bố và nguồn mẫu.** Bộ dữ liệu do Viện An ninh mạng Canada (CIC, Đại học New Brunswick) và Đại học Quốc
gia Yokohama công bố [5, 23]. Mẫu mã độc được lấy từ hệ thống bẫy IoTPOT [16], thu thập trong giai đoạn 2023–2024; các
tác giả đọc header ELF và chỉ giữ bốn kiến trúc ARM, MIPS, MIPSEL và x86 32 bit [5, tr. 5]. Mẫu lành tính là các chương
trình C do mô hình ngôn ngữ GPT-4.1-mini sinh ra, biên dịch bằng bộ công cụ OpenWrt [26] của từng kiến trúc, hơn 3.000
chương trình mỗi kiến trúc; các chương trình được yêu cầu có hoạt động mạng và ghi đĩa để dữ liệu lành tính không khác
mã độc chỉ ở mức sử dụng tài nguyên [5, tr. 8].

**Quy trình thu thập.** Mỗi mẫu được chạy trong máy ảo QEMU [Q1] cài OpenWrt bằng sandbox mã nguồn mở của tác giả [32], theo
ba bước: (1) khởi động máy ảo trên bản firmware sạch, chạy sar ghi mỗi giây và chạy mẫu dưới strace bên trong máy ảo,
đồng thời chạy tshark bắt gói phía máy chủ; (2) khi hết thời gian phân tích, dừng tshark và dừng strace bằng lệnh
`kill -9`, do đó dòng nhật ký cuối của strace có thể bị cắt giữa chừng; (3) khởi động lại máy ảo để chép tệp
`strace.log` và `sar.out` ra ngoài. Bài báo không ghi thời lượng chạy; theo dữ liệu, số bản ghi sar mỗi mẫu có trung vị
119–120 (khoảng 120 giây) ở ARM và x86, và 95–98 ở MIPS, MIPSEL. Các lần chạy thiếu một trong ba tệp, hoặc có mã lỗi
ENOSYS, EFAULT, EINTR trong 5 dòng strace đầu, bị loại [5, tr. 8].

**Chuyển thành bảng.** Dữ liệu strace được chuyển thành cửa sổ trượt 20 lời gọi, chỉ giữ tên lời gọi; tham số, giá trị
trả về và thời gian bị loại bỏ. Dữ liệu pcap được chuyển bằng công cụ pcap2csv trên cửa sổ 10 gói [5, tr. 9; 15]. Mã
chuyển đổi nhật ký thành bảng không được công bố.

**Nhãn.** Họ mã độc được gán theo kết quả tra cứu MalwareBazaar; mẫu lành tính mang nhãn Benign [5, tr. 9]. Mẫu không
tra cứu được họ mang nhãn Unknown.

**Tệp dữ liệu.** Bộ dữ liệu gồm 12 tệp định dạng parquet [21], ứng với ba nguồn và bốn kiến trúc (Bảng 1.2). Ba cột
chung của mọi tệp là Hash (giá trị băm SHA-256 của mẫu), MalwareFamily (nhãn) và Arch (kiến trúc). Kèm theo là tệp mô tả
`description.xlsx`, ghi ý nghĩa của từng cột và danh sách kiến trúc có cột đó; trong đó 23 cột strace được đánh dấu
"Incomplete output due to program termination".

*Bảng 1.2: Ba tệp dữ liệu của mỗi kiến trúc*

| Tệp | Một dòng tương ứng | Số cột | Số dòng (ARM / MIPS / MIPSEL / x86) |
|---|---|---|---|
| strace.parquet | Một cửa sổ 20 lời gọi hệ thống, trượt 1 lời gọi | 130–135 | 22,0 / 30,0 / 27,6 / 25,9 triệu |
| sar.parquet | Một giây | 394–463 | 646 / 431 / 517 / 529 nghìn |
| pcap.parquet | Một cửa sổ 10 gói tin | 42 | 738 / 870 / 1.104 / 456 nghìn |

Nguồn: kiểm tra trực tiếp các tệp parquet của bộ dữ liệu.

**Quy mô và phân bố nhãn.** Bộ dữ liệu gồm 20.274 Hash (Bảng 1.3).

*Bảng 1.3: Số Hash theo kiến trúc và nhãn trước khi làm sạch*

| Kiến trúc | Benign | Mirai | DarkNexus | Gafgyt | Generic | Tsunami | Agent | Rudedevil | Unknown | Tổng |
|---|---|---|---|---|---|---|---|---|---|---|
| ARM | 1.980 | 2.795 | 91 | 5 | 29 | 3 | 1 | 0 | 695 | 5.599 |
| MIPS | 2.617 | 1.616 | 44 | 29 | 2 | 0 | 0 | 0 | 401 | 4.709 |
| MIPSEL | 2.511 | 1.534 | 40 | 23 | 4 | 0 | 1 | 1 | 1.377 | 5.491 |
| x86 | 2.570 | 1.657 | 50 | 12 | 12 | 0 | 0 | 0 | 174 | 4.475 |
| **Tổng** | **9.678** | **7.602** | **225** | **69** | **47** | **3** | **2** | **1** | **2.647** | **20.274** |

Nguồn: kiểm tra dữ liệu của nhóm (`outputs/results/offline/audit/1_counts_full.csv`).

**Các đặc điểm cần lưu ý.** Ba đặc điểm của bộ dữ liệu ảnh hưởng tới cách xử lý ở Chương 2 (phân tích tại mục 2.1.6 và 2.1.7):
mẫu mã độc được chạy trong năm 2025 còn mẫu lành tính trong tháng 01/2026; toàn bộ 2.647 Hash nhãn Unknown đều không có
dữ liệu strace; bản ghi strace của ARM rất ngắn, với trung vị 16 dòng ở mẫu lành tính và 34 dòng ở mẫu Mirai, so với 822
và 4.580 dòng ở MIPS.

## 1.5 Mô hình học máy dạng cây

**Cây quyết định** phân loại một mẫu bằng một chuỗi câu hỏi dạng "đặc trưng x có nhỏ hơn ngưỡng t không"; mỗi nút lá
cho ra một lớp. **Độ sâu** của cây là số câu hỏi nhiều nhất từ gốc tới lá. Một cây đơn lẻ dễ hiểu nhưng dễ khớp quá mức
với dữ liệu huấn luyện.

**Random Forest** [3] huấn luyện nhiều cây độc lập. Mỗi cây học trên một mẫu bootstrap của tập huấn luyện (lấy ngẫu
nhiên có hoàn lại, cùng kích thước) và tại mỗi nút chỉ xét một tập con ngẫu nhiên các đặc trưng. Kết quả cuối là lớp
được nhiều cây chọn nhất.

**Gradient boosting** xây các cây lần lượt. Mô hình sau M cây có dạng F(x) = F₀(x) + η·[f₁(x) + f₂(x) + … + f_M(x)],
trong đó mỗi cây mới f_m được huấn luyện để giảm sai số còn lại của mô hình trước đó (theo đạo hàm của hàm mất mát), và
η (0 < η ≤ 1) là **tốc độ học**, hệ số nhân vào đóng góp của mỗi cây. XGBoost [4] và LightGBM [10] là hai cài đặt của
phương pháp này. LightGBM gom giá trị của mỗi đặc trưng vào một số khoảng rời rạc (histogram) để tìm điểm chia nhanh
hơn, và mỗi bước chỉ chia tiếp lá làm giảm hàm mất mát nhiều nhất [10].

Trên dữ liệu dạng bảng, các mô hình cây thường cho kết quả tốt hơn mạng nơ-ron sâu [7]. Để có điểm so sánh, đồ án dùng
thêm hai mô hình đơn giản: **mô hình đa số** luôn dự đoán lớp có nhiều mẫu nhất trong tập huấn luyện, và **hồi quy
logistic** là mô hình tuyến tính, tính xác suất mỗi lớp từ tổng có trọng số của các đặc trưng qua hàm softmax.

**Đầu ra của mô hình.** Với mỗi mẫu x, mô hình phân loại cho ra một xác suất cho từng lớp; các xác suất này thuộc đoạn
[0, 1] và có tổng bằng 1, và mô hình dự đoán lớp có xác suất cao nhất. Với gradient boosting, tổng đóng góp F(x) của các
cây được chuyển thành xác suất bằng hàm sigmoid σ(F) = 1/(1 + e^(−F)) đối với bài toán hai lớp, và bằng hàm softmax đối
với bài toán nhiều lớp. Với Random Forest, xác suất là trung bình xác suất do các cây cho ra. Ở bài toán hai lớp, mô hình
dự đoán lớp mã độc khi xác suất của lớp này lớn hơn 0,5.

**Trọng số lớp.** Khi một lớp có ít mẫu hơn nhiều so với các lớp khác, mô hình có xu hướng bỏ qua lớp hiếm. Một cách
xử lý thường dùng là gán cho mỗi mẫu huấn luyện thuộc lớp c trọng số w_c = N / (C · N_c), trong đó N là tổng số mẫu, C
là số lớp và N_c là số mẫu của lớp c. Trọng số được nhân vào hàm mất mát, nên tổng trọng số của mọi lớp bằng nhau (bằng
N/C); dữ liệu không bị thêm hay bớt mẫu.

**Giá trị thiếu.** XGBoost và LightGBM xử lý giá trị thiếu trực tiếp: tại mỗi nút chia, thuật toán học một hướng đi mặc
định cho các mẫu thiếu giá trị, chọn theo hướng làm giảm hàm mất mát nhiều hơn [4]. Hồi quy logistic, cây quyết định đơn
và Random Forest trong scikit-learn yêu cầu điền giá trị trước khi huấn luyện. Giá trị điền được tính trên tập huấn
luyện rồi dùng lại cho tập kiểm định và tập kiểm thử, để tránh rò rỉ dữ liệu (mục 1.8).

## 1.6 Giải thích mô hình bằng SHAP

SHAP [12] giải thích dự đoán của mô hình f cho một mẫu x bằng cách tách dự đoán thành tổng đóng góp của từng đặc trưng:
f(x) = φ₀ + φ₁ + φ₂ + … + φ_d, trong đó φ₀ là giá trị dự đoán trung bình trên dữ liệu nền và φ_j là **giá trị SHAP**
của đặc trưng j. φ_j là giá trị Shapley trong lý thuyết trò chơi hợp tác [18]: trung bình có trọng số của mức thay đổi
dự đoán khi thêm đặc trưng j vào mọi tập con các đặc trưng còn lại. φ_j > 0 nghĩa là đặc trưng j đẩy dự đoán lên, φ_j <
0 là kéo xuống. Với mô hình đa lớp, mỗi lớp c có một bộ giá trị φ_j^(c) riêng, tính trên đầu ra thô (log-odds) của lớp
đó.

Tính giá trị Shapley chính xác đòi hỏi xét mọi tập con đặc trưng, với số tập con tăng theo hàm mũ. Với mô hình cây,
thuật toán **TreeSHAP** [13] tính chính xác các giá trị này bằng cách duyệt cấu trúc cây, trong thời gian đa thức. Đồ án
dùng TreeSHAP cho LightGBM.

Để có độ quan trọng toàn cục, đồ án dùng **mean|SHAP| cân bằng theo lớp**: với mỗi lớp c, lấy trung bình |φ_j^(c)| trên
các mẫu thuộc lớp c, sau đó lấy trung bình cộng các giá trị này qua mọi lớp. Cách tính này cho lớp ít mẫu trọng số bằng
lớp nhiều mẫu. SHAP giải thích mô hình đã học, không chứng minh quan hệ nhân quả giữa đặc trưng và hành vi độc hại
[29].

## 1.7 Lựa chọn đặc trưng

Lựa chọn đặc trưng giữ lại một tập con nhỏ các đặc trưng để mô hình nhỏ hơn và dễ giải thích hơn [8]. Đồ án dùng ba
tiêu chí xếp hạng:

- **Thông tin tương hỗ** (mutual information, MI) I(X; Y) giữa đặc trưng X và nhãn Y: lượng thông tin về Y có được khi
  biết X; I = 0 khi X và Y độc lập. Đồ án ước lượng MI bằng hàm `mutual_info_classif` của scikit-learn [28].
- **Gain** của LightGBM: tổng mức giảm hàm mất mát tại mọi nút chia dùng đặc trưng đó, cộng trên tất cả các cây.
- **mean|SHAP| cân bằng theo lớp** như mục 1.6.

Để phát hiện hai đặc trưng mang cùng thông tin, đồ án dùng **hệ số tương quan Spearman** ρ: hệ số tương quan Pearson
tính trên thứ hạng của các giá trị thay vì giá trị gốc. |ρ| = 1 khi một đặc trưng tăng (hoặc giảm) đơn điệu hoàn toàn
theo đặc trưng kia, ρ = 0 khi không có quan hệ đơn điệu.

**Độ ổn định của tập đặc trưng.** Khi quá trình lựa chọn được lặp lại trên các phần dữ liệu khác nhau, tập đặc trưng
được chọn có thể thay đổi. Chỉ số Jaccard giữa hai tập A và B là |A ∩ B| / |A ∪ B|, bằng 1 khi hai tập trùng nhau. Chỉ
số Nogueira đo mức giống nhau giữa nhiều tập được chọn, có hiệu chỉnh theo mức trùng ngẫu nhiên; chỉ số bằng 1 khi mọi
tập giống hệt nhau và gần 0 khi các tập được chọn ngẫu nhiên [N4].

## 1.8 Chỉ số và nguyên tắc đánh giá

**Chỉ số phân loại.** Với mỗi lớp c, gọi TP_c là số mẫu thuộc c được dự đoán là c, FP_c là số mẫu không thuộc c nhưng
bị dự đoán là c, FN_c là số mẫu thuộc c nhưng bị dự đoán sang lớp khác. Khi đó:

- Precision_c = TP_c / (TP_c + FP_c): trong các mẫu được dự đoán là c, tỉ lệ dự đoán đúng.
- Recall_c = TP_c / (TP_c + FN_c): trong các mẫu thuộc c, tỉ lệ được nhận ra.
- F1_c = 2 · Precision_c · Recall_c / (Precision_c + Recall_c).
- Macro-F1 = (F1_1 + F1_2 + … + F1_C) / C, với C là số lớp; mỗi lớp có trọng số như nhau, không phụ thuộc số mẫu.
- Accuracy = số mẫu dự đoán đúng / tổng số mẫu.

**Ma trận nhầm lẫn** có hàng là nhãn thật, cột là nhãn dự đoán; ô (i, j) là số mẫu lớp i bị dự đoán là lớp j. Khi chia
mỗi hàng cho tổng của hàng đó (chuẩn hóa theo hàng), ô trên đường chéo chính bằng recall của lớp tương ứng.

**Khoảng tin cậy 95% bằng bootstrap** [6] được dùng để đánh giá chênh lệch giữa hai mô hình có thể chỉ do ngẫu nhiên hay
không. Từ tập kiểm thử n mẫu, lấy ngẫu nhiên có hoàn lại n mẫu và tính macro-F1; lặp lại 1.000 lần. Khoảng tin cậy là
đoạn từ phân vị 2,5% đến phân vị 97,5% của 1.000 giá trị thu được.

**Phát hiện ngoại tuyến và trực tuyến.** Phát hiện ngoại tuyến (offline detection) huấn luyện và đánh giá mô hình trên
dữ liệu đã thu xong của cả lần chạy, không ràng buộc về thời gian. Phát hiện trực tuyến (online detection) chấm điểm
trong lúc mẫu đang chạy; mỗi quyết định chỉ dùng dữ liệu đã nhận được tính đến thời điểm đó. Mô hình dùng cho phát hiện
trực tuyến vẫn được huấn luyện ngoại tuyến; thuật ngữ "trực tuyến" chỉ cách chấm điểm.

Ở phần ngoại tuyến, đơn vị đánh giá là Hash. Ở phần trực tuyến, các chỉ số được tính trên Hash đối với dữ liệu của bộ
dữ liệu, hoặc trên lần chạy khi chạy mẫu trong sandbox (một Hash có thể được chạy nhiều lần):

- Tỉ lệ báo nhầm = số Hash (lần chạy) lành tính có ít nhất một báo động / tổng số Hash (lần chạy) lành tính.
- Tỉ lệ phát hiện = số Hash (lần chạy) Mirai có ít nhất một báo động / tổng số Hash (lần chạy) Mirai.
- Thời gian phát hiện = thời điểm báo động đầu tiên − thời điểm gửi lệnh chạy mẫu.
- Trung vị là giá trị đứng giữa khi sắp xếp các giá trị; phân vị 95 (p95) là giá trị mà 95% số giá trị không vượt quá.

**Nguyên tắc đánh giá.** Các nghiên cứu về phương pháp luận chỉ ra nhiều kết quả học máy trong an toàn thông tin bị
thổi phồng do cách đánh giá [2, 17]. Ba nguyên tắc được áp dụng: (i) chia dữ liệu theo Hash chứ không theo dòng, để các
dòng của cùng một mẫu không nằm ở cả tập huấn luyện và tập kiểm thử; (ii) mọi lựa chọn như đặc trưng, số đặc trưng,
ngưỡng chỉ được thực hiện trên tập kiểm định; (iii) tập kiểm thử chỉ dùng để báo cáo kết quả cuối.

**Rò rỉ dữ liệu và lối tắt.** Đây là hai nguyên nhân khác nhau khiến kết quả bị thổi phồng [2]. Rò rỉ dữ liệu (data
leakage) xảy ra khi thông tin của tập kiểm định hoặc tập kiểm thử lọt vào bước huấn luyện hay bước lựa chọn, ví dụ các
dòng của cùng một Hash nằm ở cả tập huấn luyện và tập kiểm thử [20], hoặc giá trị điền được tính trên toàn bộ dữ liệu;
ba nguyên tắc trên nhằm tránh rò rỉ. Lối tắt (shortcut) là một dấu hiệu tách được nhãn trên bộ dữ liệu nhưng không phải
hành vi cần học, ví dụ thời điểm thu thập hay cách biên dịch [2, N5]. Lối tắt có thể tồn tại ngay cả khi không có rò rỉ.
Một cách phát hiện lối tắt là huấn luyện mô hình chỉ trên thông tin không mang hành vi (thời điểm, độ dài bản ghi, kiến
trúc): nếu mô hình đó vẫn đạt kết quả cao thì dữ liệu chứa lối tắt.

**Lệch miền** (domain shift) xảy ra khi phân bố dữ liệu lúc vận hành khác với phân bố dữ liệu dùng để huấn luyện hoặc
hiệu chỉnh mô hình, chẳng hạn do môi trường thu thập khác. Khi có lệch miền, các chỉ số đo trên tập kiểm định có thể
không còn đúng lúc vận hành [17].

## 1.9 Phát hiện trực tuyến và mô hình theo mốc

**Bài toán.** Trong phát hiện trực tuyến, dữ liệu của một lần chạy đến dần theo thời gian và hệ thống phải ra quyết
định khi chưa có đủ dữ liệu. Chờ lâu hơn thì có nhiều dữ liệu hơn để quyết định chính xác, nhưng mã độc cũng có thêm
thời gian hoạt động. Bài toán này thuộc nhóm phân loại sớm chuỗi thời gian (early classification of time series), trong
đó độ sớm và độ chính xác là hai mục tiêu đánh đổi [N6].

**Các hướng đã được nghiên cứu.** Rhode và cộng sự dùng mạng GRU trên 10 chỉ số hoạt động của máy, lấy mẫu mỗi giây,
để dự đoán một tệp Windows có độc hại hay không; độ chính xác đạt 80% sau 1 giây và 93% sau 5 giây, so với khoảng 5 phút
của phân tích động thông thường [N7]. Khi chuyển sang phát hiện theo từng tiến trình trên hệ thống đang chạy, mỗi quyết
định có thể dẫn tới diệt tiến trình nên sai số của từng lần dự đoán không còn được trung bình hóa; tỉ lệ báo nhầm 14%
được chính các tác giả đánh giá là quá cao, và việc làm mượt qua hai lần đo liên tiếp hoặc yêu cầu ít nhất hai lần báo động
giúp giảm báo nhầm [N8]. Một hướng khác dùng mô hình hai tầng: mô hình nhẹ xử lý phần lớn trường hợp, các trường hợp
lưng chừng được chuyển sang mô hình sâu chạy trên cửa sổ lời gọi hệ thống [N9]. Đối với IoT, Kumar và cộng sự phát hiện
sớm botnet từ lưu lượng tại biên mạng [11].

**Ba cách dùng mô hình khi dữ liệu đến dần.** Cách thứ nhất là dùng một mô hình học trên cả lần chạy và áp lên phần dữ
liệu đã có; cách này đơn giản nhưng đầu vào lúc chấm (ít dữ liệu) khác phân bố với đầu vào lúc học (cả lần chạy), chẳng
hạn độ lệch chuẩn tính trên rất ít dòng thường bằng 0, là giá trị mô hình hiếm gặp khi học. Cách thứ hai là dùng một mô
hình duy nhất nhận thêm lượng dữ liệu đã có làm đặc trưng. Cách thứ ba là **mô hình theo mốc**: chọn trước một lưới các
mốc quan sát (ví dụ N = 1, 2, 5, 10, … dòng) và huấn luyện một mô hình riêng cho mỗi mốc, chỉ trên N dòng đầu của mỗi mẫu
huấn luyện. Khi chạy, mỗi khi dữ liệu của một lần chạy vừa đủ N dòng, đặc trưng được tính trên đúng N dòng đó và được
chấm bằng mô hình của mốc N; nhờ vậy đầu vào lúc chấm có cùng dạng với đầu vào lúc học. Cách tiếp cận dùng một bộ phân
loại cho mỗi thời điểm cũng được sử dụng trong phân loại sớm chuỗi thời gian [N10]. Đổi lại, cần huấn luyện nhiều mô
hình, và một lần chạy được chấm nhiều lần, mỗi lần bổ sung một khả năng báo nhầm; do đó cần một ngưỡng chung khống chế
được báo nhầm trên cả lần chạy (mục 1.10).

**Luật quyết định.** Hệ thống có thể báo động ngay khi một lần chấm bất kỳ vượt ngưỡng, cho phát hiện sớm nhất nhưng dễ
báo nhầm nhất, hoặc yêu cầu nhiều lần chấm cùng vượt ngưỡng, cho ít báo nhầm hơn nhưng chậm hơn [N8].

## 1.10 Ngưỡng báo động hiệu chỉnh trên dữ liệu lành tính

**Bài toán chọn ngưỡng.** Xét bài toán phân loại hai lớp gồm mã độc và lành tính. Ký hiệu p là xác suất lớp mã độc do
mô hình cho ra với một mẫu (mục 1.5); xác suất lớp lành tính khi đó là 1 − p. Theo mặc định, mô hình dự đoán lớp mã độc
khi p > 0,5. Trong bài toán báo động, quyết định được đưa ra bằng cách so sánh p với một ngưỡng. Giá trị ngưỡng xác định
mức đánh đổi giữa hai loại sai là báo nhầm và bỏ sót (mục 1.8). Trong giám sát an ninh, tỉ lệ báo nhầm cần được giữ
dưới một mức cho phép, ký hiệu τ.

**Hạn chế của ngưỡng đặt trên xác suất.** Một ngưỡng cố định trên p có ba hạn chế. Thứ nhất, xác suất do mô hình học máy
cho ra không nhất thiết phản ánh tần suất thực tế, nên không suy ra được tỉ lệ báo nhầm tương ứng với một giá trị
ngưỡng. Thứ hai, các mô hình khác nhau có thang xác suất khác nhau; điều này thể hiện rõ ở mô hình theo mốc (mục 1.9),
trong đó mỗi mốc có một mô hình riêng. Thứ ba, khi một lần chạy được chấm nhiều lần, mỗi lần chấm bổ sung một khả năng
báo nhầm.

**Tập hiệu chỉnh.** Để khắc phục các hạn chế trên, xác suất p được so sánh với phân bố xác suất của dữ liệu lành tính
thay vì với một hằng số. Với mỗi mô hình, tập hiệu chỉnh (calibration set) gồm n mẫu lành tính thuộc tập kiểm định; mỗi
mẫu được chính mô hình đó chấm một lần, và n giá trị xác suất thu được được lưu lại. Tập hiệu chỉnh phải thỏa ba điều
kiện: chỉ gồm mẫu lành tính, do ngưỡng nhằm khống chế báo nhầm; không được sử dụng trong huấn luyện, do mô hình có xu
hướng chấm thấp hơn thực tế đối với các mẫu đã học; và có cùng phân bố với dữ liệu lành tính khi vận hành.

**Tỉ lệ vượt.** Với một mẫu mới có xác suất p, ký hiệu b là số mẫu trong tập hiệu chỉnh được cùng mô hình chấm xác suất
lớn hơn hoặc bằng p. Tỉ lệ vượt của mẫu mới được định nghĩa:

> r = (1 + b) / (1 + n)          (1.1)

Đại lượng r là tỉ lệ mẫu lành tính trong tập hiệu chỉnh, kể cả mẫu đang xét, có xác suất do mô hình chấm không nhỏ hơn
xác suất của mẫu đang xét. r nhận giá trị từ 1/(1 + n), khi b = 0, đến 1. Giá trị r càng nhỏ cho thấy mẫu càng khác biệt
so với dữ liệu lành tính. Số hạng 1 ở tử số và mẫu số tương ứng với việc tính cả mẫu đang xét, do đó r luôn dương.
Trong phương pháp dự đoán phù hợp (conformal prediction), r được gọi là giá trị p thực nghiệm [19]; phương pháp này đã
được áp dụng trong phân loại mã độc [9]. Cần lưu ý rằng r không phải là xác suất mẫu thuộc lớp mã độc.

**Thang đo chung.** Nếu mẫu mới là lành tính và có cùng phân bố với tập hiệu chỉnh, xác suất để r ≤ α không vượt quá α
với mọi α [19]. Do đó, ngưỡng đặt trên r chính là tỉ lệ báo nhầm của một lần chấm, không phụ thuộc vào mô hình hay thang
xác suất của mô hình. Tính chất này cho phép các mô hình sử dụng chung một ngưỡng α, với quy tắc báo động khi r ≤ α.

**Chọn ngưỡng α khi một lần chạy được chấm nhiều lần.** Với quy tắc báo động ngay khi một lần chấm bất kỳ có r ≤ α, một
mẫu lành tính bị báo nhầm khi giá trị nhỏ nhất của r qua mọi lần chấm, ký hiệu r_min, không vượt quá α. Ngưỡng α được
xác định trên tập hiệu chỉnh theo ba bước:

1. Với mỗi mẫu lành tính x của tập hiệu chỉnh, tính r tại mọi lần chấm của x và lấy r_min(x). Khi tính r cho x, bản thân
   x không được đếm trong tập so sánh, nhưng mẫu số được giữ là 1 + n; nhờ vậy r của mẫu hiệu chỉnh và r của mẫu mới
   cùng thuộc lưới giá trị k/(1 + n).
2. Sắp xếp các giá trị r_min theo thứ tự tăng dần. Số mẫu lành tính tối đa được phép bị báo động là k = ⌊τ · n⌋.
3. Chọn α là giá trị lớn nhất nhỏ hơn r_min thứ k + 1. Khi đó có không quá k mẫu lành tính bị báo động, tức tỉ lệ báo
   nhầm trên tập hiệu chỉnh không vượt quá τ.

Giá trị α lớn hơn giúp phát hiện sớm hơn và nhiều hơn nhưng làm tăng báo nhầm; giá trị α nhỏ hơn cho kết quả ngược lại.
Các bảo đảm nêu trên chỉ đúng khi không có lệch miền (mục 1.8); khi môi trường thu thập dữ liệu thay đổi, tỉ lệ báo nhầm
thực tế có thể vượt τ. Giá trị cụ thể áp dụng trong đồ án (τ = 1%, n = 1.491, k = 14, α ≈ 0,00134) và bảng minh họa
được trình bày tại mục 2.2.3.

---

## Nguồn mới cần kiểm trước khi đưa vào Danh mục tài liệu tham khảo

| Mã | Mục tài liệu tham khảo (dạng đưa vào danh mục) | Dùng ở | Kiểm (20/12) |
|---|---|---|---|
| N1 | AhnLab Security Emergency response Center (ASEC), "Tsunami DDoS Malware Distributed to Linux SSH Servers", ASEC Blog, 11/6/2023, https://asec.ahnlab.com/en/54647/ | 1.1 | ✅ trang gốc: "Tsunami is a DDoS bot that is also known as Kaiten … it operates as an IRC bot, utilizing IRC to communicate with the threat actor" |
| N2 | M. Kerrisk và cộng sự, The Linux man-pages project: syscalls(2), open(2), pipe(2), mmap2(2), llseek(2), fcntl(2), stat(2), sigaction(2), https://man7.org/linux/man-pages/ (bản mã nguồn commit `ae6b2218`) | 1.2 | ✅ đã trích nguyên văn (ghi chú 1.2-bis) từ kho mã nguồn |
| N3 | The GNU C Library (glibc), mã nguồn `sysdeps/unix/sysv/linux/fstat64.c`, `sysdeps/unix/sysv/linux/arm/tls.h`, `sysdeps/mips/nptl/tls.h`, `sysdeps/i386/nptl/tls.h` (commit `04e750e7`) | 1.2 | ✅ |
| N4 | S. Nogueira, K. Sechidis, G. Brown, "On the Stability of Feature Selection Algorithms", Journal of Machine Learning Research, vol. 18, no. 174, pp. 1–54, (2018) | 1.7 | ✅ jmlr.org: "18(174):1−54, 2018" |
| N5 | R. Geirhos, J.-H. Jacobsen, C. Michaelis, R. Zemel, W. Brendel, M. Bethge, F. A. Wichmann, "Shortcut learning in deep neural networks", Nature Machine Intelligence, (2020), DOI: 10.1038/s42256-020-00257-z | 1.8 | ✅ tác giả, DOI từ arXiv:2004.07780; tập / trang chưa đọc được (nature.com chuyển hướng đăng nhập) nên không ghi |
| N6 | A. Dachraoui và cộng sự, phân loại sớm chuỗi thời gian như bài toán quyết định tuần tự không cận thị (ECML PKDD 2015) | 1.9 | ⬜ link.springer.com chặn truy cập tự động; nhóm mở trình duyệt kiểm, hoặc bỏ câu trích |
| N7 | M. Rhode, P. Burnap, K. Jones, "Early-stage malware prediction using recurrent neural networks", Computers & Security, vol. 77, pp. 578–594, (2018), DOI: 10.1016/j.cose.2018.05.010 | 1.9 | ✅ arXiv:1708.03513 (journal-ref); 10 chỉ số máy, GRU (mục 4); Bảng 7: RNN 80% ở giây 1, 93% ở giây 5; tóm tắt: "typically up to 5 minutes" |
| N8 | M. Rhode, P. Burnap, A. Wedgbury, "Real-time malware process detection and automated process killing", arXiv:1902.02598, 2019 (tiền in, chưa qua bình duyệt) | 1.9 | ✅ tóm tắt: báo nhầm 14% "remains too high"; mục 6.3.2–6.3.3: cửa sổ 2 lần đo, tối thiểu 2 cảnh báo |
| N9 | R. Sun, X. Yuan, P. He, Q. Zhu, A. Chen, A. Gregio, D. Oliveira, X. Li, "Learning Fast and Slow: PROPEDEUTICA for Real-time Malware Detection", arXiv:1712.01145, 2017 (tiền in) | 1.9 | ✅ tóm tắt: ML nhanh, trường hợp lưng chừng chuyển sang DL |
| N10 | U. Mori và cộng sự, "Reliable early classification of time series based on discriminating the classes over time", Data Mining and Knowledge Discovery, 2017 | 1.9 | ⬜ như N6 |

## Việc còn lại trước khi đưa vào docx

- Vị trí (chương / mệnh đề) trong [19] cho tính chất "xác suất để r ≤ α không vượt quá α".
- Đối chiếu số trang [5, tr. 5, 8, 9] với bản PDF của nhóm.
- Cập nhật "Kết cấu của báo cáo" (Mở đầu), Mục lục, Danh mục ký hiệu (r, α, τ, p, n, b) và Danh mục bảng.
- Đánh số lại tham chiếu "mục 1.x" trong Chương 2, 3 (danh sách ở `ghi_chu_thong_nhat_sua_bao_cao.md`).
- Bảng 2.1 cũ đã chuyển thành Bảng 1.2; các bảng Chương 2 đánh số lại khi chốt Chương 2.
