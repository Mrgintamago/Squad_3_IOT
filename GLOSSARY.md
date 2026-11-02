# Squad_3_IOT

Dự án phát hiện và phân loại mã độc IoT theo hành vi, trên dataset CIC-YNU-IoTMal 2026. File này định nghĩa các từ nhóm dùng. Mỗi khái niệm dùng một từ. Từ trong mục _Tránh_ không dùng cho khái niệm đó.

## Dữ liệu

**Mẫu** (sample):
Một file thực thi cần phân loại. Mỗi mẫu có một Hash.
_Tránh_: file, binary

**Hash**:
Mã định danh của một mẫu. Hash là đơn vị chia train / validation / test.
_Tránh_: ID mẫu

**Họ** (family):
Nhóm mã độc theo nhãn của dataset: Mirai, DarkNexus, Gafgyt, Generic.
_Tránh_: loại, dòng mã độc

**Lành tính** (benign):
Mẫu không phải mã độc.
_Tránh_: sạch, an toàn, bình thường

**Unknown**:
Nhãn họ không rõ. Mẫu Unknown không thuộc bài toán nào.

**Nguồn** (source):
Một trong 3 loại dữ liệu hành vi: strace (lời gọi hệ thống), sar (tải hệ thống), pcap (gói mạng).
_Tránh_: modality, kênh

**Kiến trúc** (architecture):
Kiến trúc CPU của máy chạy mẫu: ARM, MIPS, MIPSEL, x86.
_Tránh_: chip, arch, nền tảng

**Lần chạy** (run):
Một mẫu chạy một lần trên một máy IoT. Lần chạy bắt đầu khi strace bắt đầu ghi và kết thúc khi dừng ghi.
_Tránh_: lượt

**Dòng** (row):
Một vector đặc trưng đưa vào mô hình. Offline, một dòng là một Hash. Sống, một dòng là trạng thái của một lần chạy tới một thời điểm.

**Cửa sổ** (window):
Một nhóm dữ liệu liên tiếp của một nguồn: 20 syscall với strace, 10 gói với pcap.

**Tiền tố** (prefix):
Phần đầu của một lần chạy, tới một tầm.

**Tập chia** (split):
Cách chia Hash thành train / validation / test theo tỉ lệ 64 / 16 / 20. Tập chia cố định cho mọi thí nghiệm.

## Bài toán và đo lường

**Bài toán** (task):
Câu hỏi mà mô hình trả lời. Có 4 bài toán:
- `family`: lành tính và các họ.
- `binary`: lành tính và mã độc.
- `mirai`: Mirai và lành tính.
- `malfam`: chỉ mã độc, phân biệt các họ.

**Lối tắt** (shortcut):
Tín hiệu giúp mô hình đúng nhưng không phải hành vi mã độc. Ví dụ: lành tính và mã độc được thu ở hai thời kỳ khác nhau.
_Tránh_: rò rỉ (rò rỉ là khái niệm khác)

**Rò rỉ** (leakage):
Thông tin của validation hoặc test đi vào bước học hoặc bước chọn.
_Tránh_: lối tắt

**Tầm** (horizon):
Lượng dữ liệu đã biết của một lần chạy: N syscall đầu, T giây sar đầu, hoặc N cửa sổ pcap đầu.

**TTD** (time to detection):
Thời gian từ lúc mẫu bắt đầu chạy tới báo động đúng đầu tiên. Đơn vị là giây. Khi dữ liệu không có giờ, đơn vị là số syscall hoặc số cửa sổ.

**FPR theo lần chạy**:
Tỉ lệ lần chạy lành tính có ít nhất một báo động.
_Tránh_: FPR (khi không nói rõ theo lần chạy hay theo cửa sổ)

## Phát hiện sống

**Phát hiện sống** (live detection):
Mô hình chấm dữ liệu ngay khi dữ liệu tới, trong lúc mẫu đang chạy.
_Tránh_: realtime (khi nói về mô hình), thời gian thực cứng

**Mô hình theo tầm**:
Một mô hình học trên dữ liệu của đúng một tầm.

**Điểm π**:
Điểm đã hiệu chỉnh của một lần chạy tại một tầm. π là tỉ lệ lần chạy âm có điểm cao bằng hoặc cao hơn. π nhỏ nghĩa là lần chạy khác các lần chạy âm.

**α**:
Ngưỡng của π. Báo động khi π ≤ α. Mỗi luật hợp nhất có một α, chọn trên validation.

**Luật hợp nhất**:
Cách gộp kết quả của 3 nguồn thành một báo động:
- "nguồn nào trước": báo động khi một nguồn báo động.
- "2 trong 3": báo động khi ít nhất 2 nguồn báo động.

**Bộ phát lại** (replay):
Công cụ chạy lại lần chạy của dataset theo đúng nhịp thời gian, qua đường phát hiện sống.

**Máy biên** (edge):
Máy nhận dữ liệu sống và chạy mô hình. Theo D11, máy biên là VM Ubuntu.
_Tránh_: gateway, thiết bị biên

## Sandbox

**Sandbox**:
Môi trường chạy mẫu thật trong máy ảo QEMU để tạo dữ liệu mới theo cách của CIC.

**Máy IoT**:
Một máy ảo QEMU chạy một mẫu, dùng image của CIC.
_Tránh_: thiết bị IoT (khi nói về máy ảo)

**Điều kiện chạy**:
Tổ hợp cấu hình của một đợt chạy: mạng, số máy IoT cùng lúc, phiên bản QEMU, nguồn lành tính. Dữ liệu khác điều kiện chạy không trộn (D7).

**Lệch miền** (domain shift):
Khác biệt phân phối giữa dữ liệu dataset CIC và dữ liệu sandbox.
_Tránh_: drift

## Mã thí nghiệm

| Mã | Thí nghiệm |
|---|---|
| E0 | Kiểm tra chất lượng dữ liệu (audit) |
| E1 | Phát hiện sớm theo tiền tố (early) |
| T2 / E2 | Chọn đặc trưng không rò rỉ (select) |
| T3 / T6 | So sánh mô hình (benchmark) |
| E3 | So sánh nguồn (modality) |
| E4 | Tổng quát giữa kiến trúc (crossarch) |
| T4 / T5 | Giải thích bằng SHAP (explain) |
| E5 | Mô phỏng cảnh báo và chặn (response) |
| T7 | Pipeline phát hiện sống |
| E9 | Mô hình phát hiện sống: mô hình theo tầm, điểm π, luật hợp nhất |
