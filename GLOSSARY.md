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
Một mẫu chạy một lần trên một máy IoT. Lần chạy bắt đầu khi strace bắt đầu ghi và kết thúc khi dừng ghi. Trong dataset mỗi Hash có đúng một lần chạy, nên khi nói về dataset dùng "Hash"; "lần chạy" dùng cho sandbox.
_Tránh_: lượt

**Dòng** (row):
Một dòng của tệp parquet (dữ liệu thô), ví dụ một cửa sổ strace. Đầu vào mô hình gọi là vector đặc trưng của một Hash.

**Cột** (column):
Cột của tệp thô, ví dụ `Call_socket`.
_Tránh_: đặc trưng (cho cột thô)

**Đặc trưng** (feature):
Cột của bảng đầu vào sau khi tổng hợp mean / std / max, ví dụ `strace_sem_socket_mean`.
_Tránh_: cột (cho đặc trưng)

**Chuẩn hóa tên cột lời gọi hệ thống**:
Quy biến thể tên của cùng một lời gọi về một tên chung (cắt tiền tố / hậu tố theo mẫu, bảng bí danh), cộng số đếm khi một kiến trúc có nhiều biến thể.
_Tránh_: gộp, gom, parsing, tái phân loại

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

**Báo động** (alarm):
Quyết định của hệ thống khi r ≤ α.
_Tránh_: cảnh báo (khi nói về quyết định của hệ thống)

**Lối tắt** (shortcut):
Tín hiệu giúp mô hình đúng nhưng không phải hành vi mã độc. Ví dụ: lành tính và mã độc được thu ở hai thời kỳ khác nhau.
_Tránh_: rò rỉ (rò rỉ là khái niệm khác)

**Rò rỉ** (leakage):
Thông tin của validation hoặc test đi vào bước học hoặc bước chọn.
_Tránh_: lối tắt

**Mốc quan sát** (checkpoint):
Lượng dữ liệu đã biết của một lần chạy: N lời gọi hệ thống đầu, T giây sar đầu, hoặc N cửa sổ pcap đầu.
_Tránh_: tầm, horizon

**TTD** (time to detection):
Thời gian từ lúc mẫu bắt đầu chạy tới báo động đúng đầu tiên. Đơn vị là giây. Khi dữ liệu không có giờ, đơn vị là số syscall hoặc số cửa sổ.

**FPR theo lần chạy**:
Tỉ lệ lần chạy lành tính có ít nhất một báo động.
_Tránh_: FPR (khi không nói rõ theo lần chạy hay theo cửa sổ)

## Phát hiện sống

**Phát hiện trực tuyến** (online detection):
Mô hình chấm dữ liệu ngay khi dữ liệu tới, trong lúc mẫu đang chạy. Mô hình vẫn huấn luyện ngoại tuyến.
_Tránh_: phát hiện sống, online, realtime (khi nói về mô hình), thời gian thực cứng

**Phát hiện ngoại tuyến** (offline detection):
Huấn luyện và đánh giá trên dữ liệu đã thu xong của cả lần chạy.

**Mô hình theo mốc**:
Một mô hình học trên dữ liệu của đúng một mốc quan sát. Gọi tên pcap-1 … pcap-50, strace-1 … strace-1000.

**Xác suất Mirai** (p):
Xác suất lớp Mirai do mô hình cho ra ở một lần chấm.
_Tránh_: điểm, điểm lành tính

**Tập hiệu chỉnh** (calibration set):
Các mẫu lành tính của tập kiểm định, được chính mô hình đang xét chấm sẵn một lần; dùng để tính tỉ lệ vượt.
_Tránh_: tập tham chiếu

**Tỉ lệ vượt** (r):
r = (1 + b) / (1 + n), b là số mẫu trong tập hiệu chỉnh được cùng mô hình chấm xác suất ≥ p. Là tỉ lệ mẫu lành tính (kể cả mẫu đang xét) bị chấm cao bằng hoặc hơn. Không phải xác suất là mã độc. Trong conformal prediction gọi là giá trị p thực nghiệm.
_Tránh_: độ hiếm, điểm π, điểm hiếm, π

**α**:
Ngưỡng của tỉ lệ vượt r. Báo động khi r ≤ α. Mỗi luật hợp nhất có một α, chọn trên validation.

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
