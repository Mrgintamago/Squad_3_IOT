# Kiến trúc biên / gateway / lai / học liên kết để phát hiện mã độc IoT (Mirai)

Phạm vi: các kiến trúc hệ thống đã công bố chia việc giữa thiết bị IoT, biên/gateway và cloud, để so với thiết kế chạy trên thiết bị của dự án (QEMU ARM/MIPS OpenWrt, LightGBM, phần suy luận viết lại bằng C/C++, giải thích bằng SHAP; CIC-YNU-IoTMal 2026 gồm strace + sar + pcap).

Ghi chú về truy cập nguồn: số liệu của Kitsune, N-BaIoT và DÏoT lấy từ toàn văn preprint arXiv của tác giả (đã trích văn bản PDF và đọc). Bài "Edge-Based IDS" trên ACM TMIS phải trả phí, nên chỉ dùng tóm tắt (qua Crossref). Bài Raspberry Pi/SHAP trên MDPI IoT trả về HTTP 403, nên chỉ có đoạn trích tìm kiếm và có đánh dấu như vậy.

## Q0. Các kiến trúc ứng viên: thành phần, cái gì chạy ở đâu, dữ liệu qua mạng, độ trễ, chi phí, quyền riêng tư, độ phù hợp

### Ý chính
Có sáu mẫu kiến trúc đã công bố hữu ích để so sánh:
- (A) NIDS trên gateway/cầu nối với học không giám sát trực tuyến (Kitsune).
- (B) Autoencoder riêng cho từng thiết bị, lấy dữ liệu từ cổng mirror của switch (N-BaIoT).
- (C) Bộ phát hiện trên gateway kèm tổng hợp học liên kết trên cloud (DÏoT).
- (D) IDS trên máy chia việc giữa thiết bị và biên, dùng syscall và dữ liệu tiến trình (E-Spion / Edge-Based IDS của Mudgerikar và cộng sự).
- (E) IDS trên router có mô hình được dịch sang C (IoTSHIELD), gần nhất với mục tiêu "suy luận bằng C/C++" của dự án.
- (F) Kết hợp đa dữ liệu pcap và sar tại gateway trên CIC-YNU-IoTMal (luận văn AAU), công trình duy nhất tìm thấy dùng cùng bộ dữ liệu.

Không cái nào chạy bộ phát hiện ngay bên trong thiết bị bị nhiễm. Tất cả đều đặt nó trên một gateway hoặc biên đáng tin, hoặc chia việc cho cả hai.

### Dẫn chứng

**A. Kitsune: NIDS trên gateway/router với học không giám sát trực tuyến (NDSS 2018)**
- Trích dẫn: Y. Mirsky, T. Doitshman, Y. Elovici, A. Shabtai, "Kitsune: An Ensemble of Autoencoders for Online Network Intrusion Detection," NDSS 2018. arXiv:1802.09089 — [arXiv](https://arxiv.org/abs/1802.09089)
- Pipeline: bắt gói tin, rồi Bộ trích đặc trưng dùng thống kê tăng dần có suy giảm theo từng kênh, rồi Bộ ánh xạ đặc trưng gom đặc trưng thành các nhóm nhỏ, rồi KitNET (một tổ hợp autoencoder nhỏ, RMSE của chúng đưa vào một autoencoder đầu ra), rồi điểm bất thường và ngưỡng. Khi train chỉ giữ một mẫu trong bộ nhớ. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Đặc trưng: 23 thống kê mỗi cửa sổ thời gian trên 5 cửa sổ có suy giảm (100 ms, 500 ms, 1,5 s, 10 s, 1 phút), tổng cộng 115 đặc trưng. Các thống kê lưu trong bảng băm, chi phí cập nhật O(1). — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Vị trí: thiết kế cho "router mạng đơn giản" không có GPU. Khi đánh giá, một Raspberry Pi 3B được đặt nối tiếp làm cầu nối mạng vật lý (nghe lén chủ động bằng bộ chuyển USB-Ethernet). — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Thông lượng: benchmark viết bằng C++ với n = 198 đặc trưng trên một nhân. Với một autoencoder, Pi xử lý khoảng 1.000 gói/s và máy ảo trên PC khoảng 7.500. Với 35 autoencoder con số lên khoảng 5.400 trên Pi và 37.300 trên máy ảo. Tổ hợp cũng giảm độ dao động thời gian xử lý. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Bộ nhớ: trong bản C++, khoảng 1 MB RAM chứa thống kê cho chừng 1.000 liên kết mạng (5 cửa sổ có suy giảm mỗi liên kết). Tác giả cảnh báo tấn công flood IP ngẫu nhiên có thể làm cạn bộ nhớ của bộ trích đặc trưng, nên phải giới hạn số thống kê được lưu. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Mirai: đánh giá trên mạng Wi-Fi gồm 9 thiết bị IoT và 3 PC, với một camera bị nhiễm mẫu Mirai thật. Kitsune đạt EER tốt hơn GMM ngoại tuyến trên bộ dữ liệu Mirai, cùng các bộ khác. — [arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Dữ liệu gửi qua mạng: không gì ra khỏi gateway. Phát hiện tại chỗ, chỉ cảnh báo đi ra ngoài.
- Quyền riêng tư: cao. Không có dữ liệu thô nào ra khỏi router, và không cần đọc nội dung gói vì đặc trưng là thống kê.

**B. N-BaIoT: autoencoder sâu riêng cho từng thiết bị, dựa trên mạng (IEEE Pervasive Computing 2018)**
- Trích dẫn: Y. Meidan, M. Bohadana, Y. Mathov, Y. Mirsky, D. Breitenbacher, A. Shabtai, Y. Elovici, "N-BaIoT: Network-based Detection of IoT Botnet Attacks Using Deep Autoencoders," IEEE Pervasive Computing 17(3), 2018. DOI 10.1109/MPRV.2018.03367731. Preprint arXiv:1805.03409 — [arXiv](https://arxiv.org/abs/1805.03409)
- Pipeline: (1) pcap bắt qua port mirroring trên switch mang lưu lượng của tổ chức, (2) cùng 115 thống kê kiểu Kitsune cho mỗi gói (IP máy, MAC-IP, kênh, socket; nhiều cửa sổ thời gian), (3) mỗi thiết bị một autoencoder sâu chỉ train trên lưu lượng lành tính, (4) giám sát liên tục. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Mô hình: các lớp mã hóa bằng 75/50/33/25% kích thước đầu vào và bộ giải mã đối xứng, viết bằng Keras. Ngưỡng là trung bình + độ lệch chuẩn của MSE trên một tập tối ưu lành tính. Quyết định là bỏ phiếu đa số trên cửa sổ ws, chọn là cửa sổ nhỏ nhất cho FPR 0% trên tập tối ưu. Quyết định theo từng mẫu đơn lẻ cho 5-7% báo động nhầm. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Kết quả: 9 thiết bị thương mại nhiễm Mirai và BASHLITE. TPR 100% và FPR trung bình 0,007±0,01, so với SVM 0,026, Isolation Forest 0,027 và LOF 0,086. Thời gian phát hiện 174±212 ms. — [arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Chạy ở đâu: một bộ giám sát trung tâm trên cổng mirror của switch, tức một máy chủ biên trong LAN doanh nghiệp. Không chạy trên thiết bị.
- Dữ liệu qua mạng: một bản sao đầy đủ lưu lượng được mirror tới bộ giám sát. Tốn băng thông nhưng nằm trong LAN.

**C. DÏoT: phát hiện tại gateway kèm học liên kết trên cloud (ICDCS 2019)**
- Trích dẫn: T. D. Nguyen, S. Marchal, M. Miettinen, H. Fereidooni, N. Asokan, A.-R. Sadeghi, "DÏoT: A Federated Self-learning Anomaly Detection System for IoT," IEEE ICDCS 2019. arXiv:1804.07474 — [arXiv](https://arxiv.org/abs/1804.07474)
- Thành phần:
  - **Security Gateway** (gateway truy cập Wi-Fi/Ethernet tại chỗ). Nhận diện loại thiết bị bằng AuDI, giám sát lưu lượng và chạy phát hiện bất thường.
  - **IoT Security Service** (nhà cung cấp cloud). Giữ kho mô hình riêng theo loại thiết bị và tổng hợp các bản cập nhật từ gateway. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Lý do chọn vị trí: "giám sát trên thiết bị hiếm khi khả thi", nên giám sát ở gateway. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Pipeline: gói tin được ánh xạ thành ký hiệu, rồi một GRU (3×128 nút ẩn, nhìn lùi k = 20) dự đoán xác suất ký hiệu tiếp theo. Một cửa sổ các gói xác suất thấp liên tiếp kích hoạt báo động. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Vòng học liên kết: gateway xin mô hình cho loại thiết bị của mình, train tại chỗ (17 epoch), và gửi trọng số lên dịch vụ. Dịch vụ lấy trung bình kiểu FedAvg, có trọng số theo số mẫu (McMahan và cộng sự), qua 3 vòng, rồi đẩy mô hình chung về. Cài bằng Flask/socket.io và Keras. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Kết quả: hơn 30 thiết bị, bộ dữ liệu tấn công Mirai. TPR 95,6% và 0 báo động nhầm trong một tuần triển khai thật trong nhà thông minh (14 thiết bị). Thời gian phát hiện trung bình 257±194 ms. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Chi phí: 0,592 ms mỗi lần dự đoán gói trên CPU laptop (i7-4600) và 0,081 ms trên GPU máy bàn, chưa tối ưu. Gateway mẫu là một laptop Kali chạy hostapd và tcpdump, không phải phần cứng router. — [arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Dữ liệu gửi qua mạng: chỉ trọng số mô hình, không có lưu lượng thô nào ra khỏi nhà.

**D. IDS trên máy chia việc thiết bị-biên, dùng syscall và tham số tiến trình (E-Spion, AsiaCCS 2019; Edge-Based IDS, ACM TMIS 2020)**
- Trích dẫn: A. Mudgerikar, P. Sharma, E. Bertino, "E-Spion: A System-Level Intrusion Detection System for IoT Devices," AsiaCCS 2019, tr. 493-500 — [DBLP](https://dblp.dagstuhl.de/pid/189/9270.html). A. Mudgerikar, P. Sharma, E. Bertino, "Edge-Based Intrusion Detection for IoT devices," ACM TMIS 11(4), 2020, DOI 10.1145/3382159 — [Crossref](https://api.crossref.org/works/10.1145%2F3382159) (trả phí, chỉ có tóm tắt)
- Thiết kế theo tóm tắt: mỗi thiết bị được lập hồ sơ theo hành vi bằng tham số tiến trình đang chạy và syscall, và các bất thường bị gắn cờ. "Thiết kế dạng module và chia việc thiết bị-biên" giữ chi phí trên thiết bị IoT ở mức tối thiểu. Đánh giá trên 3.973 mẫu mã độc IoT truyền thống và 8 loại tấn công không dùng file. — [Crossref](https://api.crossref.org/works/10.1145%2F3382159)
- KHÔNG lấy được số liệu định lượng về chi phí và độ trễ (do phải trả phí). Xem mục Còn thiếu.
- Đây là mẫu đã công bố gần nhất với "tác tử gọn nhẹ trên thiết bị (strace + sar) → đặc trưng → mô hình ở biên".

**E. IoTSHIELD: IDS trên router với Random Forest dịch sang C (SBSeg 2026, tóm tắt mở rộng)**
- Trích dẫn: M. R. Guimarães, D. M. Mascarenhas, "IoTSHIELD: Sistema de Detecção de Intrusão contra Botnets para Roteadores e Dispositivos de Borda," SBSeg 2026 (Anais Estendidos, WTICG) — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Pipeline:
  - Ngoại tuyến bằng Python: pcap được biến thành luồng hai chiều bằng Scapy, rồi 17 đặc trưng hành vi của luồng (thời lượng, PIAT, số gói SYN, tỷ lệ vào/ra, số luồng đồng thời, is_discovery_protocol), rồi Random Forest.
  - Mô hình được dịch sang C thuần bằng **m2cgen**, nên router không cần thư viện ngoài.
  - Trên router, libpcap bắt lưu lượng trực tiếp, mô hình C chấm điểm từng luồng, và ngưỡng 0,6 kích hoạt chặn bằng firewall. — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Testbed: 5 container Docker (router, máy chủ C&C, 2 bot Mirai và một máy chủ web nạn nhân), router bị giới hạn tài nguyên để giả lập router gia đình (một nhân 1,15 GHz, RAM 128 MB). — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Kết quả: hơn 578 nghìn gói/s trên phần cứng một nhân giả lập, và 36,8 MB RAM (theo bản tóm tắt khi tải trang). Độ trễ suy luận giảm từ mức bị Python giới hạn xuống "dưới micro giây" sau khi dịch sang C. Trên 318 nghìn luồng, accuracy và F1 là 99,94%, với FP 133 trên 159.105 luồng lành tính (0,08%). Cuộc tấn công SYN flood Mirai 60 giây bị chặn ngay sau khi bắt đầu. — [PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Lưu ý: đây là bài hội thảo sinh viên cỡ 2 trang, dữ liệu train trộn lưu lượng lành tính của CICIDS-2017 với bản ghi Mirai của IoT-23, nên điểm gần như tuyệt đối cần đọc thận trọng.

**F. Kết hợp đa dữ liệu tại gateway trên CIC-YNU-IoTMal (luận văn thạc sĩ AAU 2026)**
- Trích dẫn: R. Thapa, K. Rai, "AI-Based Intrusion Detection for IoT Networks," luận văn thạc sĩ, Đại học Aalborg, 2026 — [AAU projekter](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Dùng PCAP và SAR của CIC-YNU-IoTMal với "kết hợp đa dữ liệu theo dòng". Random Forest đạt F1-macro 0,9766, so với 0,4636 khi chỉ dùng đặc trưng mạng. Kết hợp ở mức thô "làm hại khả năng phát hiện lớp thiểu số". Gafgyt và Mirai vẫn bị nhầm với nhau. Một chuỗi phản ứng leo thang (ghi log, cảnh báo, chặn, cách ly) chạy tại gateway IoT, với ngưỡng điều chỉnh theo phản hồi, cô lập được 99,6% và 0 FP trên lưu lượng lành tính. — [AAU projekter](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Lưu ý: trang tóm tắt ghi là do AI sinh ra từ toàn văn, nên cần kiểm tra lại với PDF. Chưa qua bình duyệt. Trang không báo cáo độ trễ và XAI.

**Các mẫu lai khác đã thấy, chưa kiểm tra kỹ**
- SIMBIoTA (BME CrySyS): máy chủ phía sau tính một CSDL chữ ký băm tương tự, thiết bị tải về và phát hiện tại chỗ. Tác giả đang nghiên cứu phát hiện lai tại chỗ, thỉnh thoảng gửi việc về máy chủ (SIMBIoTA-Cloud). — [Trang luận văn BME](https://www.hit.bme.hu/edu/thesis/data?id=20580)
- MADEA: giám sát mạng gắn cờ thiết bị đáng ngờ và chứng thực từ xa xác nhận mã độc. Con số TPR 100% và FPR 1,2% chỉ đến từ một trang review bên thứ ba và chưa được kiểm chứng. — [Moonlight review](https://themoonlight.io/review/madea-a-malware-detection-architecture-for-iot-blending-network-monitoring-and-device-attestation)

### Suy luận
- Bảng so sánh cho dự án (tổng hợp từ các dẫn chứng trên):

| Kiến trúc | Chạy trên thiết bị | Chạy ở biên/gateway | Cloud | Dữ liệu qua mạng | Độ trễ báo cáo | Độ phù hợp với đồ án QEMU |
|---|---|---|---|---|---|---|
| A Kitsune | không gì | bộ trích đặc trưng + KitNET (C++) | – | không (chỉ cảnh báo) | theo gói; ~5,4 nghìn gói/s trên Pi 3 | Cao: chạy trên router OpenWrt trong QEMU hoặc máy ảo làm cầu nối; mã nguồn mở |
| B N-BaIoT | không gì | AE riêng cho từng thiết bị trên cổng mirror | – | toàn bộ pcap được mirror | 174±212 ms | Trung bình: ngoại tuyến thì dễ, trực tuyến thì nặng (Keras) |
| C DÏoT | không gì | nhận diện loại + GRU | bộ tổng hợp học liên kết | trọng số mô hình | 257±194 ms | Thấp-trung bình: học liên kết cần nhiều gateway, quá mức cho 1 phòng lab |
| D Chia thiết bị-biên | tác tử syscall/tiến trình | mô hình | – | vector đặc trưng | không có (trả phí) | Cao: khớp tác tử strace + sar → LightGBM ở biên |
| E IoTSHIELD | không gì | RF→C (m2cgen) + libpcap + firewall | – | không | suy luận dưới µs | Rất cao: cùng ý tưởng "train bằng Python → suy luận bằng C" |
| F Kết hợp AAU | (thu sar) | RF kết hợp + chuỗi phản ứng | – | sar + đặc trưng luồng | không có | Cao: cùng bộ dữ liệu |

- Chỉ thiết kế chạy trên thiết bị mới thấy được tín hiệu máy strace/sar mà không cần tác tử. Mọi thiết kế chỉ dùng mạng (A, B, C, E) đều mất các loại dữ liệu trên máy, và thiết kế F cho thấy riêng đặc trưng mạng cho điểm kém hơn nhiều trên bộ dữ liệu này (F1 0,46 so với 0,98 khi kết hợp).
- Một kế hoạch dễ bảo vệ là kiến trúc lai hai tầng. Một tác tử C nhỏ trên thiết bị QEMU đếm syscall theo cửa sổ và lấy chỉ số sar, rồi hoặc chấm điểm tại chỗ bằng LightGBM biên dịch sang C, hoặc gửi vector đặc trưng (vài trăm byte mỗi cửa sổ) lên gateway/biên. Một bộ phát hiện mạng kiểu Kitsune/IoTSHIELD chạy trên router OpenWrt. Cách này kết hợp mẫu D với mẫu E/A.

### Còn thiếu
- Không lấy được số liệu chi phí, độ trễ hay băng thông cho IDS chia thiết bị-biên của Mudgerikar (ACM trả phí). Không tìm thấy toàn văn AsiaCCS truy cập mở.
- Không tìm thấy hệ thống đã công bố nào chạy riêng trên OpenWrt MIPS/ARM giả lập bằng QEMU. IoTSHIELD dùng Docker bị giới hạn tài nguyên và Kitsune dùng Pi 3 thật.

## Q1. Phát hiện mạng ở mức gateway/router: các hệ thống, độ trễ và thông lượng trên phần cứng Pi/router

### Ý chính
NIDS trên gateway cho Mirai đã được chứng minh kỹ. Kitsune chạy khoảng 5.400 gói/s trên một nhân của Pi 3B bằng C++. IoTSHIELD báo cáo hơn 578 nghìn gói/s trên một nhân 1,15 GHz giả lập sau khi dịch mô hình RF sang C. N-BaIoT và DÏoT phát hiện Mirai trung bình trong khoảng 0,17-0,26 s.

### Dẫn chứng
- Thông lượng Kitsune: khoảng 1.000 gói/s (k = 1) tới khoảng 5.400 gói/s (k = 35) trên một nhân Pi 3B, và 7.500 tới 37.300 gói/s trên máy ảo PC, với n = 198 đặc trưng bằng C++. — [Kitsune arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Yêu cầu thiết kế của Kitsune là "tốc độ xử lý gói phải lớn hơn tốc độ gói đến tối đa dự kiến", tức không được để hàng đợi tích tụ. — [Kitsune arXiv PDF](https://arxiv.org/pdf/1802.09089)
- Thời gian phát hiện của N-BaIoT là 174±212 ms với cửa sổ bỏ phiếu đa số. — [N-BaIoT arXiv PDF](https://arxiv.org/pdf/1805.03409)
- Thời gian phát hiện của DÏoT là 257±194 ms, với 0,592 ms mỗi gói trên CPU laptop. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- IoTSHIELD: hơn 578 nghìn gói/s và 36,8 MB RAM trên phần cứng router giả lập 1,15 GHz / 128 MB. RF được chuyển sang C bằng m2cgen, và dùng libpcap để bắt gói. — [IoTSHIELD PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)
- Một nghiên cứu của Princeton cho rằng router gateway gia đình hoặc thiết bị trung gian có thể phát hiện nguồn DDoS IoT tại chỗ bằng học máy chi phí thấp, dựa trên tính đều đặn của lưu lượng IoT (ít điểm đầu cuối, khoảng cách giữa các gói đều). — [Doshi, Apthorpe, Feamster, arXiv:1804.04159](https://arxiv.org/pdf/1804.04159)
- Một luận văn của Missouri State về phát hiện botnet bằng học sâu tại mạng truy cập IoT báo cáo độ trễ chạy từ 334 ms tới 2 s trên Raspberry Pi (chỉ có đoạn trích tìm kiếm). — [Luận văn BearWorks](https://bearworks.missouristate.edu/theses/3580)

### Suy luận
- Với LightGBM trên router OpenWrt, cách của IoTSHIELD là xuất cây sang C tương ứng trực tiếp. Tổ hợp cây rút gọn thành mã if/else không phụ thuộc thư viện lúc chạy, hợp với router MIPS RAM 64-128 MB.
- Các con số đã báo cáo không so trực tiếp được. Kitsune tính theo gói với autoencoder, IoTSHIELD tính theo luồng với RF, còn DÏoT/N-BaIoT báo cáo thời gian phát hiện chứ không phải chi phí mỗi mẫu. Dự án nên báo cáo cả µs mỗi lần suy luận lẫn thời gian phát hiện.

### Còn thiếu
- Không tìm thấy benchmark có bình duyệt nào của IDS học máy chạy trên phần cứng router OpenWrt MIPS thật có đo %CPU.

## Q2. Lai: tác tử gọn nhẹ trên thiết bị cộng mô hình trên máy chủ biên

### Ý chính
Ví dụ chính đã công bố là IDS chia thiết bị-biên của Mudgerikar, Sharma và Bertino (syscall cộng tham số tiến trình, 3.973 mẫu mã độc). Số liệu chi phí định lượng nằm sau tường phí. Không tìm thấy số liệu độ trễ và băng thông cho mẫu này trong nguồn mở.

### Dẫn chứng
- IDS mức hệ thống chia thiết bị-biên, dùng tham số tiến trình và syscall, với "chi phí tối thiểu trên thiết bị IoT", đánh giá trên 3.973 mẫu mã độc IoT và 8 kiểu tấn công không dùng file. — [Edge-Based IDS, ACM TMIS 2020 (tóm tắt qua Crossref)](https://api.crossref.org/works/10.1145%2F3382159)
- Một bộ slide về công trình của nhóm tác giả ghi rằng phát hiện bất thường mức hệ thống hợp với IoT vì thiết bị IoT chạy ít ứng dụng, khác máy tính đa dụng. — [Tóm tắt SlideShare](https://www.slideshare.net/slideshow/paper-sharingedge-based-intrusion-detection-for-iot-devices/250767946)
- Một công trình của Drexel thu syscall mức nhân trên thiết bị IoT hạn chế tài nguyên, áp dụng xử lý ngôn ngữ tự nhiên gọn nhẹ, và phân loại bằng LR hoặc NN. Framework trải từ thiết bị IoT, qua một gateway, tới một máy chủ VarIoT (đoạn trích tìm kiếm; chưa đọc toàn văn). — [NSF PAR](https://par.nsf.gov/servlets/purl/10465253)
- DÏoT bác bỏ thẳng việc giám sát trên thiết bị vì "hiếm khi khả thi" và giám sát ở gateway. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- SIMBIoTA đẩy CSDL chữ ký từ máy chủ xuống thiết bị để phát hiện tại chỗ, tức chiều ngược lại của kiến trúc lai. — [BME](https://www.hit.bme.hu/edu/thesis/data?id=20580)

### Suy luận
- Ước tính băng thông cho dự án (suy luận, không lấy từ nguồn): một cửa sổ sar khoảng 20-40 chỉ số dạng số cộng biểu đồ đếm syscall khoảng 100-300 ô, gửi dạng float32 mỗi cửa sổ một lần, vào khoảng 0,5-1,5 KB mỗi cửa sổ. Với cửa sổ 1-5 s thì dưới 1,5 KB/s mỗi thiết bị. So với việc N-BaIoT mirror toàn bộ lưu lượng.
- Đánh đổi: kiến trúc lai giữ CPU thiết bị thấp vì thiết bị chỉ thu dữ liệu, nhưng thêm một vòng đi-về qua mạng và mất khả năng phát hiện nếu đường truyền hoặc máy biên sập. Mã độc chiếm quyền thiết bị cũng có thể diệt hoặc giả mạo tác tử, đó là lý do DÏoT giả định gateway đáng tin.

### Còn thiếu
- Không tìm thấy số liệu truy cập mở nào về chi phí CPU của tác tử, kích thước đặc trưng gửi lên, hay độ trễ đầu-cuối trong IDS IoT chia thiết bị-biên.

## Q3. IDS học liên kết cho IoT: khi nào thì đáng dùng

### Ý chính
Học liên kết đáng dùng khi có nhiều địa điểm độc lập (nhà hoặc gateway) giữ dữ liệu riêng tư, không chia sẻ được, của cùng loại thiết bị. Trong một đồ án một phòng lab với một bộ thiết bị giả lập, học liên kết thêm phức tạp, giảm accuracy và rủi ro đầu độc mà không đem lại lợi ích riêng tư nào.

### Dẫn chứng
- DÏoT: học liên kết cho phép gateway chỉ chia sẻ trọng số mô hình. Mỗi client cần ít dữ liệu: dưới 25 giờ lưu lượng cho FPR = 0, hoặc khoảng 2,5 giờ mỗi client khi có 10 client. TPR giảm nhẹ khi số client tăng (so 5/9/15 client với train tập trung). — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- DÏoT: mô hình riêng theo loại thiết bị thắng một mô hình chung duy nhất. FPR của mô hình chung tăng từ 0% lên 0,67%, tức khoảng 8 báo động nhầm mỗi ngày mỗi nhà. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- DÏoT: cloud đối chiếu cảnh báo giữa các gateway để phân biệt cập nhật firmware (nhiều gateway cùng báo một lúc) với dịch bùng phát, có con người xác nhận. — [DÏoT arXiv PDF](https://arxiv.org/pdf/1804.07474)
- Rey và cộng sự: MLP và autoencoder học liên kết trên N-BaIoT đạt kết quả tương tự train tập trung mà vẫn giữ riêng tư, và thắng train hoàn toàn tại chỗ. FedAvg rất dễ bị đầu độc, kể cả chỉ bởi một kẻ tấn công. Tổng hợp bền vững có giúp nhưng chưa đủ. — [Rey, Sánchez Sánchez, Huertas Celdrán, Bovet, Jaggi, arXiv:2104.09994 (Computer Networks 2022)](https://arxiv.org/abs/2104.09994)

### Suy luận
- Với dự án này, học liên kết là mục "công trình liên quan / hướng phát triển", không phải kiến trúc chính. Nếu demo, giả lập 3-5 gateway QEMU với Flower hoặc FedAvg tự viết. LightGBM vốn không hợp học liên kết, vì mô hình cây cần giao thức liên kết chuyên biệt, nên MLP hoặc autoencoder mới là ứng viên.

### Còn thiếu
- Không tìm thấy bài học liên kết nào dùng dữ liệu syscall hay sar trên máy của thiết bị IoT; các bài hiện có chỉ dùng dữ liệu mạng.

## Q4. Giải thích SHAP/XAI được đưa tới người dùng thế nào và SHAP trực tuyến tốn bao nhiêu

### Ý chính
Các thiết kế đã triển khai giữ SHAP ngoài đường xử lý nóng theo từng gói. Chúng chỉ giải thích các cảnh báo bị gắn cờ, dùng TreeSHAP trên mô hình cây, hoặc dùng SHAP ngoại tuyến để chọn đặc trưng rồi triển khai một mô hình nhỏ hơn. Chi phí TreeSHAP chênh nhau rất lớn theo mô hình: 700,8 s với Random Forest so với 1,47 s với XGBoost trên 5.000 mẫu.

### Dẫn chứng
- Việc giải thích thường được coi là "bước hậu xử lý không tốn tính toán", điều nghiên cứu này phản bác. Trên CICIoT2023, TreeSHAP cho 5.000 mẫu mất 700,759 s với RF và 1,471 s với XGBoost. Chính sách giải thích có chọn lọc tiết kiệm 28-32% tính toán ở mức bao phủ FN khoảng 90%, và 15-23% ở khoảng 95% (tập test cân bằng), tiết kiệm ít hơn khi tỷ lệ tấn công tự nhiên cao. — [Tolay, arXiv:2608.10349 (8/2026)](https://arxiv.org/abs/2608.10349)
- Một hệ thống IIoT trên Raspberry Pi dùng SHAP để giải thích từng cảnh báo, với accuracy 96,4%, FP 2,1% và phát hiện trung bình 35 ms trên thiết bị biên (chỉ có đoạn trích tìm kiếm; trang MDPI trả về 403, nên không rõ SHAP có nằm trong 35 ms không). — [MDPI IoT 6(3):53](https://www.mdpi.com/2624-831X/6/3/53)
- Cây quyết định kèm SHAP được đề xuất cho dùng thời gian thực ở biên. Độ trễ thấp nhờ mô hình đơn giản. — [arXiv:2601.14305](https://arxiv.org/abs/2601.14305v1)
- Cắt tỉa đặc trưng theo SHAP rồi chưng cất tri thức cho ra mô hình học trò nhỏ hơn khoảng 1000 lần với macro-F1 > 0,986 và suy luận mất vài mili giây. SHAP chỉ dùng ngoại tuyến. — [arXiv:2512.19488](https://arxiv.org/pdf/2512.19488)

### Suy luận
- Cách đưa giải thích khuyến nghị cho dự án:
  1. Thiết bị hoặc máy biên tính nhãn và điểm bằng C.
  2. Chỉ khi điểm vượt ngưỡng mới tính SHAP. Cách rẻ là TreeSHAP có sẵn trong LightGBM qua `predict(..., pred_contrib=True)` ở phía máy biên/PC ([tài liệu LightGBM Booster.predict](https://lightgbm.readthedocs.io/en/latest/pythonapi/lightgbm.Booster.html); chưa mở lại để kiểm chứng).
  3. Gửi JSON cảnh báo chứa top-k đặc trưng và giá trị SHAP của chúng tới dashboard (Grafana, Streamlit hoặc Flask).
  4. Dùng SHAP toàn cục (biểu đồ tổng hợp) ngoại tuyến trong báo cáo.
- Mô hình GBDT kiểu LightGBM nằm ở đầu rẻ của phổ chi phí TreeSHAP (giống XGBoost, cùng họ), nên tính SHAP cho từng cảnh báo ở máy biên là khả thi. Chạy SHAP trên máy khách MIPS là không cần thiết.

### Còn thiếu
- Không tìm thấy nguồn nào đo độ trễ SHAP cho mỗi cảnh báo trên phần cứng cỡ router ARM/MIPS. Trang tóm tắt của arXiv:2608.10349 không ghi phần cứng đã dùng.

## Q5. Kết hợp đa dữ liệu (máy + mạng): sớm hay muộn, và kết hợp ở đâu

### Ý chính
Kết hợp dữ liệu máy và mạng luôn cải thiện khả năng phát hiện; trên CIC-YNU-IoTMal, thêm sar vào đặc trưng mạng đưa RF từ F1 0,46 lên 0,98. Các công trình kết hợp đã công bố chủ yếu là kết hợp sớm (mức đặc trưng hoặc mức dòng) và diễn ra tại một điểm trung tâm hoặc gateway. Kết hợp muộn (mỗi loại dữ liệu một bộ phân loại, rồi bỏ phiếu hoặc xếp chồng) là phương án được đề xuất khi các loại dữ liệu đến từ những nơi khác nhau hoặc với tốc độ khác nhau.

### Dẫn chứng
- Trên CIC-YNU-IoTMal, kết hợp PCAP và SAR theo dòng cho RF F1-macro 0,9766, so với 0,4636 khi chỉ dùng mạng. Kết hợp ở mức thô làm hại các lớp thiểu số. — [Luận văn AAU 2026](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)
- Kết hợp dữ liệu mạng (giữa các máy) và dữ liệu audit (trong một máy) cải thiện mọi mô hình, ví dụ accuracy của 1D-CNN tăng từ 81,72% lên 99,32%. Đặc trưng kết hợp có thể cắt bớt hơn một nửa, và PCA nhanh hơn UMAP 54 lần với accuracy tương tự. — [Singh và cộng sự, ICISSP 2026](https://research-information.bris.ac.uk/en/publications/multi-modal-model-for-embedding-network-and-audit-data-for-iot-an/)
- CMD phân tích đồng thời miền phần cứng và miền mạng cho mã độc IoT, cho rằng một góc nhìn đơn lẻ không theo kịp vòng đời nhiều giai đoạn của mã độc (chỉ có tóm tắt). — [SMU InK](https://ink.library.smu.edu.sg/sis_research/8740)
- SLIFER đối chiếu kết hợp muộn (bộ phân loại riêng cho từng nhóm đặc trưng, rồi gộp lại) với kết hợp sớm trong pipeline phát hiện mã độc. — [arXiv:2405.14478](https://arxiv.org/pdf/2405.14478)
- XMD dùng kết hợp muộn bằng bỏ phiếu đa số hoặc hồi quy logistic xếp chồng (dữ liệu đo phần cứng trên thiết bị di động). — [arXiv:2206.12447](https://arxiv.org/pdf/2206.12447)
- Một khảo sát về NetFlow phân biệt kết hợp sớm, giữa và muộn, với các đánh đổi về độ bền, khả năng giải thích và chi phí triển khai (đoạn trích tìm kiếm). — [arXiv:2602.05594](https://arxiv.org/pdf/2602.05594)

### Suy luận
- Kết hợp ở đâu trong dự án này:
  - **Kết hợp sớm trên thiết bị**: strace và sar đều có tại chỗ và có thể căn theo từng cửa sổ thời gian. Đặc trưng luồng pcap từ router phải căn thời gian và gửi ngược về thiết bị, khá vướng.
  - **Kết hợp muộn tại gateway**: thiết bị gửi điểm của mô hình máy kèm top-k SHAP, router tính điểm của mô hình mạng, và gateway gộp lại bằng max, trung bình có trọng số hoặc LR xếp chồng. Cách này không cần trao đổi dữ liệu thô, vẫn chạy được khi thiếu một loại dữ liệu, và cho giải thích SHAP theo từng loại dữ liệu.
  - Kết hợp muộn hợp nhất với phép so sánh lai "mô hình máy trên thiết bị + mô hình mạng trên router". Kết hợp sớm cho accuracy của một mô hình đơn tốt nhất khi đánh giá ngoại tuyến.

### Còn thiếu
- Không tìm thấy hệ thống IoT đã công bố nào kết hợp riêng cửa sổ syscall strace với luồng mạng. Các công trình kết hợp hiện có dùng log audit, dữ liệu đo phần cứng hoặc sar, và không cái nào báo cáo độ trễ kết hợp trên phần cứng nhúng.
