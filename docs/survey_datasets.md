# Khảo sát các bộ dữ liệu IoT công khai

Đáp ứng yêu cầu đề tài: "Khảo sát các bộ dữ liệu IoT công khai". Tra cứu ngày 2026-11-20.
Cột **Nguồn kiểm chứng** ghi rõ thông tin lấy từ trang nào. Ô đánh dấu `(*)` là kiến thức nền của người viết, chưa được trang tra cứu xác nhận, cần đối chiếu bài gốc trước khi đưa vào báo cáo cuối.

## 1. Bảng so sánh

| Bộ dữ liệu | Loại dữ liệu | Đối tượng | Quy mô / ghi chú | Dùng cho |
|---|---|---|---|---|
| **CIC-YNU-IoTMal 2026** (đề tài dùng) | Hành vi thực thi: **PCAP + STRACE + SAR**, thêm đặc trưng tĩnh | Mẫu mã độc ELF chạy trong sandbox, 4 kiến trúc: ARM, MIPS, MIPSEL, x86 | ~10.000 mẫu từ IoTPOT, nhãn họ mã độc (Mirai, Gafgyt, DarkNexus...). Ví dụ ARM: 737.651 bản ghi PCAP (40 đặc trưng), 645.518 bản ghi SAR và STRACE (461 đặc trưng) | Phân loại họ mã độc theo hành vi |
| **IoT-23** | Luồng mạng (PCAP + log Zeek) | 23 lần bắt gói tin, gồm lưu lượng mã độc và lành tính của thiết bị IoT | Stratosphere Lab, 2018–2019 | Phát hiện botnet qua mạng |
| **N-BaIoT** | Đặc trưng thống kê lưu lượng mạng | 9 thiết bị IoT thương mại bị Mirai và BASHLITE tấn công | Chỉ hai họ botnet | Phát hiện bất thường theo thiết bị |
| **Bot-IoT** | Lưu lượng mạng | Môi trường giả lập; DDoS, DoS, đánh cắp dữ liệu, quét; 5 thiết bị | Nguồn khác nhau ghi giả lập hoặc thật, cần xác nhận | Phát hiện tấn công mạng |
| **TON_IoT** | Telemetry IoT + lưu lượng mạng + log hệ điều hành | Mạng IoT/IIoT nhiều lớp | Có cả log hệ điều hành, gần SAR/STRACE hơn các bộ trên | Phát hiện xâm nhập đa nguồn |
| **CICIoT2023** | Lưu lượng mạng (PCAP + đặc trưng luồng) | 33 loại tấn công, 7 lớp (DDoS, DoS, Recon, Web, Brute Force, Spoofing, Mirai) trên 105 thiết bị IoT | Tấn công do thiết bị IoT thực hiện lên thiết bị IoT khác | Phát hiện tấn công mạng |
| **IoT-BDA** (IEEE DataPort) | Mẫu ELF + system call + PCAP | 4.077 mẫu botnet IoT thu bằng honeypot | Cần đăng nhập để tải | Phân tích botnet động |

## 2. Nhận xét: vì sao chọn CIC-YNU-IoTMal 2026

1. **Đa nguồn hành vi.** Các bộ IoT-23, N-BaIoT, Bot-IoT, CICIoT2023 chỉ có lưu lượng mạng. Đề tài cần nhìn vào hành vi thực thi (system call, tài nguyên), nên phải dùng bộ có STRACE và SAR.
2. **Đa kiến trúc CPU.** Có 4 kiến trúc, cho phép kiểm thử chéo kiến trúc (leave-one-architecture-out). Các bộ khác không có chiều này.
3. **Có nhãn họ mã độc**, không chỉ nhãn tấn công hoặc nhị phân.
4. **Khớp bài toán triển khai trên thiết bị biên:** đặc trưng pcap quan sát được tại router, đặc trưng strace/sar do thiết bị gửi lên.

## 3. Hạn chế của bộ đã chọn (cần nêu trong báo cáo)

- Bài báo đi kèm đã nộp ở Expert Systems with Applications năm 2026, **chưa chắc đã qua phản biện**.
- Benign thu thập 01/2026, mã độc thu thập 2025: có nguy cơ mô hình học "đợt thu thập" (xem E0 trong `docs/offline_pipeline_specs.md`).
- Dữ liệu ARM bị trùng nhiều và bản ghi ngắn, làm tổng quát hóa sang ARM kém.
- Các họ hiếm (Tsunami, Agent, Rudedevil) quá ít mẫu.
- Không có bộ nào khác cùng dạng (PCAP + STRACE + SAR, 4 kiến trúc) để đối chiếu chéo.

## 4. Còn cần làm

- Đối chiếu các ô `(*)` và năm phát hành, số mẫu của IoT-23, N-BaIoT, Bot-IoT, TON_IoT, CICIoT2023 với bài gốc.
- Kiểm tra giấy phép và điều kiện tải của IoT-BDA.
- Có thể thêm hai bộ để so sánh: bộ opcode + strace đa kiến trúc (Đại học Queen's Belfast) và bộ 5.169 tệp nhị phân của Souza và Batista (2025). Chưa xác nhận được liên kết tải.

## Nguồn

- [CIC-YNU-IoTMal 2026 (UNB)](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- [IoT-23 (Stratosphere Lab)](https://mcfp.felk.cvut.cz/publicDatasets/IoT-23-Dataset/)
- [So sánh bộ dữ liệu IoT, PeerJ CS 2025, Table 2](https://pmc.ncbi.nlm.nih.gov/articles/PMC12192925/table/table-2)
- [Sensors 2023, 23(13), 5941](https://www.mdpi.com/1424-8220/23/13/5941/html)
- [IoT-BDA Botnet Analysis Dataset](https://ieee-dataport.org/open-access/iot-bda-botnet-analysis-dataset)
- [Benchmarking ML for IoT malware under data scarcity and drift (arXiv 2601.18736)](https://arxiv.org/pdf/2601.18736)
