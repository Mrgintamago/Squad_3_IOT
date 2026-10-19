# Chọn kiến trúc phát lại dữ liệu cho bộ phát hiện Mirai

**Trả lời ngắn:** Các công trình trước bố trí bộ phát hiện mã độc IoT theo ba cách. Cách thứ nhất đặt nó **ngay trên thiết bị**, ví dụ HADES-IoT chặn Mirai ngay khi tiến trình khởi chạy và chỉ tốn khoảng 5,5% bộ nhớ. Cách thứ hai đặt nó **trên gateway/router**, như Kitsune, N-BaIoT, DÏoT và IoTSHIELD; đây là cách phổ biến nhất. Cách thứ ba **chia việc giữa thiết bị và edge**, như hệ thống của Mudgerikar và cộng sự. Hầu hết các hệ thống đã công bố đặt bộ phát hiện trên một gateway đáng tin cậy, và **không công trình nào chạy mô hình ML trên syscall bên trong OpenWrt giả lập rồi đo độ trễ**. Báo cáo đề xuất ba kiến trúc cho đồ án: (1) chạy toàn bộ trên thiết bị, (2) thiết bị thu thập còn edge suy luận và kết hợp dữ liệu mạng, (3) phát lại (replay) dữ liệu của bộ dữ liệu vào một bộ phát hiện viết bằng C chạy trong OpenWrt QEMU. **Khuyến nghị chọn kiến trúc (3) làm kiến trúc chính.** Kiến trúc này đáp ứng đủ bốn yêu cầu của đề bài (thời gian thực, SHAP, IoT giả lập, C), không phải chạy mã độc thật và làm xong được trong khoảng 3–4 tuần. Phần thu thập trực tiếp trên thiết bị của kiến trúc (1) được giữ làm mục tiêu mở rộng. Có một rủi ro cần xử lý trước: mô hình hiện tại gộp 1.147 đặc trưng cho **cả một mẫu**, nên muốn có "thời gian thực" thì phải huấn luyện lại một mô hình chấm **theo từng cửa sổ**.

---

## Cách đọc báo cáo

| Ký hiệu | Ý nghĩa |
|---|---|
| **[preprint]** | Chưa qua bình duyệt (arXiv, Research Square) |
| **[chỉ tóm tắt]** | Chỉ đọc được phần tóm tắt hoặc đoạn trích, chưa đọc toàn văn |
| **[chưa kiểm chứng]** | Chi tiết chưa được xác nhận bằng nguồn gốc hoặc chạy thử |
| **[ước lượng]** | Ước lượng của người viết, không phải số liệu đã công bố |

**Tình trạng repo hiện tại (đã kiểm tra):** mô hình LightGBM viết bằng Python, F1-macro tốt nhất 0,697, dùng 1.147 đặc trưng gộp theo từng mẫu (mean/std/max của mọi cửa sổ cùng Hash). SHAP đã làm xong. Repo chưa đo độ trễ và chưa có mã C. Báo cáo trước ("Phát hiện mã độc IoT bằng C") đã chọn **Treelite + TL2cgen** để xuất mô hình sang C ([TL2cgen docs](https://tl2cgen.readthedocs.io/en/latest/)).

---

## 1. Ba nhóm công trình đặt bộ phát hiện ở ba chỗ khác nhau

### 1a. Trên thiết bị: chặn được sớm nhưng phải chạy với rất ít tài nguyên

**HADES-IoT (AsiaCCS 2019).** HADES-IoT là một module nhân (kernel module) viết bằng C. Nó bắt lời gọi `execve` và chỉ cho chạy những chương trình có trong danh sách trắng (so khớp bằng mã băm SHA256). Danh sách này được học trong khoảng 1 giờ. Hệ thống được thử trên 7 router và camera MIPS/ARM thật, có thiết bị chỉ còn 1,9 MB RAM trống. Nó chặn được Mirai "ngay khi tiến trình khởi chạy", trước khi Mirai kịp quét mạng. Nhược điểm là module phải biên dịch riêng cho đúng phiên bản kernel của từng thiết bị, và hệ thống không dùng ML.
*Số liệu chính:* **khoảng 5,5% bộ nhớ khả dụng, tải CPU thấp, phát hiện 100%** Mirai, IoTReaper và VPNFilter ([arXiv:1905.01027](https://arxiv.org/abs/1905.01027)).

**ebpH (luận văn Carleton 2020).** ebpH dùng eBPF để theo dõi mọi syscall và học các cặp syscall bình thường của từng chương trình. Khi một cặp mới xuất hiện, nó báo bất thường. Hiện ebpH chỉ ghi log, chưa chặn. Hệ thống được đo trên máy x86, chưa đo trên ARM/MIPS, và cần Linux 5.8 trở lên.
*Số liệu chính:* **dưới 1 µs cho mỗi syscall đơn giản**, chậm khoảng 10,6% khi biên dịch kernel ([luận văn ebpH](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)) **[luận văn đại học]**.

**Router nhà dùng eBPF và BERT (Drexel, 2026).** Một cảm biến eBPF trên router thu cả syscall lẫn gói tin. Dữ liệu được mã hóa thành token, đưa qua BERT, rồi chấm bất thường bằng Isolation Forest. Bài báo chọn eBPF vì nó cho dữ liệu "sạch hơn, tốn ít hơn" so với ftrace. Chưa rõ mô hình BERT chạy ngay trên router hay trên một máy khác ([arXiv:2601.00783](https://arxiv.org/abs/2601.00783)) **[preprint]**.

**Khung phát hiện và phòng thủ di động của UZH trên Raspberry Pi 4 (2022).** Mỗi 5 giây, hệ thống đọc bộ đếm sự kiện kernel bằng `perf`, chấm bằng Random Forest viết bằng Python, rồi phản ứng: đổi IP để cắt kết nối C&C hoặc diệt tiến trình mã hóa file. Kết quả phát hiện tốt, nhưng mô hình Python cần gần 90 MB RAM, quá lớn cho một router OpenWrt.
*Số liệu chính:* **F1 trung bình 0,98**, giám sát tốn 1–4% CPU và 6,14 MB, **0,0427 s cho mỗi vector, mô hình chiếm 89,55 MB** ([arXiv:2210.07719](https://arxiv.org/abs/2210.07719)) **[preprint; bản tạp chí IJIS 2023 chỉ tóm tắt]**.

**IDS chọn mô hình theo phần cứng trên Raspberry Pi 3 B+ (2025).** Hệ thống phát hiện qua luồng mạng, không dùng syscall, nhưng là bằng chứng tốt về chi phí của mô hình cây trên ARM. LightGBM cần 74,93 KB flash và 1,13 KB RAM, nhanh gần gấp 3 lần Random Forest và nhanh hơn CNN hơn 10 lần.
*Số liệu chính:* **LightGBM 27 ms/6,75 mJ, RF 70 ms, CNN 300 ms** cho mỗi lần dự đoán ([arXiv:2512.02272](https://arxiv.org/abs/2512.02272)) **[preprint]**.

**strace, công cụ đã dùng để tạo bộ dữ liệu, quá chậm để chạy thường trực.** Mỗi syscall bị dừng hai lần. Trong một bài thử cực đoan, tiến trình bị chậm **442 lần** ([Brendan Gregg](https://www.brendangregg.com/blog/2014-05-11/strace-wow-much-syscall.html)). eBPF trên MIPS cũng không chắc dùng được: JIT eBPF cho MIPS32 được thêm vào ở Linux 5.1 rồi bị gỡ ở 5.5 ([OpenWrt commit](https://lists.infradead.org/pipermail/lede-commits/2020-July/007346.html)).

### 1b. Trên gateway/router: cách phổ biến nhất, nhưng không thấy hoạt động bên trong thiết bị

**Kitsune (NDSS 2018).** Kitsune đặt trên router hoặc cầu nối mạng. Nó tính 115 thống kê gói tin theo 5 cửa sổ thời gian, rồi dùng một nhóm autoencoder nhỏ học trực tuyến. Hệ thống đã được thử với một camera nhiễm Mirai thật.
*Số liệu chính:* bản C++ xử lý **khoảng 5.400 gói/giây trên một lõi Raspberry Pi 3B**, khoảng 1 MB RAM cho 1.000 kết nối ([arXiv:1802.09089](https://arxiv.org/abs/1802.09089)).

**N-BaIoT (IEEE Pervasive Computing 2018).** Mỗi thiết bị có một autoencoder riêng, nhận bản sao lưu lượng từ cổng mirror của switch. Hệ thống chỉ báo động khi đa số cửa sổ liên tiếp bất thường, vì chấm từng gói riêng lẻ gây 5–7% báo động giả.
*Số liệu chính:* **TPR 100%, FPR 0,007, thời gian phát hiện 174±212 ms** với Mirai và BASHLITE trên 9 thiết bị ([arXiv:1805.03409](https://arxiv.org/abs/1805.03409)).

**DÏoT (ICDCS 2019).** Gateway nhận diện loại thiết bị và chạy mô hình GRU. Đám mây gộp trọng số mô hình từ nhiều gateway bằng học liên kết (federated learning). Tác giả cho rằng giám sát ngay trên thiết bị "hiếm khi khả thi".
*Số liệu chính:* **TPR 95,6%, không báo động giả trong 1 tuần**, phát hiện trong 257±194 ms ([arXiv:1804.07474](https://arxiv.org/abs/1804.07474)).

**IoTSHIELD (SBSeg 2026).** Đây là công trình gần đồ án nhất về cách làm: huấn luyện Random Forest bằng Python, chuyển sang C bằng m2cgen, rồi chạy trên router cùng libpcap và tường lửa. Router được giả lập bằng Docker và giới hạn còn 1 lõi 1,15 GHz, 128 MB RAM.
*Số liệu chính:* **hơn 578.000 gói/giây, 36,8 MB RAM, suy luận dưới 1 µs**, F1 99,94% ([PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)) **[bài hội thảo sinh viên dạng tóm tắt mở rộng; dữ liệu trộn CICIDS-2017 và IoT-23 nên điểm gần tuyệt đối cần dè dặt]**.

### 1c. Lai thiết bị và edge: đúng hướng của đồ án nhưng thiếu số liệu công khai

**Mudgerikar, Sharma, Bertino: E-Spion (AsiaCCS 2019) và Edge-Based IDS (ACM TMIS 2020).** Một tác tử nhẹ trên thiết bị thu thông tin tiến trình và syscall, còn phần phân tích chạy trên edge để thiết bị gần như không tốn thêm tài nguyên. Hệ thống được đánh giá trên **3.973 mẫu mã độc IoT và 8 kiểu tấn công không dùng file** ([Crossref](https://api.crossref.org/works/10.1145%2F3382159)) **[chỉ tóm tắt; số liệu độ trễ và chi phí nằm sau tường phí]**.

**Luận văn thạc sĩ AAU 2026 trên chính CIC-YNU-IoTMal.** Luận văn ghép dữ liệu PCAP và SAR theo từng dòng tại gateway, rồi phản ứng theo nấc: ghi log, cảnh báo, chặn, cách ly. Random Forest đạt **F1-macro 0,9766 khi kết hợp, nhưng chỉ 0,4636 khi dùng riêng dữ liệu mạng**. Mirai và Gafgyt vẫn hay bị nhầm với nhau ([AAU](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)) **[chưa bình duyệt; trang tóm tắt do AI sinh từ toàn văn, cần đối chiếu PDF]**.

| Công trình | Chạy trên thiết bị | Chạy trên gateway/edge | Dữ liệu | Con số chính |
|---|---|---|---|---|
| HADES-IoT | Module nhân C | Chỉ nhận cảnh báo | execve | 5,5% bộ nhớ, chặn Mirai khi khởi chạy |
| UZH (RPi4) | Toàn bộ (Python) | – | perf | 0,043 s/vector, 89,55 MB |
| Diab và cs. (RPi3) | Toàn bộ | – | luồng mạng | LightGBM 27 ms |
| Kitsune | – | C++ | gói tin | 5.400 gói/s trên Pi 3B |
| N-BaIoT | – | Autoencoder | pcap mirror | 174 ms để phát hiện |
| DÏoT | – | GRU + học liên kết | gói tin | 257 ms, 0 báo động giả/tuần |
| IoTSHIELD | – | RF chuyển sang C | luồng mạng | dưới 1 µs, 578k gói/s |
| Mudgerikar | Tác tử thu thập | Mô hình | syscall + tiến trình | không có số mở |
| AAU 2026 | (thu SAR) | RF kết hợp | pcap + sar | F1 0,98 so với 0,46 |

**Điều rút ra:** chỉ một bộ phát hiện có tác tử trên thiết bị mới thấy được syscall và tài nguyên. Kết quả của luận văn AAU cho thấy trên bộ dữ liệu này, chỉ dùng dữ liệu mạng là kém hẳn. Các công trình mạng cho thấy cách làm "Python huấn luyện, C suy luận" đã chạy được trên router.

---

## 2. Môi trường thử nghiệm và vòng đời mô hình: tái dùng sandbox của bộ dữ liệu

**Sandbox CIC-YNU-IoTMal (UNBCIC).** Sandbox có ba phần: một bộ quản lý viết bằng FastAPI và MongoDB, các worker Docker chạy QEMU cho từng mẫu (ARM `virt`, MIPS `malta`, MIPSEL, x86), và quy trình hai pha. Pha 1 chạy mẫu dưới `strace -f -tt -T` và `sar 1`, đồng thời bắt gói bằng tshark. Pha 2 khởi động lại máy ảo rồi lấy log ra. **Mặc định máy ảo được nối Internet**, nên nếu dùng lại phải đặt `ALLOW_VM_INTERNET=false` ([README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox); [analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)). Đồ án dùng lại được ảnh kernel và rootfs cùng các lệnh QEMU, chỉ thay "chạy mã độc" bằng "chạy bộ phát hiện". Trang bộ dữ liệu ghi rằng máy ảo chạy OpenWrt, nhưng mã nguồn sandbox không nhắc tên OpenWrt **[chưa kiểm chứng]** ([UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)).

**Gotham (IEEE TDSC 2023).** Gotham là testbed mở đầy đủ nhất: GNS3 dựng mạng, QEMU giả lập router, Docker giả lập 100 thiết bị IoT, và một botnet Mirai biên dịch từ mã nguồn công khai, đã sửa để không thoát ra ngoài phòng lab ([arXiv:2207.13981](https://arxiv.org/abs/2207.13981)). Vì chạy Mirai thật, Gotham không phù hợp với quy tắc an toàn của đồ án, chỉ nên trích làm tham khảo.

**Phát lại dữ liệu thay cho chạy mã độc thật.** Lưu lượng mạng có thể phát lại bằng `tcpreplay`, và `tcprewrite` đổi địa chỉ IP sang dải của phòng lab ([tcpreplay](https://tcpreplay.appneta.com/)). Với syscall và sar thì **chưa có công cụ phát lại chuẩn**. Cách thực tế là viết một chương trình nhỏ đẩy các cửa sổ đặc trưng (hoặc dòng log gốc) vào bộ phát hiện theo đúng nhịp thời gian đã ghi.

**Vòng đời mô hình đề xuất.** Chín bước: dữ liệu → huấn luyện LightGBM → ghi phiên bản (hash của `model.txt`, commit git) → xuất C bằng TL2cgen (`export_srcpkg`) → biên dịch chéo cho từng kiến trúc → **kiểm tra khớp kết quả Python và C** (đặc biệt trên MIPS big-endian) → đưa vào máy ảo → đánh giá bằng phát lại → giải thích bằng SHAP trên máy chủ ([TL2cgen](https://tl2cgen.readthedocs.io/en/latest/_sources/index.rst.txt); [OpenWrt QEMU](https://openwrt.org/docs/guide-user/virtualization/qemu)).

**SHAP nên chạy ở đâu.** Các hệ thống triển khai thật không tính SHAP cho mọi mẫu, chỉ tính cho mẫu bị báo động. Một nghiên cứu cho thấy TreeSHAP trên 5.000 mẫu tốn 700,8 s với Random Forest nhưng chỉ 1,47 s với XGBoost ([arXiv:2608.10349](https://arxiv.org/abs/2608.10349)) **[preprint]**. LightGBM thuộc cùng họ với XGBoost nên tính SHAP cho từng cảnh báo trên máy chủ là khả thi. Không cần tính SHAP trên thiết bị MIPS.

**An toàn.** Rossow và cộng sự (IEEE S&P 2012) yêu cầu các thí nghiệm với mã độc phải đảm bảo an toàn và mô tả rõ cách cô lập. Trong 36 bài báo họ khảo sát, 71% không mô tả biện pháp an toàn ([PDF](https://www.cs.umd.edu/class/fall2022/cmsc614/papers/prudent-malware-experiments.pdf)) **[chỉ đọc mức tóm tắt]**.

---

## 3. Ba kiến trúc đề xuất cho đồ án

Phần chung của cả ba kiến trúc: mô hình LightGBM được xuất sang C bằng TL2cgen và biên dịch tĩnh cho ARM, MIPS và MIPSEL. SHAP luôn chạy bằng Python trên máy chủ. Không có mã độc thật nào được chạy.

### Kiến trúc 1: Toàn bộ trên thiết bị

```mermaid
flowchart LR
  subgraph DEV["Thiết bị OpenWrt QEMU"]
    W["Tiến trình<br/>đang chạy"]
    COL["Bộ thu thập<br/>strace / proc"]
    FE["Trích đặc trưng<br/>cửa sổ (C)"]
    M["Mô hình<br/>LightGBM C"]
    D["Quyết định<br/>k trong m"]
    R["Phản ứng<br/>kill / chặn IP"]
  end
  subgraph HOST["Máy chủ"]
    A["Nhận<br/>cảnh báo"]
    S["SHAP<br/>Python"]
    UI["Bảng điều khiển"]
  end
  W --> COL --> FE --> M --> D --> R
  D -->|"JSON cảnh báo"| A --> S --> UI
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef act fill:#fee2e2,stroke:#991b1b,color:#0f172a
  class W,COL,FE,M,D dev
  class R act
  class A,S,UI host
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

1. **Thành phần và vị trí chạy:** mọi thứ trừ SHAP đều nằm trong máy ảo OpenWrt (ARM `armsr` hoặc MIPS `malta`). Máy chủ chỉ nhận cảnh báo, tính SHAP và hiển thị.
2. **Ngôn ngữ:** bộ thu thập, bộ trích đặc trưng, mô hình và phần phản ứng viết bằng C, đóng thành một file thực thi `detectord`. SHAP và bảng điều khiển viết bằng Python.
3. **Luồng dữ liệu:** syscall của từng tiến trình được đếm theo cửa sổ 20 syscall (giống cách bộ dữ liệu tạo các cột `Call_<syscall>`). Số liệu CPU/RAM/mạng lấy từ `/proc/stat`, `/proc/meminfo`, `/proc/net/dev` mỗi giây để thay `sar`. Mô hình chấm từng cửa sổ. Hệ thống báo động khi có k cửa sổ vượt ngưỡng trong m cửa sổ gần nhất. Khi đó nó gửi JSON lên máy chủ, rồi diệt PID nghi ngờ, trừ các dịch vụ hệ thống như procd, dropbear, uhttpd, netifd.
4. **Đo thời gian thực:** đo `clock_gettime(CLOCK_MONOTONIC)` trước và sau khi suy luận, báo cáo p50/p95/p99. Đo thêm thời gian đến khi phát hiện (TTD), tính từ cửa sổ độc hại đầu tiên đến cảnh báo đầu tiên. Đo CPU% và RSS qua `/proc/self/status`.
5. **An toàn:** muốn thu thập trực tiếp thì phải có tiến trình độc hại thật đang chạy. Nếu không chạy mã độc thật, phần thu thập chỉ kiểm thử được với tiến trình lành tính, còn mẫu Mirai vẫn phải đưa vào bằng phát lại.
6. **Công sức [ước lượng]:** 6–8 tuần. Phần khó nhất là bộ thu thập. strace có thể làm tiến trình chậm hàng trăm lần ([Brendan Gregg](https://www.brendangregg.com/blog/2014-05-11/strace-wow-much-syscall.html)). eBPF trên MIPS chưa chắc dùng được ([OpenWrt commit](https://lists.infradead.org/pipermail/lede-commits/2020-July/007346.html)). Tự viết module nhân như HADES-IoT thì phải khớp đúng phiên bản kernel ([arXiv:1905.01027](https://arxiv.org/abs/1905.01027)).
7. **Ưu điểm:** đúng tinh thần "chạy trên thiết bị IoT", phát hiện và phản ứng ngay tại chỗ, không phụ thuộc kết nối mạng.
8. **Nhược điểm:** đặc trưng do bộ thu thập mới tạo ra phải khớp với đặc trưng của bộ dữ liệu, nếu không thì phải huấn luyện lại. Mirai có module diệt tiến trình khác nên có thể diệt luôn bộ phát hiện ([arXiv:2104.09041](https://arxiv.org/abs/2104.09041)). Rủi ro kỹ thuật cao.

### Kiến trúc 2: Thiết bị thu thập, edge suy luận, kết hợp dữ liệu mạng

```mermaid
flowchart LR
  subgraph DEV["Thiết bị OpenWrt QEMU"]
    AG["Tác tử C<br/>đếm syscall + proc"]
  end
  subgraph EDGE["Gateway / edge"]
    RX["Nhận vector<br/>đặc trưng"]
    HM["Mô hình host<br/>LightGBM C"]
    CAP["Bắt gói<br/>libpcap"]
    NM["Mô hình mạng<br/>luồng C"]
    FU["Kết hợp muộn<br/>max / trọng số"]
  end
  subgraph HOST["Máy chủ"]
    S["SHAP<br/>từng mô hình"]
    UI["Bảng điều khiển"]
  end
  AG -->|"0,5–1,5 KB/cửa sổ"| RX --> HM --> FU
  DEV -.->|"lưu lượng mạng"| CAP --> NM --> FU
  FU --> S --> UI
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef edge fill:#fef3c7,stroke:#92400e,color:#0f172a
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  class AG dev
  class RX,HM,CAP,NM,FU edge
  class S,UI host
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style EDGE fill:#FAFAFA,stroke:#BDBDBD
  style HOST fill:#FAFAFA,stroke:#BDBDBD
```

1. **Thành phần và vị trí chạy:** thiết bị chỉ chạy một tác tử thu thập nhỏ. Gateway (một máy ảo OpenWrt thứ hai hoặc chính máy chủ) chạy hai mô hình: mô hình host chấm syscall + sar, mô hình mạng chấm luồng gói tin từ pcap. Máy chủ tính SHAP riêng cho từng mô hình. Mô hình này tương tự cách làm của Mudgerikar ([Crossref](https://api.crossref.org/works/10.1145%2F3382159)) và IoTSHIELD ([PDF](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)).
2. **Ngôn ngữ:** tác tử viết bằng C. Hai mô hình là C sinh từ TL2cgen. Bộ bắt gói dùng libpcap (C). Phần kết hợp có thể viết bằng C hoặc Python.
3. **Luồng dữ liệu:** mỗi cửa sổ, tác tử gửi một vector đặc trưng khoảng 0,5–1,5 KB **[ước lượng]**. Gateway lấy điểm của hai mô hình rồi **kết hợp muộn**: lấy giá trị lớn nhất, trung bình có trọng số, hoặc hồi quy logistic xếp chồng. Kết hợp muộn không cần căn thời gian giữa hai luồng dữ liệu, và vẫn chạy được khi thiếu một nguồn.
4. **Đo thời gian thực:** ngoài độ trễ suy luận, phải đo thêm độ trễ mạng từ thiết bị đến gateway, và kiểm tra tốc độ xử lý gói lớn hơn tốc độ gói đến. Kitsune đặt đúng yêu cầu này cho hệ thống của mình ([arXiv:1802.09089](https://arxiv.org/abs/1802.09089)).
5. **An toàn:** pcap phát lại bằng `tcpreplay` vào một cầu mạng cô lập, sau khi đổi IP bằng `tcprewrite` ([tcpreplay](https://tcpreplay.appneta.com/)). Phần host vẫn phải phát lại như kiến trúc 3.
6. **Công sức [ước lượng]:** 6–9 tuần. Phải huấn luyện thêm một mô hình mạng và tính đặc trưng luồng trong C. Theo trang bộ dữ liệu, PCAP chỉ có 40 đặc trưng đã xử lý, còn FAQ lại nói không phát hành pcap gốc ([UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)) **[mâu thuẫn trên trang, chưa kiểm chứng]**. Nếu không có pcap gốc thì không phát lại được gói thật.
7. **Ưu điểm:** thiết bị gần như không tốn CPU cho mô hình. Có cả góc nhìn host lẫn mạng, khớp với kết quả F1 0,98 so với 0,46 của luận văn AAU ([AAU](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html)).
8. **Nhược điểm:** nhiều thành phần nhất. Nếu mạng hoặc gateway gặp sự cố thì hệ thống không phát hiện được gì. Phần "C trên thiết bị" mỏng, vì mô hình không chạy trên thiết bị.

### Kiến trúc 3: Phát lại dữ liệu vào bộ phát hiện C trên OpenWrt (khuyến nghị)

```mermaid
flowchart LR
  subgraph IN["① Máy chủ: phát lại dữ liệu"]
    direction TB
    PQ["Dữ liệu test<br/>chia theo Hash"]
    RF["replay_feeder<br/>Python"]
    PQ --> RF
  end
  subgraph DEV["② Thiết bị ảo OpenWrt QEMU ARM / MIPS"]
    direction TB
    RCV["Nhận cửa sổ<br/>t_recv"]
    M["LightGBM C<br/>TL2cgen"]
    D["Quyết định<br/>k trong m"]
    LOG["Log độ trễ<br/>CPU, RAM"]
    RCV --> M --> D
    M --> LOG
  end
  subgraph OUT["③ Máy chủ: giải thích"]
    direction TB
    S["SHAP cho<br/>cửa sổ bị báo"]
    UI["Bảng điều khiển<br/>+ độ trễ"]
    S --> UI
  end
  RF -->|"TCP, không Internet"| RCV
  D -->|"kết quả + t_pred"| S
  classDef host fill:#dcfce7,stroke:#166534,color:#0f172a
  classDef dev fill:#dbeafe,stroke:#1e40af,color:#0f172a
  classDef data fill:#f3e8ff,stroke:#6b21a8,color:#0f172a
  class PQ data
  class RF,S,UI host
  class RCV,M,D,LOG dev
  style IN fill:#FAFAFA,stroke:#BDBDBD
  style DEV fill:#FAFAFA,stroke:#BDBDBD
  style OUT fill:#FAFAFA,stroke:#BDBDBD
```

1. **Thành phần và vị trí chạy:** máy chủ đọc các cửa sổ đặc trưng của tập test (mẫu Mirai và mẫu lành tính không có trong tập train) rồi gửi vào máy ảo. Trong máy ảo OpenWrt, chương trình `detectord` nhận từng cửa sổ, chấm điểm, ra quyết định và gửi kết quả về. Máy chủ tính SHAP cho các cửa sổ bị báo động và hiển thị. Cách làm này dựng theo "kiến trúc A" trong ghi chú nghiên cứu, dùng lại lệnh QEMU của sandbox UNBCIC ([analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)).
2. **Ngôn ngữ:** `detectord` viết bằng C (mã sinh từ TL2cgen cộng khoảng 200 dòng tự viết), biên dịch tĩnh bằng toolchain chéo. Bộ phát lại, SHAP và bảng điều khiển viết bằng Python.
3. **Luồng dữ liệu:** bộ phát lại gửi cửa sổ theo nhịp gốc hoặc nhanh gấp N lần. Máy ảo trả kết quả kèm hai mốc thời gian. Cùng các dòng đó cũng được chấm bằng LightGBM Python, để vừa kiểm tra C và Python ra cùng kết quả, vừa so sánh tốc độ.
4. **Đo thời gian thực:** (a) độ trễ suy luận `t_pred − t_recv`, báo cáo p50/p95/p99; (b) **TTD** tính bằng số cửa sổ và số giây, từ cửa sổ Mirai đầu tiên đến cảnh báo đầu tiên; (c) thông lượng (cửa sổ/giây), phải lớn hơn tốc độ sinh cửa sổ; (d) RSS, CPU%, kích thước file nhị phân. QEMU TCG chậm khoảng 10 lần so với máy thật ([Linaro](https://www.linaro.org/blog/qemu-a-tale-of-performance-analysis/)), nên chỉ được ghi là "độ trễ giả lập" và chỉ so sánh tương đối (C với Python, ARM với MIPS).
5. **An toàn:** máy demo không chứa file mã độc nào, chỉ có parquet/CSV đặc trưng. QEMU dùng `-netdev user,restrict=on` hoặc tap host-only, không có NAT ra ngoài.
6. **Công sức [ước lượng]:** 3–4 tuần, phần lớn là huấn luyện mô hình theo cửa sổ và dựng máy ảo OpenWrt.
7. **Ưu điểm:** ít rủi ro nhất, dễ lặp lại để hội đồng kiểm tra, và kết quả từ C phải khớp với kết quả offline. Đáp ứng đủ bốn yêu cầu của đề bài.
8. **Nhược điểm:** đặc trưng được trích sẵn, thiết bị không tự thu syscall. Hội đồng có thể hỏi "thế có phải thời gian thực không?". Câu trả lời là bản mở rộng A2: phát lại **dòng log strace/sar gốc** kèm mốc thời gian, rồi để một bộ trích đặc trưng viết bằng C trên thiết bị tự tạo cửa sổ. Bản này cần thêm phép thử chứng minh đặc trưng tạo ra giống hệt parquet. Tuy nhiên chưa rõ CIC có phát hành log gốc hay không, vì repo hiện chỉ có parquet đã xử lý.

---

## 4. So sánh ba kiến trúc

| Tiêu chí | 1. Toàn bộ trên thiết bị | 2. Thiết bị + edge + mạng | 3. Phát lại vào C trên OpenWrt |
|---|---|---|---|
| Độ khó | Cao | Cao | Trung bình |
| Thời gian [ước lượng] | 6–8 tuần | 6–9 tuần | 3–4 tuần |
| Thời gian thực | Có, thu thập trực tiếp | Có, cộng thêm độ trễ mạng | Có, đo trên dữ liệu phát lại |
| SHAP | Trên máy chủ, theo cảnh báo | Trên máy chủ, cho từng mô hình | Trên máy chủ, theo cảnh báo |
| Chạy trên IoT giả lập | Đầy đủ | Chỉ có tác tử | Mô hình chạy trong OpenWrt |
| Suy luận bằng C | Toàn bộ chuỗi | Chạy trên gateway | Chạy trên thiết bị |
| Không chạy mã độc thật | Khó: muốn thu thập trực tiếp cần tiến trình độc hại | Được, nếu có pcap gốc | Được hoàn toàn |
| Rủi ro chính | Bộ thu thập chậm, đặc trưng không khớp, eBPF trên MIPS | Thiếu pcap gốc, nhiều thành phần | Bị hỏi "có thật sự thời gian thực?" |

---

## 5. Khuyến nghị: làm kiến trúc 3 trước, mở rộng dần sang kiến trúc 1

**Chọn kiến trúc 3 làm kiến trúc chính**, vì bốn lý do. Thứ nhất, kiến trúc này đáp ứng đủ bốn yêu cầu với ít rủi ro nhất. Mô hình chạy bằng C bên trong OpenWrt ARM/MIPS, độ trễ và TTD được đo bằng số, SHAP giải thích từng cảnh báo. Thứ hai, nó tuân thủ hoàn toàn quy tắc không chạy mã độc. Gotham và sandbox UNBCIC đều phải chạy Mirai thật và tốn nhiều công sức để cô lập ([arXiv:2207.13981](https://arxiv.org/abs/2207.13981); [README](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)). Thứ ba, nút thắt thật của "thời gian thực" không nằm ở mô hình. Một mô hình cây biên dịch sang C chỉ mất cỡ micro-giây đến mili-giây ([arXiv:2512.02272](https://arxiv.org/abs/2512.02272) **[preprint]**). Nút thắt nằm ở chỗ cần bao nhiêu cửa sổ để kết luận, và kiến trúc 3 đo đúng con số đó. Thứ tư, mọi thành phần của kiến trúc 3 đều dùng lại được nếu sau này mở rộng sang kiến trúc 1.

**Mục tiêu mở rộng, theo thứ tự:** (a) bản A2, phát lại log gốc và trích đặc trưng bằng C trên thiết bị, nếu có log gốc; (b) một bộ thu thập trực tiếp nhỏ chỉ đọc `/proc` (thay cho sar), chạy với tiến trình lành tính để đo chi phí thu thập; (c) phần mạng của kiến trúc 2 ghi vào hướng phát triển. Học liên kết (federated learning) chỉ nên nhắc ở phần tổng quan. Nó chỉ có ích khi có nhiều nơi giữ dữ liệu riêng tư, và LightGBM không hỗ trợ sẵn ([arXiv:1804.07474](https://arxiv.org/abs/1804.07474); [arXiv:2104.09994](https://arxiv.org/abs/2104.09994)).

**Việc bắt buộc trước khi bắt đầu.** Mô hình hiện tại cho F1 0,697 trên 1.147 đặc trưng gộp **cả mẫu**, nên chỉ đưa ra quyết định khi mẫu đã chạy xong. Cần huấn luyện một mô hình **Mirai/lành tính chấm theo cửa sổ**, dùng ít đặc trưng (top 50–200 theo SHAP, chỉ chọn trên tập train), và chia dữ liệu theo Hash. Lý do: chia ngẫu nhiên theo dòng làm rò rỉ dữ liệu trên bộ dữ liệu này, và có tới 15,8% mã nhị phân độc hại không bị phát hiện ([Research Square](https://www.researchsquare.com/article/rs-10427932) **[preprint, chỉ tóm tắt]**). Mô hình nhỏ hơn cũng làm mã C nhỏ hơn và chạy nhanh hơn. Cắt bớt đặc trưng nhiều khả năng có tác dụng lớn hơn đổi sang mô hình khác **[suy luận của người viết]**.

---

## 6. Đóng góp mới: những khoảng trống tài liệu chưa lấp

Khi tìm tài liệu, nhóm không thấy công trình nào làm những việc dưới đây. Đồ án có thể nêu chúng làm đóng góp, kèm lưu ý "trong phạm vi đã tra cứu".

| # | Khoảng trống | Bằng chứng |
|---|---|---|
| 1 | Chưa có bộ phát hiện ML trên **đặc trưng đếm syscall** chạy bên trong OpenWrt (QEMU hay máy thật) và **có đo độ trễ** | Ghi chú về kiến trúc trên thiết bị: HADES-IoT dùng danh sách trắng, không dùng ML; UZH chạy trên RPi4, không phải OpenWrt ([arXiv:1905.01027](https://arxiv.org/abs/1905.01027); [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)) |
| 2 | Chưa có testbed mở nào **kết hợp OpenWrt QEMU với suy luận ML trên thiết bị** dùng syscall | Gotham dùng Docker và GNS3; IoTSHIELD dùng Docker giới hạn tài nguyên; Kitsune dùng Pi 3 thật ([arXiv:2207.13981](https://arxiv.org/abs/2207.13981); [IoTSHIELD](https://sol.sbc.org.br/index.php/sbseg_estendido/article/download/44507/44270/)) |
| 3 | Chưa có công bố nào về độ trễ suy luận của LightGBM xuất sang C trên ARM/MIPS giả lập | Tài liệu TL2cgen chỉ hướng dẫn "chạy cmake trên máy đích", không có benchmark ([TL2cgen](https://tl2cgen.readthedocs.io/en/latest/_sources/index.rst.txt)) |
| 4 | Chưa có số liệu đo độ trễ SHAP cho từng cảnh báo trên phần cứng cỡ router | [arXiv:2608.10349](https://arxiv.org/abs/2608.10349) không nêu phần cứng **[preprint]** |
| 5 | Chưa có công trình kết hợp cửa sổ strace với luồng mạng cho IoT | Các nghiên cứu kết hợp hiện có dùng audit log, sar hoặc telemetry phần cứng ([AAU](https://projekter.aau.dk/ai-based-intrusion-detection-for-iot-networks-a88278a3.html); [Bristol ICISSP 2026](https://research-information.bris.ac.uk/en/publications/multi-modal-model-for-embedding-network-and-audit-data-for-iot-an/)) |

Khoảng trống 1 và 2 là đóng góp chính mà kiến trúc 3 lấp được trực tiếp. Khoảng trống 3 là một bảng kết quả đồ án tự sinh ra.

---

## 7. Kế hoạch 5 bước gắn với thư mục repo

| Bước | Việc | Thư mục, file mới | Thời gian [ước lượng] |
|---|---|---|---|
| 1 | Mô hình Mirai/lành tính chấm theo cửa sổ: chọn top-K đặc trưng theo SHAP trên tập train, chia theo Hash, vẽ đường F1 theo số cửa sổ | `src/window_model.py`, `src/select_features.py` | 4–5 ngày |
| 2 | Xuất sang C và kiểm tra khớp kết quả: `model.txt` → Treelite → `tl2cgen.export_srcpkg`, viết `detectord.c` (nhận cửa sổ qua TCP/stdin, đo `clock_gettime`). So C với Python: tỉ lệ trùng nhãn ≥ 99,9% | `src/export_to_c.py`, `c/model/`, `c/detectord.c`, `c/Makefile` | 4 ngày |
| 3 | Dựng thiết bị giả lập: biên dịch tĩnh bằng toolchain chéo trong WSL; khởi động OpenWrt `armsr` và `malta` (le/be) với `-m 64…256`, mạng `restrict=on` | `emu/build_cross.sh`, `emu/run_openwrt.sh` | 4–5 ngày |
| 4 | Phát lại và đo: gửi cửa sổ test vào máy ảo, thu p50/p95/p99, TTD, thông lượng, RSS, CPU; so Python với C, ARM với MIPS | `emu/replay_feeder.py`, `outputs/latency/` | 3–4 ngày |
| 5 | SHAP cho từng cảnh báo và bảng điều khiển demo; viết chương kiến trúc, an toàn (trích Rossow) và đóng góp mới | `src/explain_alert.py`, `demo/` | 3–4 ngày |

---

## Kết luận

Câu hỏi "đặt bộ phát hiện ở đâu" đã có câu trả lời trong tài liệu: ở gateway nếu chỉ dùng dữ liệu mạng, và ở trên thiết bị nếu muốn thấy syscall. Câu hỏi còn bỏ ngỏ là liệu một mô hình ML trên syscall có chạy được bên trong chính môi trường OpenWrt đã tạo ra bộ dữ liệu không, và nhanh đến đâu. Kiến trúc 3 trả lời câu hỏi đó bằng số đo mà không cần chạm vào mã độc thật. Đó là lý do nó vừa an toàn, vừa có điểm mới để bảo vệ trước hội đồng.

Thông điệp nên trình bày với giảng viên: rủi ro lớn nhất không nằm ở C hay QEMU, mà nằm ở việc chuyển mô hình từ "gộp cả mẫu" sang "chấm từng cửa sổ". Nếu F1 theo cửa sổ thấp hơn nhiều so với 0,697, đồ án cần báo cáo thẳng thắn đường cong F1 theo thời gian quan sát và tách riêng nhóm mẫu Mirai "ngủ". Hội đồng sẽ đánh giá cao một con số trung thực về độ trễ phát hiện hơn một F1 cao nhưng không triển khai được.
