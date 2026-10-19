# Phát hiện thời gian thực / phát hiện sớm mã độc IoT/Linux từ chuỗi syscall và hành vi trên máy (cửa sổ trượt)

Phạm vi: khoảng 15 lần tìm kiếm và đọc trang, chỉ dùng nguồn truy cập mở (arXiv, PMC/MDPI, UNB, man page). Chỗ nào chỉ đọc được tóm tắt đều có ghi rõ. Không dùng trang lậu nào.

## 1. Dự đoán sớm mã độc từ syscall, lời gọi API và hành vi: kích thước cửa sổ, ngân sách thời gian, độ chính xác sau N giây

### Ý chính
Tài liệu chính là Rhode và cộng sự (2018). Một GRU hai chiều chạy trên ảnh chụp mỗi 1 giây của 10 chỉ số hoạt động máy (không phải lời gọi API) đạt accuracy khoảng 80% ở giây thứ 1, 93-94% ở giây thứ 5 và khoảng 96% ở giây 9-19, trên tập test Windows chia theo ngày. Accuracy tăng mạnh trong 4-6 giây đầu rồi đi ngang. Bài tiếp theo của họ chuyển từ dự đoán theo từng mẫu trong sandbox sang phát hiện trực tiếp theo từng tiến trình và cho thấy phần khó: khi mỗi dự đoán có thể dẫn tới diệt tiến trình, F1 giảm mạnh, và làm mượt qua 2 cửa sổ liên tiếp (hoặc yêu cầu ít nhất 2 cảnh báo) là cách sửa rẻ nhất. Tôi không tìm thấy bài nào báo cáo accuracy theo số giây đã trôi qua riêng cho dữ liệu syscall của Mirai/Gafgyt.

### Dẫn chứng
- **Rhode, M., Burnap, P., Jones, K. (2018). "Early-stage malware prediction using recurrent neural networks." *Computers & Security* 77, 578-594, doi:10.1016/j.cose.2018.05.010.** Bản preprint mở: [arXiv:1708.03513](https://arxiv.org/abs/1708.03513), [ar5iv HTML](https://ar5iv.labs.arxiv.org/html/1708.03513), [Cardiff ORCA](https://orca.cardiff.ac.uk/111627).
  - Mục tiêu: "dự đoán một file có độc hại hay không chỉ từ vài giây đầu chạy file". Họ đặt cạnh phân tích động thông thường, vốn mất khoảng 5 phút. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Đặc trưng: 10 chỉ số hoạt động máy liên tục (CPU hệ thống và người dùng, số gói và số byte gửi/nhận, bộ nhớ, swap, số tiến trình, PID lớn nhất), lấy mẫu mỗi giây trong 20 giây. Họ tránh lời gọi API vì đó là dữ liệu dạng hạng mục, dễ bị thao túng và tạo vector đầu vào lớn. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Mô hình: GRU hai chiều, 3 lớp, 74 nút ẩn, dropout 0,3, khoảng 4 triệu tham số. Tổ hợp cuối gồm 3 cấu hình, lấy giá trị lớn nhất của các đầu ra và đặt ngưỡng 0,5. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Dữ liệu: 2.345 file PE lành tính và 2.286 file độc hại trên Windows 7. Tập test 500 mẫu được chia theo **ngày xuất hiện đầu tiên**, nên tập test mới hơn tập train. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Accuracy theo thời gian, một RNN (Bảng 7): 1 s 80%, 2 s 85%, 3 s 87%, 4 s 91%, 5 s 93%, 6 s 94%, 8 s 95%, 10 s 94%, 19 s 96%, 20 s 93%. Tổ hợp (Bảng 14): 1 s 79,5%, 2 s 83,7%, 3 s 88,5%, 4 s 91,9%, 5 s 93,95%, 6 s 95,3%, 9 s khoảng 96%. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Mốc so sánh trên tập test: GBT cao nhất 92,6% và RF 92,05%, so với 96,0% của RNN. Với kiểm định chéo 10 fold trên tập train, GBT (95,8%) và RF (95,3%) lại thắng RNN (87,75%). — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
  - Khi giữ lại một họ để test: Trojan chỉ đạt khoảng 11% ở giây 1 và khoảng 50% ở giây 2, còn bot đạt khoảng 90%. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- **Rhode, M., Burnap, P., Wedgbury, A. "Real-time malware process detection and automated process killing." [arXiv:1902.02598](https://arxiv.org/abs/1902.02598)** (2019, v3 2022). Đọc qua PDF arXiv.
  - Tóm tắt: hệ thống ngăn ransomware tác động nhanh làm hỏng 92% số file, với FPR 14% mà tác giả tự nhận là "quá cao để dùng nguyên trạng". — [arXiv](https://arxiv.org/abs/1902.02598)
  - Bài nêu bốn thách thức của phát hiện thời gian thực: tách tín hiệu của các tiến trình chạy đồng thời, dùng chuỗi theo dõi chưa đầy đủ, giữ tính toán nhẹ, và hậu quả của việc tự động diệt tiến trình. Học có giám sát "lấy trung bình tỷ lệ lỗi", nhưng khi một dự đoán đơn lẻ kích hoạt việc diệt thì lỗi không còn được trung bình hóa nữa. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Mô hình sandbox năm 2018 bị phê bình: "mã độc không hoạt động trong 5 giây đầu khó bị phát hiện." — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Kết quả test theo tiến trình: F1 giảm từ khoảng 97/95 (cả ứng dụng) xuống khoảng 75-78 (từng tiến trình). Khi có diệt tiến trình, TNR giảm từ 79,7 xuống 59,6 và TPR tăng từ 82,9 lên 90,2, vì chỉ cần một dự đoán độc hại là diệt. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Cách làm mượt có hiệu quả: **trung bình trượt qua 2 lần đo** nâng TNR trên tập test thêm 10-20 điểm (cao nhất 80,77), đổi lại mất khoảng 3 điểm TPR. Yêu cầu **ít nhất 2 cảnh báo cộng dồn** cho kết quả tương tự. Lấy trung bình cả tiến trình bị loại vì tới lúc đó "thiệt hại đã xảy ra", và vì hoạt động lành tính được chèn vào có thể làm loãng kết quả. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Bảng 5 so 14 mô hình theo chi phí tài nguyên và F1. Cây quyết định rẻ nhất. DT với 26 đặc trưng có kill-F1 trên tập validation tốt nhất (92,97), và RF với 37 đặc trưng có kill-F1 trên tập test tốt nhất (77,85). — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
  - Các công trình liên quan được trích trong bài: Das và cộng sự (FPGA + MLP trên lời gọi API hệ thống Linux) phát hiện **46% mã độc trong 30% đầu thời gian chạy với FPR 2%**. Ozsoy và cộng sự (bộ đếm hiệu năng phần cứng) đạt 94% phát hiện ở FPR 7% với chuỗi theo dõi một phần gồm 10.000 lệnh. Sun và cộng sự báo cáo 87% ở phút 5 và 91% ở phút 10 khi có chương trình chạy đồng thời. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- **Sun, R. và cộng sự. "Learning Fast and Slow: PROPEDEUTICA for Real-time Malware Detection." [arXiv:1712.01145](https://arxiv.org/abs/1712.01145)**, được nhận đăng trên IEEE TNNLS. Một mô hình học máy nhanh chuyển các ca lưng chừng (điểm từ 30% đến 70%) sang một mô hình sâu chạy trên cửa sổ trượt syscall. Kết quả: accuracy 94,34% và FPR 8,75%, với 41,45% số mẫu được chuyển sang mô hình sâu. Phát hiện mất "dưới 0,1 giây" trên CPU. Dữ liệu: 9.115 mã độc và 1.338 chương trình lành tính trên Windows. (Chỉ đọc tóm tắt nên chưa lấy được kích thước cửa sổ và bước trượt.) — [arXiv](https://arxiv.org/abs/1712.01145)
- **Phân loại sớm chuỗi thời gian (khung tổng quát).** Hàm mất mát thường dùng là chi phí phân loại cộng α nhân thời gian ra quyết định (Dachraoui và cộng sự), được cài trong `NonMyopicEarlyClassifier` của tslearn. — [tài liệu tslearn](https://tslearn.readthedocs.io/en/latest/user_guide/early.html). MultiETSC coi độ sớm và accuracy là một biên Pareto thay vì chỉnh một α duy nhất. — [Ottervanger và cộng sự, PDF ada.liacs.nl](https://ada.liacs.nl/papers/OttEtAl21.pdf). Một bộ phân loại sớm riêng cho mã độc dùng luật dừng sớm tinh chỉnh bằng PSO (Sharma & Kumar Singh, *Trans. Emerging Telecom. Tech.*, 2020). Chỉ thấy tóm tắt. — [Kho IIT BHU](https://idr-sdlib.iitbhu.ac.in/items/2b172a4c-f579-447f-b8f5-415f30e25626)

### Suy luận
- Cửa sổ của dự án (20 syscall → vector số đếm) đóng vai trò giống ảnh chụp 1 giây của Rhode. "Accuracy sau N cửa sổ" (N = 1, 2, 5, 10, 20, 50 …) tương ứng trực tiếp với Bảng 7 của Rhode và nên là con số chính.
- Kết quả của Rhode gợi ý: một mô hình đơn giản theo cửa sổ (RF/GBT/LightGBM trên vector đếm của một cửa sổ, hoặc trên tổng cộng dồn hay trung bình trượt của N cửa sổ đầu) cộng luật "k cảnh báo trong m cửa sổ gần nhất" nhiều khả năng sẽ thắng một RNN nặng khi tính cả chi phí. RNN chỉ thắng trên tập test chia theo ngày.
- Mã độc im lặng lúc khởi động (Mirai "ngủ", xem mục 2) là lý do chính khiến phát hiện sớm thất bại, và cần nêu rõ giới hạn này.

### Còn thiếu
- Chưa tìm thấy đường cong accuracy theo số giây đã công bố cho dữ liệu syscall Linux/IoT hay riêng cho Mirai.
- Chưa lấy được kích thước cửa sổ và bước trượt của PROPEDEUTICA (chỉ đọc tóm tắt).

## 2. Phát hiện mã độc IoT/Linux dựa trên syscall (n-gram, vector tần suất, cửa sổ, LSTM/CNN) và kết quả trên Mirai/Gafgyt

### Ý chính
Các công trình syscall cho IoT chủ yếu dùng đặc trưng n-gram, TF-IDF hoặc tần suất trên toàn bộ chuỗi, hoặc mô hình chuỗi (RNN/CNN/LSTM) trên kết quả strace thu trong sandbox QEMU. Ít bài đưa ra số liệu phát hiện sớm theo từng họ. Công trình gần đây liên quan nhất là một preprint về mốc so sánh và các bẫy đánh giá trên CIC-YNU-IoTMal2026, chính bộ dữ liệu của dự án. Bài cảnh báo rằng chia ngẫu nhiên theo dòng (theo cửa sổ) làm rò rỉ thông tin, và khi đánh giá theo từng file thì khoảng 15,8% file tấn công bị bỏ sót, phần lớn là mẫu Mirai "ngủ".

### Dẫn chứng
- **Bộ dữ liệu: Dadkhah, S., Okey, O. D., Maret, S. A., Lo, Y.-W., Firouzi, A., Kuki, R., Sasaki, T., Yoshioka, K., Ban, T., Ozawa, S., Ghorbani, A. A. (2026). "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior." *Information Systems*, 102722.**
  - Mẫu được chạy trong máy ảo QEMU/OpenWrt, thu dữ liệu bằng tshark (PCAP), strace (STRACE) và sar (SAR). SAR ghi "mỗi một giây". Kiến trúc: ARM, MIPS, MIPSEL, x86. Các họ: Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami, tất cả từ honeypot IoTPOT. Mẫu lành tính sinh bằng LLM. Mã sandbox: https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox. Trang không ghi mỗi mẫu chạy bao lâu hay kích thước cửa sổ strace. — [Trang bộ dữ liệu UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html)
  - Số dòng STRACE: ARM 645.518; MIPS 430.540; MIPSEL 516.679; x86 529.212. — [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- **Preprint về mốc so sánh và bẫy đánh giá trên bộ dữ liệu này (Research Square rs-10427932, "Evaluation Pitfalls and Multimodal Baselines for the CIC-YNU-IoTMal2026 IoT Malware Dataset", không thấy tên tác giả; trang hiển thị bằng JS nên tôi chỉ thấy tóm tắt và đoạn trích từ công cụ tìm kiếm):** 20.273 file.
  - Chia ngẫu nhiên theo dòng "làm rò rỉ thông tin: mọi cửa sổ test đều có chung file (hash) với tập train và 3,04% có vector đặc trưng trùng y hệt trong tập train."
  - Chỉ số theo cửa sổ "bị trọng số theo số cửa sổ của từng mẫu và che giấu một kiểu thất bại: theo giao thức chia theo file không rò rỉ, **15,8% file tấn công không bị phát hiện**". Tỷ lệ bỏ sót lên tới **87,1% với các file ít hoạt động mạng, phần lớn là mẫu Mirai đang ngủ**. — [Research Square](https://www.researchsquare.com/article/rs-10427932)
- **Manoharan và cộng sự (IAJIT 2022).** Phát hiện mã độc IoT từ chuỗi syscall và opcode bằng RNN, CNN và CNN đa kênh, dùng mẫu IoTPOT. Chỉ có đoạn trích từ công cụ tìm kiếm, chưa lấy được số liệu. — [IAJIT PDF](https://www.ccis2k.org/iajit/images/Year2022/No.2/20318.pdf)
- **Kunz (luận văn thạc sĩ UZH, 2022).** Chuỗi syscall trên Raspberry Pi bao gồm các pha tấn công của 4 loại mã độc. Báo cáo F1 99,2% với TF-DF trên chuỗi độ dài thay đổi và F1 92,9% với TF-IDF trên chuỗi cùng độ dài. Chỉ có đoạn trích. — [UZH Merlin](https://www.merlin.uzh.ch/publication/show/22996)
- **Nghiên cứu trên IEICE.** Mã độc IoT ARM/MIPS, 619 trên 729 mẫu ARM là Mirai. Dùng n-gram opcode và API, chuỗi API thu bằng strace trong máy ảo. Chưa lấy được accuracy. — [IEICE PDF](https://globals.ieice.org/en_transactions/information/10.1587/transinf.2018OFL0007/_pdf)
- **Phương án tĩnh.** Syscall và các hàm bọc libc trích tĩnh từ file ARM cho F1 96,86% trên 1.117 mẫu mã độc và 1.214 mẫu lành tính. Tác giả gọi cách này là "phòng ngừa trước", tức không cần chạy file. — [Electronics 13(15):2906, 2024, doi:10.3390/electronics13152906](https://doi.org/10.3390/electronics13152906)
- **Đánh giá đối kháng cho học máy phát hiện mã độc IoT.** 3.000 mẫu Gafgyt/Mirai/Tsunami và 2.295 mẫu lành tính. — [arXiv:2108.13373](https://arxiv.org/abs/2108.13373)
- **Báo động nhầm trên chuỗi syscall.** Một nguồn báo cáo FPR trung bình 25,9% (RF) và 31,6% (DT) khi phát hiện botnet bằng chuỗi syscall, một phần vì phần mềm lành tính cũng gọi netstat, ping và các công cụ tương tự mà botnet dùng. Số liệu lấy từ một bằng sáng chế USPTO qua đoạn trích tìm kiếm, chưa kiểm tra toàn văn. — [USPTO 11829475](https://image-ppubs.uspto.gov/dirsearch-public/print/downloadPdf/11829475)
- **Dấu hiệu sớm của Mirai phía mạng.** Mirai quét bằng TCP SYN với cổng đích chia khoảng 90% cổng 23 và 10% cổng 2323. — [arXiv:1901.04805](https://arxiv.org/abs/1901.04805)

### Suy luận
- Hành vi sớm của Mirai (bind/kill watchdog, đổi tên bằng prctl, fork/chạy nền, rồi rất nhiều lời gọi socket/connect để quét telnet) nên xuất hiện trong vài cửa sổ 20 syscall đầu tiên. Tỷ lệ bỏ sót 87,1% với Mirai "ngủ" (thấy trong đoạn trích) gợi ý nhiều mẫu không bao giờ tới pha quét trong sandbox, ví dụ khi không kết nối được máy chủ C2. Chỉ báo cáo "phát hiện được trong N cửa sổ" trên các mẫu thực sự có hoạt động, và báo cáo riêng các mẫu ngủ.
- Vector đếm trên 20 lời gọi vốn đã là túi 1-gram. Mở rộng rẻ: thêm số đếm bigram trong cửa sổ, hoặc ghép k cửa sổ trước đó (vector đặc trưng xếp chồng), để mô hình cây có thêm chút thông tin thứ tự mà không cần RNN.

### Còn thiếu
- Chưa tìm thấy bài có toàn văn mở nào báo cáo accuracy Mirai so với lành tính trên syscall theo thời gian hay theo số cửa sổ.
- Không đọc được điểm số theo từng loại dữ liệu và danh sách tác giả của preprint 2026 (trang hiển thị bằng JS). Hãy tự mở PDF để kiểm tra.

## 3. "Thời gian thực" được đo như thế nào: độ trễ, thời gian phát hiện, thông lượng, số liệu trên phần cứng IoT

### Ý chính
Các bài dùng ba thước đo riêng biệt, nhưng hay lẫn với nhau: (a) **độ trễ phát hiện hay độ sớm**, tức số giây hoặc số lần quan sát hành vi cần có trước khi ra quyết định đúng (Rhode: 1-5 giây); (b) **độ trễ suy luận mỗi lần dự đoán** (PROPEDEUTICA dưới 0,1 giây, Shamim và cộng sự 5-8 ms mỗi đoạn trên Raspberry Pi 4); và (c) **thông lượng và chi phí phụ** (số gói hoặc sự kiện mỗi giây, CPU và RAM). Một định nghĩa dễ bảo vệ cho dự án: thời gian suy luận mỗi cửa sổ phải nhỏ hơn nhiều so với thời gian sinh ra một cửa sổ, VÀ thời gian phát hiện được đo bằng số cửa sổ và số giây tính từ lúc tiến trình bắt đầu.

### Dẫn chứng
- Rhode (2018) định nghĩa thời gian thực bằng ngân sách thời gian. Họ so "dưới 5 giây mỗi file" với khoảng 5 phút của phân tích động thông thường. — [ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- Rhode (2019) định nghĩa bằng kết quả. Bộ phát hiện phải "hành động trong vài giây kể từ khi mã độc bắt đầu chạy", và họ đo tác động bằng **thiệt hại ngăn được** (cứu được 92% số file). Họ cũng có bảng tài nguyên so với F1 cho 14 mô hình, đo qua 100 lần lặp với batch 100. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- PROPEDEUTICA: phát hiện "dưới 0,1 giây", chỉ dùng CPU. — [arXiv:1712.01145](https://arxiv.org/abs/1712.01145)
- **Shamim, N., Asim, M., Baker, T., Awad, A. I. (2023). "Efficient Approach for Anomaly Detection in IoT Using System Calls." *Sensors* 23(2):652, doi:10.3390/s23020652.** — [PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)
  - Mô hình chuỗi Markov trên các đoạn syscall, chia đoạn bằng ACF cộng một mẫu LCS lúc bắt đầu chạy. Đoạn trung bình khoảng 32 syscall, cùng cỡ với cửa sổ 20 lời gọi.
  - Đánh giá trên UNM Sendmail/LPR và PiData (Raspberry Pi 4B 4 GB, cảm biến DHT11, MQTT/Mosquitto). Accuracy 99,87-100%, FPR 0-0,86%.
  - **Thời gian trên thiết bị (Pi):** 2.006 đoạn test mất 16,91 giây, tức **0,008 giây mỗi đoạn, 28,4% CPU, 37,9 MB RAM** (chạy độc lập). 410 đoạn tấn công mất 0,005 giây mỗi đoạn. Trên laptop: 0,001-0,002 giây mỗi đoạn.
  - Bài không báo cáo độ trễ phát hiện, chỉ có thời gian xử lý mỗi đoạn. Tác giả cũng nói thu syscall bằng công cụ bên ngoài là "tẻ nhạt" và đề xuất thu không chặn (non-blocking) làm hướng phát triển.
- **Kitsune (Mirsky và cộng sự, NDSS 2018), [arXiv:1802.09089](https://arxiv.org/abs/1802.09089)**: IDS mạng trực tuyến thiết kế cho "một router đơn giản", testbed dùng Raspberry Pi 3B. Tóm tắt bài nói khẳng định hiệu năng tương đương bộ phát hiện ngoại tuyến "ngay cả trên Raspberry PI". — [arXiv](https://arxiv.org/abs/1802.09089). Một phép đo của bên thứ ba (DeviceRadar, [arXiv:2404.12738](https://arxiv.org/abs/2404.12738)) thấy Kitsune cần **khoảng 1 giây để cuộc tấn công tích tụ cộng 0,54 giây suy luận** dưới tấn công flood 20 nghìn gói/giây. Ví dụ này cho thấy thời gian phát hiện = thời gian tích lũy dữ liệu + thời gian suy luận.
- IoT-AD (mức mạng) báo cáo trung bình dưới 2,12 ms cho mỗi lần phân loại sự kiện. — [arXiv:2306.06764](https://arxiv.org/abs/2306.06764)

### Suy luận
- Định nghĩa đề xuất cho đồ án. Báo cáo:
  1. **Thời gian phát hiện (TTD)** = số cửa sổ (và số giây, dùng timestamp của strace) từ syscall đầu tiên của mẫu tới cảnh báo đầu tiên được luật quyết định chấp nhận.
  2. **Độ trễ suy luận mỗi cửa sổ** (p50/p99 ms, batch = 1, một nhân CPU, tốt nhất là trên Raspberry Pi hoặc máy ảo bị giới hạn tài nguyên).
  3. **Thông lượng**: số cửa sổ mỗi giây mô hình xử lý được, so với tốc độ syscall quan sát được.
  4. **Tài nguyên**: kích thước mô hình (KB) và RAM.

  Pipeline được coi là "thời gian thực" nếu thông lượng lớn hơn tốc độ dữ liệu đến và TTD ngắn, ví dụ dưới vài giây, trước khi Mirai bắt đầu quét hoặc kết nối tới C2.
- Một cửa sổ 20 syscall ở tốc độ thông thường (hàng nghìn syscall mỗi giây) đến trong vài mili giây. Một mô hình cây chấm điểm vector đếm khoảng 100 chiều mất vài micro giây. Vì vậy điểm nghẽn thật là chi phí theo dõi syscall (mục 4), không phải mô hình.

### Còn thiếu
- Chưa tìm thấy benchmark có bình duyệt nào trên Pi cho bộ phân loại cửa sổ syscall dùng RF/LightGBM. Phải tự đo.
- Chưa lấy được con số thông lượng trên Pi trong chính bài Kitsune.

## 4. HIDS gọn nhẹ chạy trên thiết bị IoT: chi phí của eBPF so với ptrace/strace và auditd

### Ý chính
strace dựa trên ptrace là cách thu syscall tốn kém nhất: chậm 1,71 lần trên RocksDB, và tới 102 lần trên một microbenchmark dồn toàn syscall. Các công cụ theo dõi bằng eBPF tốn khoảng 1,04-1,37 lần trên cùng tải RocksDB, và khoảng 1% ở tốc độ syscall bình thường của hệ thống thật. Bộ dữ liệu được thu bằng strace, nhưng một bộ phát hiện triển khai được nên lấy cùng vector đếm 20 lời gọi từ một probe eBPF trên `raw_syscalls:sys_enter`.

### Dẫn chứng
- Benchmark RocksDB so với mốc không theo dõi: Sysdig 1,04 lần (thấp nhất), DIO (eBPF) 1,37 lần, **strace 1,71 lần (cao nhất)**. Tác giả cho rằng strace tốn kém vì cơ chế bẫy và chuyển ngữ cảnh của ptrace. — [arXiv:2304.08569, "Diagnosing applications' I/O behavior through system call observability"](https://arxiv.org/abs/2304.08569)
- Man page `syscount.bt` của bpftrace: một vòng lặp chặt gồm 4 triệu lời gọi `geteuid()` chậm 2,4 lần dưới công cụ eBPF và **102 lần dưới strace**. Ở tốc độ thông thường 10-50 nghìn syscall/giây, chi phí dự kiến "gần 1%". Đây là tài liệu của dự án và là microbenchmark trường hợp xấu nhất. — [Debian manpage syscount.bt(8)](https://dyn.manpages.debian.org/testing/bpftrace/syscount.bt.8.en.html)
- **ebpH** (Findlay, Carleton): cài lại bằng eBPF cách lập hồ sơ chuỗi syscall theo từng chương trình kiểu Forrest (pH). Báo cáo chi phí không đáng kể trên Linux thông thường, chưa đo trên phần cứng IoT. — [PDF khóa luận đại học](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf), [bài nói CCSL 2020](https://www.cisl.carleton.ca/~will/written/talks/ebph-ccsl-2020.pdf)
- eBPF trên Raspberry Pi 4B (giám sát mạng, bài blog không chính thức): thông lượng trung bình giảm khoảng 2,5%. Độ tin cậy thấp. — [ebpfchirp Substack](https://ebpfchirp.substack.com/p/75-billion-iot-devices-and-countingbut)
- Giảm thiểu DDoS bằng eBPF/XDP cho biên IoT (tầng mạng, mô phỏng bằng Docker): CPU của máy nạn nhân giảm từ khoảng 45% xuống khoảng 12%. — [arXiv:2508.00851](https://arxiv.org/abs/2508.00851)
- Shamim và cộng sự (Pi 4B): bản thân bộ phát hiện dùng 25-28% CPU và 17-38 MB RAM. — [PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)

### Suy luận
- Trong đồ án, ghi rõ rằng việc thu dữ liệu bằng strace chỉ là bản thay thế ngoại tuyến, và đề xuất eBPF để triển khai (`bpftrace` hoặc BCC trên `raw_syscalls:sys_enter`, lọc theo cây PID, ghi vào ring buffer → bộ đếm trượt 20 lời gọi ở không gian user → mô hình). Nếu cần, trích số 1,71 lần so với khoảng 1,04-1,37 lần làm lý do.
- auditd: lần này chưa tìm được số liệu chi phí đáng tin.

### Còn thiếu
- Chưa tìm thấy phép đo có bình duyệt nghiêm túc nào về chi phí theo dõi syscall bằng eBPF trên Pi hay trên router MIPS/ARM. Nhiều nhân OpenWrt không hỗ trợ BTF/eBPF, đây là điểm cần kiểm tra khi triển khai.
- Không tìm thấy số liệu chi phí của auditd.

## 5. Giao thức đánh giá: accuracy theo số cửa sổ, theo cửa sổ hay bỏ phiếu theo mẫu, tránh rò rỉ

### Ý chính
Chia theo hash của file (GroupKFold hoặc GroupShuffleSplit trên sha256), và nên chia thêm theo thời gian hoặc theo họ, giống cách Rhode chia theo ngày xuất hiện đầu tiên. Chỉ báo cáo chỉ số theo cửa sổ như kết quả phụ. Kết quả chính nên là chỉ số theo mẫu ở độ dài tiền tố N (đường cong accuracy/F1/TPR/FPR theo N) và thời gian phát hiện theo một luật quyết định trực tuyến (k cảnh báo trong m, trung bình trượt hoặc điểm cộng dồn), với FPR tính trên từng mẫu lành tính.

### Dẫn chứng
- Chia theo dòng trên CIC-YNU-IoTMal2026 làm rò rỉ thông tin: hash của mọi cửa sổ test đều có trong tập train, và 3,04% cửa sổ trùng y hệt. Chỉ số theo cửa sổ che giấu tỷ lệ bỏ sót 15,8% theo từng file. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)
- Chia theo thời gian (ngày xuất hiện đầu tiên) và giữ lại một họ hoặc biến thể để test đều làm lộ ra hiện tượng trôi khái niệm (concept drift). Khi giữ lại Trojan, accuracy ở giây 1 chỉ khoảng 11%. — [Rhode 2018, ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)
- Rhode (2019) đánh giá ở 4 mức (từng lần đo, cả tiến trình, cây tiến trình, và khi có diệt tiến trình). Bài cho thấy chỉ số theo từng lần đo và theo cả tiến trình khác xa kết quả thực khi có hành động. Trung bình trượt 2 lần hoặc luật ít nhất 2 cảnh báo là bộ lọc rẻ tốt nhất. Lấy trung bình cả chuỗi bị loại khi dùng thời gian thực. — [arXiv PDF](https://arxiv.org/pdf/1902.02598)
- Độ sớm và accuracy là một sự đánh đổi. Báo cáo dưới dạng đường cong hoặc biên Pareto, hoặc dạng chi phí phân loại sai + α·độ trễ. — [tài liệu tslearn](https://tslearn.readthedocs.io/en/latest/user_guide/early.html); [MultiETSC](https://ada.liacs.nl/papers/OttEtAl21.pdf)

### Suy luận: giao thức cụ thể cho vector đếm theo cửa sổ
1. **Chia dữ liệu:** `GroupKFold(groups=sha256)`, phân tầng theo họ. Thêm một lần chạy giữ lại một họ (leave-one-family-out), hoặc một tập biến thể Mirai giữ riêng để test.
2. **Bộ dữ liệu tiền tố:** với mỗi N ∈ {1, 2, 3, 5, 10, 20, 50, 100} cửa sổ, chỉ tạo đặc trưng từ cửa sổ 1..N của mỗi mẫu. Lựa chọn: (a) tổng cộng dồn hoặc trung bình số đếm, (b) trung bình, độ lệch chuẩn và giá trị lớn nhất trên N cửa sổ đầu, tức cách gộp hiện tại cắt ở N, (c) xếp chồng k cửa sổ cuối. Train một mô hình cho mỗi N, hoặc một mô hình duy nhất có N là một đặc trưng. Vẽ accuracy/F1/TPR@FPR=1% theo mẫu so với N, và so với số giây bằng cách quy đổi qua timestamp của strace.
3. **Mô hình dạng dòng chảy:** một bộ phân loại theo cửa sổ (LightGBM/RF, hoặc 1D-CNN/GRU nhỏ trên k cửa sổ cuối) cho ra p_t ở mỗi bước. Báo động khi trung bình trượt của p trên m cửa sổ vượt τ, hoặc khi có k cảnh báo trong m. Chỉnh (k, m, τ) trên tập validation để giới hạn FPR theo mẫu lành tính, ví dụ ở mức 1% hoặc thấp hơn. Báo cáo trung vị và p90 của TTD cho Mirai, tỷ lệ mẫu Mirai bị phát hiện trong N cửa sổ hoặc T giây, và tỷ lệ báo động nhầm trên từng mẫu lành tính chạy hết.
4. **Yêu cầu về Mirai:** chạy bài toán nhị phân Mirai so với lành tính và bài toán Mirai so với phần còn lại. Báo cáo riêng các mẫu Mirai ngủ (ít syscall hoặc ít sự kiện mạng) để chúng không làm méo đường cong phát hiện sớm.
5. **Độ trễ:** đo thời gian `predict` trên một cửa sổ với batch = 1 (p50/p99), và báo cáo kích thước mô hình. Có thể chạy thêm trên Raspberry Pi hoặc máy ảo QEMU ARM.
6. **Kết hợp sớm nhiều loại dữ liệu:** SAR có độ phân giải 1 giây (theo trang UNB), nên T giây đầu của nó có thể ghép với các cửa sổ syscall có timestamp ≤ T. Đặc trưng PCAP, ví dụ gói SYN tới cổng 23/2323, là tín hiệu mạng sớm mạnh cho Mirai ([arXiv:1901.04805](https://arxiv.org/abs/1901.04805)).

### Còn thiếu
- Chưa tìm thấy nguồn nào cho biết thời gian chạy mỗi mẫu hay cách quy đổi cửa sổ sang thời gian của CIC-YNU-IoTMal2026. Hãy tự tính từ timestamp của strace nếu dữ liệu thô còn giữ chúng.
