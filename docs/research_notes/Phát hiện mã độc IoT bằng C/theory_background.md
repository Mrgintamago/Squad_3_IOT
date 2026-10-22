# Cơ sở lý thuyết: phát hiện mã độc IoT bằng học máy kết hợp XAI (CIC-YNU-IoTMal 2026)

Ghi chú phục vụ đồ án tốt nghiệp. Chỉ dùng nguồn hợp pháp hoặc truy cập mở. "Đã đọc" nghĩa là đã mở trang hoặc PDF để đối chiếu. "Kinh điển" nghĩa là tài liệu tham khảo chuẩn, trích theo URL mở chính thức, nhưng chưa đọc lại nội dung (cần kiểm tra số trang trước khi nộp bản cuối).

---

## Q1. CIC-YNU-IoTMal 2026: trang chính thức, cách thu thập, họ mã độc, đặc trưng, kết quả cơ sở

### Ý chính
Trang chính thức của UNB mô tả một bộ dữ liệu đa kiến trúc (ARM, MIPS, MIPSEL, x86). Mã độc lấy từ honeypot IoTPOT của YNU, còn mẫu lành tính được sinh bằng LLM. Mỗi mẫu được chạy trong sandbox QEMU/OpenWrt với ba bộ ghi: tshark (PCAP), strace (STRACE) và sar (SAR). Trang công bố số dòng và số đặc trưng theo từng kiến trúc nhưng **không có số liệu kết quả cơ sở (baseline)**. Bài báo đã đọc toàn văn ngày 2026-10-22 (bản PDF nhóm có); các điểm dùng được ghi ở mục "Bài báo" bên dưới.

### Dẫn chứng
- Trang chính thức: "CIC-YNU-IoTMal Dataset 2026" — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html) (đã đọc). Lưu ý: đường dẫn là `ynu-iot-2026`, còn `iotmal-2026.html` trả về 404.
- Trích dẫn theo đúng trang: S. Dadkhah, O. D. Okey, S. A. Maret, Y.-W. Lo, A. Firouzi, R. Kuki, T. Sasaki, K. Yoshioka, T. Ban, S. Ozawa, A. A. Ghorbani, "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior," *Information Systems* (2026): 102722 — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html). Trang không ghi DOI. DOI [10.1016/j.is.2026.102722](https://doi.org/10.1016/j.is.2026.102722) **đã xác minh** (2026-10-22): doi.org chuyển tới Elsevier PII `S0306437926000360` ([ScienceDirect](https://www.sciencedirect.com/science/article/pii/S0306437926000360)). Bài trả phí, nên trích DOI và dùng trang UNB làm mô tả mở.
- **Bài báo** (Information Systems 140 (2026) 102722; nhận 08/03/2026, đăng trực tuyến 06/04/2026). Đã đọc toàn văn; PDF **không** đưa lên git vì bản quyền Elsevier. Số trang theo PDF:
  - **Lý do chọn 4 chip (tr. 5):** mẫu lấy từ IoTPOT, thu trong 2023–2024 (Datasets E và F), gồm nhiều kiến trúc "such as ARM, PowerPC, and MIPS". Tác giả chỉ giữ "four of the most prevalent architectures in IoT ecosystems: MIPS, MIPSEL, ARM, and x86-32". Bài không đưa số liệu nào làm căn cứ cho chữ "most prevalent".
  - **Lọc mẫu theo chip (tr. 5; Algorithm 1 tr. 10):** lệnh `file` và script Python dùng `elftools` đọc header ELF. Mẫu không thuộc 4 chip bị bỏ.
  - **Lý do dùng QEMU + OpenWrt (tr. 7):** QEMU giả lập toàn hệ thống cho nhiều loại CPU; OpenWrt "provides transparency, filesystem write access, and broad architectural support" nên "closely approximate real-world IoT deployments". Bài **không** chạy thử trên thiết bị thật và không đo độ lệch giữa giả lập và phần cứng thật.
  - **Mẫu lành tính (tr. 8):** GPT-4.1-mini sinh chương trình C thuần chạy trên OpenWrt, biên dịch bằng toolchain OpenWrt của từng chip, hơn 3.000 chương trình mỗi chip. Prompt bắt chương trình gửi lưu lượng tới IP nội bộ (ví dụ 172.50.0.1, 172.50.0.2, 192.168.1.1) và tên miền ngoài (www.google.com, www.bing.com, example.com), có hoạt động đĩa, và chỉ dùng gói có sẵn trong firmware. Mục đích: lành tính cũng tốn tài nguyên và có mạng, để mô hình không phân biệt chỉ bằng độ lớn lưu lượng hay CPU.
  - **Bỏ mẫu chạy hỏng (tr. 8, mục 3.4.1):** thiếu 1 trong 3 file thì bỏ. Xem 5 dòng đầu của strace, có errno 38 (ENOSYS), `-1 EFAULT` hoặc `-1 EINTR` thì bỏ.
  - **Cửa sổ (tr. 9, mục 3.4.2):** strace dùng cửa sổ trượt 20 syscall, mỗi dòng là số lần gọi từng syscall trong 20 lần gọi gần nhất; **bỏ** thời điểm, tham số, mã trả về và thời gian thực thi. Pcap dùng công cụ `pcap2csv` của CICIoT2023 (Neto và cộng sự, *Sensors* 23(13):5941, 2023, tài liệu [9] của bài), cửa sổ 10 gói, thêm 36 đặc trưng (cờ điều khiển, độ dài gói lớn nhất...).
  - **Nhãn (tr. 9):** họ mã độc tra trên MalwareBazaar; lành tính gán `Benign`.
  - **Bài không ghi:** thời lượng chạy mỗi mẫu (dataset cho thấy ~120 s), cấu hình máy chủ, số máy ảo chạy song song, lý do image ARM là OpenWrt 18.06 còn 3 chip kia là snapshot 2025.
  - **Hướng phát triển (tr. 18):** đánh giá chéo kiến trúc, giảm ràng buộc tài nguyên, thêm mẫu và thêm kiến trúc. Nghĩa là bài chưa làm đánh giá chéo kiến trúc.
- Nguồn mã độc: honeypot IoTPOT. Khoảng 10.000 mẫu mã độc được thu thập và chạy thử. Mẫu lành tính sinh bằng mô hình ngôn ngữ lớn. Đơn vị phối hợp: CIC (UNB), Đại học Quốc gia Yokohama, NICT Nhật Bản, Đại học Kobe — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Sandbox: "CIC-YNU-IoTMal-Sandbox", một framework mã nguồn mở chạy mã độc trong máy ảo QEMU cài OpenWrt. Kiến trúc được nhận tự động từ header ELF, nhiều worker chạy song song, mỗi worker xử lý một mẫu. Mã nguồn: https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox. Dữ liệu: https://cicresearch.ca/CICDataset/Yokohama/ — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Bộ ghi cho mỗi mẫu: tshark trên card mạng ảo tap (PCAP), strace trong máy ảo có ghi thời điểm và thời lượng (STRACE), sar ghi CPU, bộ nhớ và I/O mỗi 1 giây (SAR) — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Các họ được liệt kê: Mirai, Bashlite (Gafgyt), DarkNexus, Rudedevil, Agent, Generic, Tsunami (bảy họ). Phần đóng góp lại ghi "tám loại mã độc", tức trang tự mâu thuẫn. Không có số mẫu theo từng họ. Có nhãn "Unknown", có thể bỏ — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Bảng 1 trên trang (số dòng / số đặc trưng):

| Kiến trúc | PCAP dòng (đặc trưng) | SAR dòng (đặc trưng) | STRACE dòng (đặc trưng) |
|---|---|---|---|
| ARM | 737,651 (40) | 645,518 (461) | 645,518 (461) |
| MIPS | 870,017 (40) | 430,540 (392) | 430,540 (392) |
| MIPSEL | 1,104,016 (40) | 516,679 (392) | 516,679 (392) |
| x86 | 455,641 (40) | 529,212 (409) | 529,212 (409) |

  Nguồn: [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html). SAR và STRACE có cùng số dòng và số đặc trưng ở mỗi kiến trúc, gợi ý rằng hai file được ghép theo từng cửa sổ thời gian.
- Tệp: mỗi kiến trúc một thư mục, gồm PCAP (parquet), SAR.parquet, STRACE.parquet và Readme.txt (thống kê mô tả), kèm một thư mục phụ chứa mã sinh mẫu — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Phần "đóng góp" của trang nhắc tới đặc trưng tĩnh (opcode, lời gọi API, CFG), nhưng danh sách tệp không có file tĩnh nào. Phần "Common questions" chứa nội dung không liên quan (phiên PQC, `ml_features.csv`), có vẻ là lỗi sao chép trên trang — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Một preprint liên quan trên Research Square, "Evaluation Pitfalls and Multimodal Baselines for the [dataset] IoT Malware Dataset" (rs-10427932), theo bản tóm tắt của công cụ tìm kiếm có 20.273 file thực thi trên bốn kiến trúc. Bài nói rằng chia train/test ngẫu nhiên theo dòng sẽ rò rỉ thông tin, vì các cửa sổ của cùng một file rơi vào cả train lẫn test. Khi chia theo từng file, 15,8% file tấn công không bị phát hiện, và con số lên tới 87,1% với các file ít hoạt động mạng, phần lớn là Mirai đang "ngủ" — [Research Square](https://www.researchsquare.com/article/rs-10427932). **Lưu ý:** trang tôi mở chỉ hiện tiêu đề, nên các con số này đến từ bản tóm tắt của công cụ tìm kiếm. Preprint chưa qua bình duyệt.

### Suy luận
- Với số đếm strace theo cửa sổ trượt, hãy chia nhóm theo từng file/mẫu, ví dụ `GroupKFold` hoặc `GroupShuffleSplit`. Chia theo dòng sẽ thổi phồng Accuracy/F1. Đây chính là bẫy "data snooping" mà Arp và cộng sự mô tả (Q4/Q7).
- 10.000 mã độc so với 20.273 file nhiều khả năng nghĩa là khoảng 10 nghìn mã độc cộng khoảng 10 nghìn file lành tính sinh bằng LLM. Chưa được xác nhận.

### Còn thiếu
- Đã có bài đầy đủ, nhưng chưa chép Bảng 5 (số mẫu theo họ) và Bảng 8 (kết quả cơ sở) vào ghi chú này.
- Bài mô tả cách tiền xử lý bằng lời, không công bố code chuyển log → parquet.

---

## Q2. Tổng quan IoT, các họ mã độc, con đường lây nhiễm, số liệu gần đây

### Ý chính
Botnet IoT bắt nguồn từ dòng Gafgyt/BASHLITE (dò mật khẩu Telnet) và dòng Kaiten/Tsunami (điều khiển qua IRC). Mirai (2016) biến việc dò mật khẩu Telnet thành dây chuyền và bị lộ mã nguồn, từ đó sinh ra rất nhiều biến thể. Sau đó là Mozi (P2P/DHT) và DarkNexus (12 kiến trúc). Số liệu năm 2025 cho thấy Mirai, Mozi và Gafgyt vẫn chiếm ưu thế, và các vụ DDoS kỷ lục đến từ botnet IoT (Aisuru, 29,7 Tbps).

### Dẫn chứng
**IoTPOT (nguồn mã độc của YNU)**
- Pa Pa, Suzuki, Yoshioka, Matsumoto, Kasama, Rossow, "IoTPOT: Analysing the Rise of IoT Compromises," USENIX WOOT '15. Bài ghi nhận số vụ tấn công qua Telnet vào thiết bị IoT tăng vọt từ 2014. IoTPOT ghép một lớp ngoài tương tác thấp với các sandbox phía sau tương tác cao (IoTBOX) cho nhiều kiến trúc CPU (ARM, MIPS, PPC…). Bài tìm thấy ít nhất 4 họ mã độc DDoS nhắm vào thiết bị Telnet, trong đó một họ nhắm tới 9 kiến trúc CPU — [USENIX WOOT'15](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa); [PDF của tác giả](https://christian-rossow.de/publications/iotpot-woot2015.pdf). Bản tạp chí (IPSJ JIP 2016) ghi ít nhất 5 họ — [J-STAGE](https://www.jstage.jst.go.jp/article/ipsjjip/24/3/24_522/_article).
- Một bản tóm tắt của YNU ghi nhận 900.000 vụ tấn công từ 150.000 thiết bị IoT trong tháng 4–7/2015 — [YNU Research PDF](https://www.ripo.ynu.ac.jp/topics/YNUResearch/YNUResearchen001_20161130.pdf).

**Mirai** (Antonakakis và cộng sự, USENIX Security 2017, tr. 1093–1110, truy cập mở) — [trang USENIX](https://www.usenix.org/conference/usenixsecurity17/technical-sessions/presentation/antonakakis); [PDF](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf) (đã đọc và trích văn bản):
- Lây lan: quét TCP SYN không giữ trạng thái tới các địa chỉ IPv4 giả ngẫu nhiên trên cổng Telnet TCP/23 và TCP/2323, bỏ qua một danh sách IP cấm viết cứng trong mã. Dò đăng nhập bằng 10 cặp tài khoản chọn ngẫu nhiên từ danh sách 62 cặp. Đăng nhập thành công được gửi về một máy chủ báo cáo, rồi một bộ nạp riêng mới lây nhiễm thiết bị.
- BASHLITE dùng 6 tên đăng nhập phổ biến và 14 mật khẩu. Từ điển 62 cặp của Mirai gần như bao trùm tập này và thêm các tài khoản riêng của router và thiết bị IoT. Mirai còn thêm khả năng quét nhanh không giữ trạng thái.
- Tăng trưởng: khoảng 65.000 thiết bị trong 20 giờ đầu. Ổn định ở mức 200.000–300.000 thiết bị nhiễm (9/2016), đỉnh khoảng 600.000 (cuối 11/2016), và khoảng 100.000 vào cuối 2/2017. Brazil, Colombia và **Việt Nam** chiếm 41,5% số thiết bị nhiễm (có ích cho đồ án ở Việt Nam).
- Mốc thời gian: Mirai xuất hiện ngày 01/08/2016. Krebs on Security bị tấn công hơn 600 Gbps. Các vụ tấn công OVH bắt đầu ngày 18/09/2016. Mã nguồn được công bố trên hackforums ngày 30/09/2016, dẫn tới nhiều biến thể cạnh tranh nhau. Vụ tấn công Dyn ngày 21/10/2016. Một biến thể khai thác CWMP (TR-069) đánh vào Deutsche Telekom ngày 26/11/2016.

**Gafgyt/BASHLITE**: dò tài khoản mặc định trên thiết bị Linux (như trên), theo [bài Mirai](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf). Đây là một trong hai botnet trong N-BaIoT — [arXiv 1805.03409](https://arxiv.org/abs/1805.03409).

**Tsunami/Kaiten**: bot DDoS điều khiển qua IRC, mã nguồn công khai và được tái sử dụng rộng rãi. Hỗ trợ tấn công SYN/ACK/UDP flood, shell từ xa và tự cập nhật. Một chiến dịch năm 2023 phát tán nó bằng cách dò mật khẩu theo từ điển trên máy chủ SSH Linux — [AhnLab ASEC](https://asec.ahnlab.com/en/54647/). Mục ELF_KAITEN của Trend Micro — [Trend Micro](https://trendmicro.com/vinfo/br/threat-encyclopedia/malware/elf_kaiten.sm).

**DarkNexus** (Bitdefender, 2020): tên lấy từ chuỗi UA "dark_NeXus_Qbot/4.0". Nó tái dùng một phần mã của Qbot và Mirai, nhưng các module lõi là mã mới. Được biên dịch cho 12 kiến trúc CPU, ra khoảng 30 phiên bản trong 3 tháng, dùng cơ chế "chấm điểm đe dọa" tiến trình để diệt mã độc đối thủ, và có ít nhất 1.372 bot — [Whitepaper Bitdefender (PDF)](https://www.bitdefender.com/files/News/CaseStudies/study/319/Bitdefender-PR-Whitepaper-DarkNexus-creat4349-en-EN-interactive.pdf); [SecurityWeek](https://www.securityweek.com/potent-darknexus-iot-botnet-emerges).

**Mozi** (P2P, dựa trên DHT): IBM X-Force ghi nhận Mozi chiếm khoảng 90% lưu lượng mạng IoT họ quan sát từ 10/2019 đến 6/2020. Số vụ tấn công IoT trong giai đoạn này cao hơn 400% so với tổng hai năm trước đó. Mozi lây chủ yếu qua chèn lệnh (command injection) — [IBM X-Force](https://www.ibm.com/think/x-force/botnet-attack-mozi-mozied-into-town).

**Số liệu gần đây (số liệu đo của hãng bảo mật, trích đúng như vậy)**
- Báo cáo Zscaler ThreatLabz 2025 Mobile, IoT & OT Threat Report (5/11/2025): Mirai chiếm khoảng 40% giao dịch mã độc IoT bị chặn, Mozi đã vượt Gafgyt lên vị trí thứ hai, và cả ba Mirai, Mozi, Gafgyt chiếm khoảng 75% payload độc hại IoT — [thông cáo Zscaler](https://ir.zscaler.com/node/15351).
- Báo cáo DDoS quý 3/2025 của Cloudflare: vụ tấn công UDP "rải thảm" kỷ lục 29,7 Tbps của botnet IoT Aisuru (ước tính 1–4 triệu máy nhiễm), 1.304 vụ tấn công siêu lưu lượng của Aisuru trong quý 3, và 8,3 triệu vụ DDoS bị chặn (+15% so với quý trước, +40% so với cùng kỳ) — [Blog Cloudflare](https://blog.cloudflare.com/ddos-threat-report-2025-q3/).
- Con số "mã độc IoT tăng 124%" được gán cho báo cáo SonicWall 2025 Cyber Threat Report. Các trang tổng hợp không thống nhất là số của năm 2024 hay 2025 — [StationX](https://app.stationx.net/articles/iot-security-statistics). **Không trích nếu chưa kiểm tra bản gốc của SonicWall.**

### Suy luận
- Mô hình đe dọa của IoT gồm: thiết bị yếu, tài khoản mặc định, nhiều kiến trúc CPU (ELF biên dịch chéo) và kiếm tiền bằng DDoS. Điều này là lý do cần bộ dữ liệu đa kiến trúc và đặc trưng động lấy từ sandbox.

### Còn thiếu
- Chưa đọc được nguồn gốc mở nào cho Rudedevil hay các nhãn "Agent"/"Generic". Nhiều khả năng đây là nhãn chung của hãng diệt virus (ví dụ AVClass), nhưng chỉ là suy đoán.

---

## Q3. Khảo sát các bộ dữ liệu công khai về mã độc / xâm nhập IoT

### Ý chính
Phần lớn bộ dữ liệu IoT công khai **chỉ có dữ liệu mạng** (N-BaIoT, IoT-23, Bot-IoT, CICIoT2023, MedBIoT, CICIoV2024 cho CAN bus). TON_IoT có thêm log hệ điều hành (atop trên Linux và perfmon trên Windows). CIC-YNU-IoTMal khác biệt vì ghép **dữ liệu mức máy (syscall từ strace và tài nguyên từ sar) với dữ liệu mạng trên 4 kiến trúc CPU**, với các file mã độc thật từ IoTPOT.

### Dẫn chứng (bảng so sánh)

| Bộ dữ liệu | Năm | Loại | Quy mô / nội dung | Nhãn | Link |
|---|---|---|---|---|---|
| N-BaIoT (Meidan và cộng sự, IEEE Pervasive Computing) | 2018 | Mạng (đặc trưng thống kê) | 7.062.606 mẫu, 9 thiết bị IoT thương mại, khoảng 115 đặc trưng | lành tính và 10 kiểu tấn công từ Mirai và BASHLITE | [UCI](https://archive.ics.uci.edu/dataset/442/detection+of+iot+botnet+attacks+n+baiot); [arXiv](https://arxiv.org/abs/1805.03409) |
| Bot-IoT (Koroniotis và cộng sự, FGCS 100:779-796) | 2019 | Mạng (mô phỏng) | >72 triệu bản ghi, 69,3 GB pcap, 16,7 GB CSV, tập con 5% khoảng 3 triệu | DDoS, DoS, quét OS/dịch vụ, keylogging, đánh cắp dữ liệu | [UNSW](https://research.unsw.edu.au/projects/bot-iot-dataset); [arXiv](https://arxiv.org/abs/1811.00701) |
| IoT-23 (Garcia, Parmisano, Erquiaga) | 2020 (thu 2018–19) | Mạng (pcap và luồng Zeek) | 23 lần ghi (20 độc hại, 3 lành tính), khoảng 21 GB | Benign, C&C, DDoS, PartOfAHorizontalPortScan, Okiru, Torii, Mirai… | [Stratosphere](https://www.stratosphereips.org/datasets-iot23); DOI 10.5281/zenodo.4743746 |
| TON_IoT (Moustafa) | 2019–2021 | Lai: dữ liệu cảm biến IoT, mạng, log OS Linux/Windows | hơn 10 cảm biến, pcap và Zeek, atop (Linux), perfmon (Windows) | DoS, DDoS, ransomware và các loại khác | [UNSW](https://research.unsw.edu.au/projects/toniot-datasets) |
| MedBIoT (Guerra-Manzanares và cộng sự, ICISSP) | 2020 | Mạng | 83 thiết bị thật và giả lập, mạng cỡ vừa | Mirai, BashLite, Torii (lây nhiễm, lan truyền, C&C) | [NAU](https://experts.nau.edu/en/publications/medbiot-generation-of-an-iot-botnet-dataset-in-a-medium-sized-iot/) |
| CICIoT2023 (Neto và cộng sự, Sensors 23(13):5941) | 2023 | Mạng | 105 thiết bị, 33 kiểu tấn công | 7 lớp: DDoS, DoS, Recon, Web, BruteForce, Spoofing, Mirai | [UNB](https://www.unb.ca/cic/datasets/iotdataset-2023.html); [MDPI](https://www.mdpi.com/1424-8220/23/13/5941) |
| CICIoV2024 (Neto và cộng sự, Internet of Things 101209) | 2024 | CAN bus trong xe | Ford 2019 với ECU thật; đặc trưng ID và DATA_0..7 | DoS và giả mạo (GAS, RPM, SPEED, STEERING_WHEEL) | [UNB](https://www.unb.ca/cic/datasets/iov-dataset-2024.html) |
| IoTPOT (YNU) | 2015– | Honeypot (Telnet), file mã độc | 900 nghìn vụ tấn công từ 150 nghìn thiết bị (4–7/2015) | họ mã độc | [USENIX WOOT](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa) |
| **CIC-YNU-IoTMal** | 2026 | **Lai máy và mạng, đa kiến trúc** | khoảng 10 nghìn mã độc cộng mẫu lành tính sinh bằng LLM; PCAP 40 đặc trưng, SAR/STRACE 392–461 đặc trưng | 7–8 họ | [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html) |

- Các khảo sát phê bình: N-BaIoT chỉ hỗ trợ phân loại nhị phân và có ít thiết bị nhiễm, còn IoT-23 bị chê là quá đơn giản. Xem khảo sát "Network Intrusion Datasets: A Survey, Limitations, and Recommendations" — [arXiv 2502.06688](https://arxiv.org/abs/2502.06688). Một khảo sát cũ hơn về bộ dữ liệu IDS — [arXiv 2110.00773](https://arxiv.org/abs/2110.00773).

### Suy luận
- Khoảng trống nên nêu trong đồ án: các bộ dữ liệu trước thiếu hành vi mức máy (syscall và tài nguyên) theo từng kiến trúc. CIC-YNU-IoTMal lấp khoảng trống này, đó là lý do chọn bộ dữ liệu.

### Còn thiếu
- Số bản ghi chính xác của MedBIoT và kích thước bản ghi của TON_IoT không có trên các trang đã đọc. TON_IoT trỏ tới thư mục "Description_stats_datasets" để xem các số này.

---

## Q4. Các loại đặc trưng: tĩnh, động và lai

### Ý chính
Đặc trưng tĩnh (header ELF, section, chuỗi ký tự, opcode, đồ thị CFG/lời gọi hàm, syscall được import) rẻ nhưng bị ảnh hưởng bởi khác biệt giữa các kiến trúc và bởi kỹ thuật nén, làm rối mã. Đặc trưng động (chuỗi syscall, lưu lượng mạng, tài nguyên CPU/bộ nhớ/I/O) nắm được hành vi bất kể tập lệnh, nhưng cần sandbox và có thể bỏ sót mẫu đang "ngủ". Đặc trưng lai kết hợp cả hai.

### Dẫn chứng
- "Feature-Oriented IoT Malware Analysis: Extraction, Classification, and Future Directions" phân nhóm các kỹ thuật phân tích mã độc IoT theo cách tiếp cận (tĩnh, động, lai và loại khác) và theo loại đặc trưng cùng cách xử lý — [arXiv 2509.03442](https://arxiv.org/abs/2509.03442).
- Một khảo sát học sâu về phân tích mã độc XIoT bao quát các công trình dùng đặc trưng ELF, opcode và đồ thị lời gọi hàm — [arXiv 2410.13894](https://arxiv.org/abs/2410.13894).
- Một khảo sát trên ICT Express 2020 (truy cập mở, DOAJ) cho rằng phương pháp tĩnh hiệu quả với vấn đề đa kiến trúc — [DOAJ](https://doaj.org/article/02336859a85441ffad7970739e4d0ff1).
- Một bài tổng quan JKSU-CIS 2022 (truy cập mở) bàn về công cụ phân tích tĩnh và động cho mã độc Linux và học máy trên đặc trưng rời rạc — [DOAJ](https://doaj.org/article/ec496e7691ec40aea5fad2284fc47122).
- Trích syscall tĩnh từ file ELF IoT trên Linux đạt F1 = 96,86% (preprint) — [Preprints.org 202407.0268](https://preprints.org/manuscript/202407.0268/v1).
- Chọn đặc trưng opcode lai cho mã độc IoT dạng ELF (MDPI *IoT* 7(1):24, 2026) — [MDPI PDF](https://mdpi-res.com/d_attachment/IoT/IoT-07-00024/article_deploy/IoT-07-00024.pdf).
- Các lớp động trong CIC-YNU-IoTMal: PCAP (thống kê luồng mạng), STRACE (syscall kèm thời điểm và thời lượng), SAR (CPU, bộ nhớ, I/O mỗi giây) — [UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html).
- Giới hạn khi mã độc né phân tích động: các mẫu Mirai đang "ngủ", ít hoạt động mạng, phần lớn bị bỏ sót (87,1% không phát hiện được khi chia theo file, preprint) — [Research Square](https://www.researchsquare.com/article/rs-10427932) (xem lưu ý ở Q1).

### Suy luận
- Số đếm syscall theo cửa sổ trượt là cách biểu diễn "túi syscall theo cửa sổ thời gian". Về mặt ý nghĩa thì không phụ thuộc kiến trúc, dù số hiệu syscall và ABI khác nhau theo từng tập lệnh. Điều này có thể giải thích vì sao số đặc trưng khác nhau theo kiến trúc (392–461).

### Còn thiếu
- Chưa tìm được nguồn mở nào giải thích vì sao số đặc trưng SAR/STRACE khác nhau giữa các kiến trúc.

---

## Q5. Phương pháp chọn và trích đặc trưng

### Ý chính
Có ba nhóm kinh điển: lọc (filter: phương sai, MI, χ², ANOVA-F), bao (wrapper: RFE, chọn tuần tự) và nhúng (embedded: độ quan trọng theo impurity hoặc gain của cây, L1/Lasso). Xếp hạng theo SHAP ngày càng được dùng như một lựa chọn nhất quán, không phụ thuộc mô hình, thay cho độ quan trọng theo impurity. Trích đặc trưng (khác với chọn đặc trưng) gồm PCA.

### Dẫn chứng
- Phân loại nền tảng gồm lọc, bao và nhúng: Guyon & Elisseeff, "An Introduction to Variable and Feature Selection," *JMLR* 3:1157–1182, 2003 (truy cập mở) — [JMLR](https://www.jmlr.org/papers/v3/guyon03a.html) (kinh điển).
- Nguồn gốc RFE (SVM-RFE): Guyon và cộng sự 2002, *Machine Learning* 46 — DOI [10.1023/A:1012487302797](https://doi.org/10.1023/A:1012487302797) (trả phí, kinh điển). Cài đặt trong scikit-learn: `VarianceThreshold`, `SelectKBest(mutual_info_classif / chi2 / f_classif)`, `RFE/RFECV`, `SelectFromModel` — [tài liệu scikit-learn](https://scikit-learn.org/stable/modules/feature_selection.html) (kinh điển).
- Độ quan trọng theo impurity bị lệch về phía các đặc trưng có nhiều giá trị khác nhau, nên ưu tiên permutation importance — [tài liệu scikit-learn](https://scikit-learn.org/stable/modules/permutation_importance.html) (kinh điển).
- Ứng dụng cho IoT:
  - Mutual information gộp cùng PCA và ANOVA-F để phát hiện botnet IoT trên N-BaIoT (Sensors 2022, CC BY) — [PMC8749651](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC8749651/).
  - Chọn tập con đặc trưng để phát hiện mã độc trên nền tảng IoT thông minh (Sensors 2021) — [PMC7919840](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC7919840/).
  - RFE với XGBoost cho mã độc IoT (ICOIACT 2024; chưa rõ có truy cập mở không) — [ITS Scholar](https://scholar.its.ac.id/en/publications/optimal-feature-set-analysis-for-enhanced-iot-malware-detection-w/).
  - Chọn đặc trưng theo MI-gain để đánh giá học máy phát hiện mã độc IoT khi thiếu dữ liệu và dữ liệu trôi dạt — [arXiv 2601.18736](https://arxiv.org/abs/2601.18736).
  - Chọn opcode lai cho mã độc IoT dạng ELF — [MDPI IoT 2026](https://mdpi-res.com/d_attachment/IoT/IoT-07-00024/article_deploy/IoT-07-00024.pdf).
- Dùng độ quan trọng toàn cục của SHAP (trung bình |SHAP|) để chọn đặc trưng: TreeSHAP cho giá trị đóng góp chính xác và nhất quán với các mô hình cây — [arXiv 1905.04610](https://arxiv.org/abs/1905.04610) (Lundberg và cộng sự, *Nature Machine Intelligence* 2:56–67, 2020, DOI 10.1038/s42256-019-0138-9; bản arXiv là bản mở hợp pháp).

### Suy luận
- Với 392–461 đặc trưng SAR/STRACE, một pipeline thực tế là: VarianceThreshold để bỏ các syscall không đổi, rồi lọc theo tương quan, rồi xếp hạng bằng MI hoặc cây/SHAP. Chỉ fit bước chọn đặc trưng **bên trong các fold train**, nếu không sẽ thành "test snooping" (Arp và cộng sự, Q7).

### Còn thiếu
- Chưa tìm được bài mở nào dùng SHAP để chọn đặc trưng riêng cho đặc trưng syscall theo cửa sổ của mã độc IoT.

---

## Q6. Các mô hình học máy / học sâu để phát hiện mã độc IoT

### Ý chính
Trên đặc trưng dạng bảng (các file SAR, STRACE và PCAP đều là dạng này), cây tăng cường gradient (XGBoost, LightGBM) và Random Forest thường ngang hoặc tốt hơn mạng sâu với chi phí thấp hơn nhiều. LSTM/CNN/Transformer có lợi khi đầu vào là chuỗi thô (chuỗi syscall hoặc chuỗi gói tin). Các benchmark ủng hộ việc dùng mô hình cây làm mốc so sánh mạnh và dùng LSTM làm mốc so sánh dạng chuỗi.

### Dẫn chứng (kinh điển, truy cập mở trừ khi ghi khác)
- Random Forest: Breiman, *Machine Learning* 45:5–32, 2001 — DOI [10.1023/A:1010933404324](https://doi.org/10.1023/A:1010933404324) (trả phí; PDF miễn phí của tác giả tại [Berkeley Stat](https://www.stat.berkeley.edu/~breiman/randomforest2001.pdf)).
- XGBoost: Chen & Guestrin, KDD 2016 — [arXiv 1603.02754](https://arxiv.org/abs/1603.02754).
- LightGBM: Ke và cộng sự, NeurIPS 2017 (GOSS và EFB) — [kỷ yếu NeurIPS](https://papers.nips.cc/paper/2017/hash/6449f44a102fde848669bdd9eb6b76fa-Abstract.html).
- LSTM: Hochreiter & Schmidhuber, *Neural Computation* 9(8), 1997 — DOI [10.1162/neco.1997.9.8.1735](https://doi.org/10.1162/neco.1997.9.8.1735) (trả phí; trích DOI).
- Cây so với học sâu trên dữ liệu bảng: Grinsztajn, Oyallon, Varoquaux, "Why do tree-based models still outperform deep learning on tabular data?", NeurIPS 2022 Datasets & Benchmarks — [arXiv 2207.08815](https://arxiv.org/abs/2207.08815). Shwartz-Ziv & Armon, "Tabular Data: Deep Learning is Not All You Need" (XGBoost tốt hơn các mô hình sâu được đề xuất) — [arXiv 2106.03253](https://arxiv.org/abs/2106.03253).
- Riêng cho IoT: N-BaIoT dùng autoencoder sâu cho từng thiết bị để phát hiện bất thường — [arXiv 1805.03409](https://arxiv.org/abs/1805.03409). Khảo sát học sâu cho mã độc XIoT (CNN, RNN/LSTM, GNN, Transformer) — [arXiv 2410.13894](https://arxiv.org/abs/2410.13894). Khảo sát mã độc IoT theo hướng đặc trưng — [arXiv 2509.03442](https://arxiv.org/abs/2509.03442).
- CNN-BiLSTM kèm SHAP cho mã độc IoT đạt accuracy tới 98,2% trên N-BaIoT và IoT-23 (hội nghị IEEE 2025; chưa rõ có truy cập mở không) — [kho Clark University](https://commons.clarku.edu/student_publications/67).
- Tổ hợp cây tăng cường và RF kèm SHAP trên N-BaIoT — [Frontiers in Big Data 2026](https://www.frontiersin.org/journals/big-data/articles/10.3389/fdata.2026.1811967/full) (truy cập mở).

### Suy luận
- Dự kiến XGBoost hoặc LightGBM sẽ tốt nhất trên dữ liệu bảng SAR/STRACE/PCAP. Muốn tận dụng thứ tự thời gian một cách công bằng thì cho LSTM chạy trên các cửa sổ liên tiếp của cùng một file. Cho LSTM chạy từng dòng trên các cửa sổ đã xáo trộn thì không được lợi gì từ chuỗi.

### Còn thiếu
- Không có benchmark mở nào riêng trên CIC-YNU-IoTMal (không truy cập được Bảng 8).

---

## Q7. AI giải thích được (SHAP, LIME) và XAI cho IDS / mã độc IoT

### Ý chính
SHAP (phân bổ đóng góp cộng tính theo giá trị Shapley, là cách duy nhất thỏa ba tính chất: đúng cục bộ, thiếu thì bằng 0, nhất quán) và LIME (mô hình tuyến tính thay thế cục bộ) là hai phương pháp XAI hậu kiểm phổ biến nhất. TreeSHAP tính SHAP chính xác trong thời gian đa thức cho RF, XGBoost và LightGBM. Nhiều bài IDS cho IoT dùng SHAP và LIME để chỉ ra đặc trưng mạng hay đặc trưng máy nào quyết định kết quả phát hiện.

### Dẫn chứng
- SHAP: Lundberg & Lee, "A Unified Approach to Interpreting Model Predictions," NeurIPS 2017. Bài hợp nhất LIME, DeepLIFT và các phương pháp khác dưới dạng phân bổ đóng góp cộng tính, và chứng minh giá trị Shapley là nghiệm duy nhất thỏa đúng cục bộ, thiếu thì bằng 0 và nhất quán. KernelSHAP không phụ thuộc mô hình — [kỷ yếu NeurIPS](https://papers.nips.cc/paper/2017/hash/8a20a8621978632d76c43dfd28b67767-Abstract.html); [arXiv 1705.07874](https://arxiv.org/abs/1705.07874) (kinh điển).
- TreeSHAP: Lundberg và cộng sự, "From local explanations to global understanding with explainable AI for trees," *Nature Machine Intelligence* 2020. Cho SHAP chính xác với mô hình cây trong thời gian đa thức, kèm giá trị tương tác SHAP và biểu đồ tổng hợp toàn cục — [arXiv 1905.04610](https://arxiv.org/abs/1905.04610) (bản preprint mở của DOI 10.1038/s42256-019-0138-9).
- LIME: Ribeiro, Singh, Guestrin, "'Why Should I Trust You?': Explaining the Predictions of Any Classifier," KDD 2016. Fit một mô hình thay thế dễ hiểu quanh một mẫu đã bị làm nhiễu — [arXiv 1602.04938](https://arxiv.org/abs/1602.04938) (kinh điển).
- XAI trong IDS cho IoT:
  - Khảo sát IDS dựa trên XAI cho Công nghiệp 5.0 — [arXiv 2408.03335](https://arxiv.org/abs/2408.03335).
  - SHAP và LIME trên DT và LR để phát hiện xâm nhập IoT (kho truy cập mở BCU) — [BCU PDF](https://www.open-access.bcu.ac.uk/16619/1/1-s2.0-S2542660525002288-main.pdf).
  - IDS IIoT dùng SHAP và LIME trên WUSTL-IIoT-2021 (ICHORA 2025) — [ATU truy cập mở](https://openaccess.atu.edu.tr/items/f0a49722-bc89-4ba4-a1e2-91e2bdb5ba44/full).
  - CNN-BiLSTM kèm SHAP cho mã độc IoT, SHAP làm nổi bật các thống kê lưu lượng và độ biến động theo thời gian — [Clark](https://commons.clarku.edu/student_publications/67).
- Bẫy: Arp và cộng sự liệt kê "tương quan giả" và "data snooping" trong 10 bẫy khi dùng học máy cho bảo mật (xem xét 30 bài ở hội nghị hàng đầu). Phần giải thích giúp lộ ra các yếu tố giả — [arXiv 2010.09470](https://arxiv.org/abs/2010.09470); [USENIX Security 2022](https://usenix.org/conference/usenixsecurity22/presentation/arp).

### Suy luận
- Dùng TreeSHAP (`shap.TreeExplainer`) cho RF, XGBoost và LightGBM. Dùng DeepSHAP/GradientSHAP hoặc KernelSHAP trên một mẫu con cho LSTM. Báo cáo cả biểu đồ toàn cục (beeswarm/bar) và cục bộ (waterfall), và so sánh các đặc trưng đứng đầu giữa các kiến trúc.

### Còn thiếu
- Chưa tìm được bài mở nào dùng SHAP cho đặc trưng strace theo cửa sổ hoặc đặc trưng sar của mã độc IoT. Đây có thể là điểm mới của đồ án (chưa kiểm tra hết).

---

## Q8. Chỉ số đánh giá khi dữ liệu mất cân bằng

### Ý chính
Accuracy gây hiểu lầm khi các lớp mất cân bằng, như mã độc so với lành tính hay nhãn theo họ. Hãy báo cáo Precision, Recall và F1 theo từng lớp với trung bình **macro**, và **MCC**, chỉ số dùng cả bốn ô của ma trận nhầm lẫn và chỉ cao khi bộ phân loại làm tốt cả hai lớp. Dùng cách chia theo nhóm, không rò rỉ.

### Dẫn chứng
- Chicco & Jurman, "The advantages of the Matthews correlation coefficient (MCC) over F1 score and accuracy in binary classification evaluation," *BMC Genomics* 21:6, 2020 (truy cập mở). MCC chỉ cao khi dự đoán tốt ở cả bốn ô của ma trận nhầm lẫn, trong khi accuracy và F1 có thể lạc quan quá mức khi dữ liệu mất cân bằng — [BMC Genomics](https://bmcgenomics.biomedcentral.com/articles/10.1186/s12864-019-6413-7); DOI 10.1186/s12864-019-6413-7 (kinh điển).
- Công thức: Precision = TP/(TP+FP), Recall = TP/(TP+FN), F1 = 2PR/(P+R), MCC = (TP·TN − FP·FN)/√((TP+FP)(TP+FN)(TN+FP)(TN+FN)), khoảng giá trị [−1, 1]. MCC nhiều lớp (R_K của Gorodkin) có sẵn trong `matthews_corrcoef` của scikit-learn — [tài liệu scikit-learn](https://scikit-learn.org/stable/modules/model_evaluation.html#matthews-correlation-coefficient) (kinh điển).
- Đường PR cho nhiều thông tin hơn ROC khi dữ liệu mất cân bằng: Saito & Rehmsmeier, *PLoS ONE* 2015 — [PLoS ONE](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0118432) (kinh điển).
- Các bẫy của Arp và cộng sự gồm dùng thước đo không phù hợp và ngụy biện tỷ lệ nền (P7, P8) cùng data snooping. Data snooping gồm test snooping (tinh chỉnh trên tập test), temporal snooping (dùng dữ liệu tương lai) và selective snooping (làm sạch bằng thống kê của toàn bộ dữ liệu) — [arXiv 2010.09470](https://arxiv.org/abs/2010.09470).
- Chia ngẫu nhiên theo dòng trên CIC-YNU-IoTMal làm rò rỉ file giữa train và test. Khi chia theo từng file, tỷ lệ bỏ sót lộ ra là 15,8% (preprint) — [Research Square](https://www.researchsquare.com/article/rs-10427932).

### Suy luận
- Để bàn về "thiên lệch của bộ dữ liệu", hãy báo cáo macro-F1 và MCC theo từng kiến trúc. Cũng nên thử chuyển giao giữa các kiến trúc (train trên ARM, test trên MIPS) như một phép thử độ bền.

### Còn thiếu
- Chưa biết bài của CIC chọn chỉ số nào và lấy trung bình kiểu gì (Bảng 8).
