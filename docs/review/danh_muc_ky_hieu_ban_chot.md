# DANH MỤC CÁC KÝ HIỆU VÀ CHỮ VIẾT TẮT (bản nháp đợt 4b, 21/12/2026)

> Thay bảng của báo cáo ngắn. Giữ mọi dòng cũ còn dùng (sửa mô tả theo bảng thuật ngữ: "tăng cường gradient", "bộ định
> tuyến"); thêm các viết tắt mới xuất hiện ở Chương 1–3 (quét tự động các tệp bản chốt); bỏ dòng "α, π – ngưỡng báo
> động và điểm hiếm" và tách thành bảng ký hiệu riêng. Danh mục bảng, sơ đồ, hình và mục lục là trường tự động của Word
> (sinh lại từ chú thích khi mở tệp), không sửa tay. Nội dung đưa vào docx nằm sau dấu `<!-- NỘI DUNG -->`.

<!-- NỘI DUNG -->

**Chữ viết tắt**

| Viết tắt | Tiếng Anh | Ý nghĩa |
|---|---|---|
| AAAA | IPv6 address record | Bản ghi DNS chứa địa chỉ IPv6 |
| AI | Artificial Intelligence | Trí tuệ nhân tạo |
| ARM | Advanced RISC Machines | Kiến trúc vi xử lý phổ biến trên thiết bị nhúng |
| C&C | Command and Control | Máy chủ chỉ huy và điều khiển botnet |
| CIC | Canadian Institute for Cybersecurity | Viện An ninh mạng Canada (Đại học New Brunswick) |
| CPU | Central Processing Unit | Bộ xử lý trung tâm |
| DDoS | Distributed Denial of Service | Tấn công từ chối dịch vụ phân tán |
| DNS | Domain Name System | Hệ thống phân giải tên miền |
| ELF | Executable and Linkable Format | Định dạng tệp thực thi trên Linux |
| ENOSYS, EFAULT, EINTR | — | Mã lỗi của lời gọi hệ thống Linux (lời gọi không tồn tại, địa chỉ không hợp lệ, bị ngắt bởi tín hiệu) |
| F1 | F1-score | Trung bình điều hòa của precision và recall |
| GID, UID | Group ID, User ID | Mã định danh nhóm, mã định danh người dùng trên Linux |
| glibc | GNU C Library | Thư viện C chuẩn của hệ GNU/Linux |
| GRU | Gated Recurrent Unit | Một loại mạng nơ-ron hồi quy |
| IAT | Inter-Arrival Time | Khoảng thời gian giữa hai gói tin liên tiếp |
| ICMP | Internet Control Message Protocol | Giao thức thông điệp điều khiển Internet |
| IoT | Internet of Things | Internet vạn vật |
| IP, IPv6 | Internet Protocol (version 6) | Giao thức Internet (phiên bản 6) |
| IRC | Internet Relay Chat | Giao thức trò chuyện, được một số botnet dùng để nhận lệnh |
| JSON, JSONL | JavaScript Object Notation (Lines) | Định dạng dữ liệu dạng văn bản; JSONL: mỗi dòng một đối tượng JSON |
| LightGBM | Light Gradient Boosting Machine | Thư viện tăng cường gradient dựa trên cây quyết định |
| LSTM | Long Short-Term Memory | Mạng bộ nhớ dài – ngắn hạn |
| MCC | Matthews Correlation Coefficient | Hệ số tương quan Matthews giữa nhãn thật và nhãn dự đoán |
| MI | Mutual Information | Thông tin tương hỗ |
| MIPS, MIPSEL | Microprocessor without Interlocked Pipelined Stages (big-endian / little-endian) | Kiến trúc vi xử lý của nhiều bộ định tuyến, camera |
| NaN | Not a Number | Giá trị thiếu trong bảng số |
| NDJSON | Newline Delimited JSON | Luồng văn bản, mỗi dòng là một đối tượng JSON |
| NODATA | — | Câu trả lời DNS: tên miền tồn tại nhưng không có bản ghi loại được hỏi |
| pcap | Packet Capture | Dữ liệu gói tin mạng bắt được |
| QEMU | Quick Emulator | Phần mềm giả lập máy và vi xử lý |
| RAM | Random Access Memory | Bộ nhớ truy cập ngẫu nhiên |
| RST | Reset | Cờ đặt lại kết nối trong giao thức TCP |
| sar | System Activity Report | Công cụ ghi tài nguyên hệ thống theo giây |
| SHA-256 | Secure Hash Algorithm 256-bit | Thuật toán băm với đầu ra 256 bit |
| SHAP | SHapley Additive exPlanations | Phương pháp giải thích mô hình dựa trên giá trị Shapley |
| SSH | Secure Shell | Giao thức truy cập từ xa có mã hóa |
| strace | System call trace | Công cụ ghi lời gọi hệ thống |
| SYN-ACK | Synchronize – Acknowledgment | Gói đồng bộ – xác nhận trong quá trình bắt tay TCP |
| TCP | Transmission Control Protocol | Giao thức điều khiển truyền vận |
| TLS | Thread-Local Storage | Vùng nhớ riêng của từng luồng (mục 1.2) |
| UDP | User Datagram Protocol | Giao thức gói dữ liệu người dùng |
| XGBoost | eXtreme Gradient Boosting | Thư viện tăng cường gradient dựa trên cây quyết định |

**Ký hiệu**

| Ký hiệu | Ý nghĩa | Mục |
|---|---|---|
| p | Xác suất lớp Mirai do một mô hình cho ra với một lần chấm | 1.5, 1.10 |
| n | Số mẫu lành tính trong tập hiệu chỉnh của một mô hình (1.491 với mô hình pcap, 1.167 với mô hình strace) | 1.10, 2.2.3 |
| b | Số mẫu của tập hiệu chỉnh được cùng mô hình chấm xác suất lớn hơn hoặc bằng p | 1.10 |
| r | Tỉ lệ vượt, r = (1 + b) / (1 + n) | 1.10 |
| r_min | Giá trị nhỏ nhất của r qua mọi lần chấm của một mẫu | 1.10, 2.2.3 |
| α | Ngưỡng báo động trên r (báo động khi r ≤ α); trong đồ án α ≈ 0,00134 | 1.10, 2.2.3 |
| τ | Mức báo nhầm cho phép khi chọn α (τ = 1%) | 1.10 |
| k | Số mẫu lành tính tối đa được phép bị báo động, k = ⌊τ · n⌋ | 1.10 |
| t_h | Xác suất Mirai lớn nhất của tập hiệu chỉnh (chỉ dùng trong phần minh họa) | 2.2.3 |
| K\* | Số đặc trưng được chọn (K\* = 100) | 2.1.10 |
| C_a^s, U^s, I^s | Tập tên cột số của nguồn s ở kiến trúc a; hợp cột và giao cột của bốn kiến trúc | 2.1.5 |
| ρ | Hệ số tương quan Spearman | 1.7 |
| φ_j | Giá trị SHAP của đặc trưng j | 1.6 |
| w_c | Trọng số của mỗi mẫu thuộc lớp c, w_c = N / (C · N_c) | 1.5 |
| η | Tốc độ học của gradient boosting | 1.5 |
