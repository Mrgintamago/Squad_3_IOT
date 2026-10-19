# Kiến trúc testbed giả lập để phát hiện mã độc IoT và vòng đời học máy từ đầu đến cuối (phạm vi demo của đồ án)

Bối cảnh: đồ án tốt nghiệp. Mô hình LightGBM (1147 đặc trưng) train trên CIC-YNU-IoTMal 2026 để phát hiện Mirai. Mục tiêu: chạy suy luận trên thiết bị OpenWrt ARM/MIPS giả lập bằng QEMU, với suy luận tăng tốc bằng C/C++ và giải thích bằng SHAP. Quy tắc an toàn: không chạy mã độc thật; phát lại (replay) dữ liệu ghi sẵn trong bộ dữ liệu.

## Q1. UNBCIC/CIC-YNU-IoTMal-Sandbox: kiến trúc, luồng dữ liệu, và có dùng lại làm testbed demo được không

### Ý chính
Sandbox có ba phần: một bộ quản lý FastAPI+MongoDB, các worker Docker privileged mà mỗi worker khởi động một máy ảo QEMU cho mỗi mẫu (ARM/MIPS/MIPSEL/x86), và một quy trình chạy hai pha (thu dữ liệu, rồi lấy dữ liệu ra) sinh ra strace.log, sar.out, network.pcap và qemu.log. Image máy khách, dòng lệnh QEMU và cách gọi các bộ ghi của nó dùng lại trực tiếp được làm "thiết bị giả lập" cho demo. Tuy nhiên việc của nó là kích nổ mã độc, và máy ảo mặc định có internet, nên demo nên giữ lớp máy ảo/bộ ghi và thay "chạy mã độc" bằng "chạy bộ phát hiện và đưa vào dữ liệu phát lại".

### Dẫn chứng
- Thành phần: **sandbox-manager** (FastAPI và MongoDB: hàng đợi việc lưu bền, giao việc cho worker, lưu file kết quả nén); **sandbox-worker** (nút QEMU: nhận việc, nhận dạng kiến trúc ELF, khởi động máy ảo tương ứng, chạy mẫu, trả về file zip); **docker-compose.yml** (MongoDB, bộ quản lý ở cổng 8011, mặc định một worker). — [README UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Luồng dữ liệu: mẫu được đưa vào hàng đợi qua `/init-queue` (quét hàng loạt thư mục `/malware` gắn chỉ đọc) hoặc `/submit-file`. Worker hỏi định kỳ, nhận việc, rồi chạy Pha 1 (khởi động máy ảo, cấu hình mạng, chạy mẫu dưới strace/sar/tshark, tắt máy) và Pha 2 (khởi động lại, chép strace.log và sar.out ra, tắt máy). File zip được gửi về bộ quản lý và đọc lại qua `/status`, `/results`, `/results/{task_id}`. Có hai pha để "các file log ghi trong máy ảo được ghi hết xuống ổ đĩa ảo trước khi thu." — [README sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Đầu ra mỗi mẫu: `strace.log` (toàn bộ chuỗi syscall), `sar.out` (CPU/bộ nhớ/I/O lấy mẫu mỗi 1 s), `network.pcap` (card tap), `qemu.log`. — [README sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Cách ly: mặc định máy ảo có internet thật "theo thiết kế". Worker là container `privileged` nối một card tap vào mạng container `192.168.40.0/24`. Giới hạn đã biết: mã độc có thể chạm tới các container khác trên `sandboxnet`. Đặt `ALLOW_VM_INTERNET=false` sẽ thêm luật iptables FORWARD (cho tap0 tới IP của worker, chặn phần còn lại), và khi đó pcap "chỉ chứa các lần thử kết nối, không có phản hồi". Giấy phép: Apache-2.0. — [README sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Bố cục worker: thư mục theo kiến trúc `ARM/ MIPS/ MIPSEL/ x86/`, mỗi thư mục có `image.zip` chứa nhân (`zImage` / `vmlinux`) và `root.ext4`. Điểm vào: `poller.py` (chế độ kéo), `server.py` (FastAPI chế độ đẩy, cũng phục vụ endpoint cho máy khách tải file và tải log lên), `run.sh`. Phần tự động hóa QEMU nằm trong `service/analysis.py`. Máy chủ cần tshark, sar, tunctl. — [README sandbox-worker](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/tree/main/sandbox-worker)
- Lệnh QEMU chính xác (`ARCH_CONFIGS` trong analysis.py):
  - ARM: `qemu-system-arm -M virt-2.9 -kernel {kernel} -no-reboot -nographic -device virtio-net-pci,netdev=net1 -netdev tap,id=net1,ifname=tap0,script=no,downscript=no -drive file={rootfs},if=virtio,format=raw -append "root=/dev/vda"`
  - MIPS: `qemu-system-mips -M malta -kernel {kernel} -hda {rootfs} -append "root=/dev/sda" -nographic -no-reboot -device pcnet,netdev=net0 -netdev tap,...`
  - MIPSEL/x86: `qemu-system-mipsel|i386 -m 512 -kernel ... -hda ...`, card mạng pcnet trên tap.
  - Thời gian chờ khởi động: ARM 100 s, MIPS 30 s, MIPSEL 30 s, x86 20 s.
  - Bộ ghi trong máy khách: `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec` và `sar -o sar.out 1`. Bộ ghi trên máy chủ: `tshark -i tap0 -w network.pcap`.
  - Mẫu được kéo vào máy khách bằng curl từ `http://{worker_ip}:{port}/get-task/{id}/file`.
  - Nguồn: [analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)
- Trang bộ dữ liệu nói sandbox "chạy file mã độc trong máy ảo QEMU cài OpenWrt". Trang liệt kê ARM, MIPS, MIPSEL và x86, khoảng 10.000 mẫu từ IoTPOT, và mẫu lành tính sinh bằng LLM. Các họ: Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami. Dữ liệu phát hành dạng .parquet đã xử lý theo từng kiến trúc: PCAP có 40 đặc trưng; SAR/STRACE có 461 (ARM), 392 (MIPS/MIPSEL) hoặc 409 (x86) đặc trưng. — [Trang bộ dữ liệu CIC-YNU-IoTMal 2026](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Chỗ mâu thuẫn trên trang bộ dữ liệu: nhắc tới "tám loại mã độc" nhưng chỉ kể tên bảy; nói có cung cấp PCAP trong khi FAQ nói không cung cấp PCAP thô; và FAQ có vẻ mô tả một bộ dữ liệu khác. — [Trang bộ dữ liệu](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Một preprint trên Research Square về bộ dữ liệu (20.273 file; PCAP cộng SAR 1 s cộng STRACE) báo cáo chia ngẫu nhiên theo dòng làm rò rỉ giữa train và test, và khi chia theo từng file thì 15,8% file tấn công không bị phát hiện. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)

### Suy luận
- **Kế hoạch dùng lại (khuyến nghị):** giữ `image.zip` theo kiến trúc (nhân + root.ext4), các dòng lệnh QEMU, và hệ thống đường ống tap/tshark/sar. Đổi "tải trọng" từ file ELF mã độc thành (a) file bộ phát hiện đã biên dịch chéo cộng (b) một bộ phát lại (replay-feeder) truyền các cửa sổ đặc trưng đã trích sẵn (hoặc các dòng strace/sar thô) từ bộ dữ liệu. Mẫu hai pha "khởi động → chạy → khởi động lại → lấy log ra" có thể dùng lại để thu log độ trễ/CPU của chính bộ phát hiện. Hàng đợi bộ quản lý/MongoDB là không bắt buộc cho demo; một script shell hoặc một lần gọi `poller.py` là đủ.
- Chạy với `ALLOW_VM_INTERNET=false`, hoặc tốt hơn là không nối cầu mạng gì cả (QEMU `-netdev user` không có truy cập ra ngoài, hoặc tap chỉ nối với máy chủ). Không có mã độc chạy, nhưng việc này vẫn bỏ được mặc định "có internet theo thiết kế".
- Cả README lẫn analysis.py đều không nhắc tên OpenWrt; chỉ trang bộ dữ liệu nhắc. Máy ARM `virt` với `zImage` và `root.ext4` trên virtio, và MIPS `malta` với `vmlinux`, khớp với cách khởi động target armvirt/malta của OpenWrt (xem Q3), ủng hộ khẳng định là OpenWrt. Đây là suy luận, chưa phải sự thật đã xác nhận.
- Rủi ro lệch đặc trưng: đặc trưng của bộ dữ liệu được tính từ log strace/sar *ngoại tuyến*. Bộ phát hiện trên thiết bị phải tái tạo đúng cách trích đặc trưng (kích thước cửa sổ, cách gộp) bằng C, hoặc nhận thẳng các dòng đặc trưng đã trích sẵn. Với demo, phát lại các dòng parquet đã trích sẵn là đường ít rủi ro nhất. Phát lại log thô cộng trích đặc trưng trên thiết bị là mục tiêu mở rộng "thời gian thực".

### Còn thiếu
- Giá trị `analysis_duration` và `post_analysis_wait` nằm trong file cấu hình và không thấy được, nên chưa biết mỗi mẫu chạy bao lâu. Không tìm thấy mã trích đặc trưng theo cửa sổ (cách các dòng parquet được tạo từ strace/sar) trong repo sandbox.
- Phiên bản OpenWrt và nguồn gốc image máy khách không được ghi lại.

## Q2. Các testbed bảo mật IoT đã công bố (QEMU/Docker/GNS3/Mininet) có giả lập Mirai, và kiến trúc của chúng

### Ý chính
Gotham (IEEE TDSC 2023) là tài liệu tham khảo mở đầy đủ nhất. Nó dùng GNS3 cho mạng, Docker cho các nút IoT, kẻ tấn công và máy chủ, QEMU cho router, và một botnet Mirai biên dịch từ mã nguồn công khai, được vá để chạy trong lab kín. Các lựa chọn nhẹ hơn: IoT-Flock (bộ sinh lưu lượng MQTT/CoAP lành tính/tấn công), Mininet-IoT / Mininet-WiFi (giả lập mạng gọn nhẹ), và IoTGemini (lưu lượng thiết bị tổng hợp bằng GAN). Tất cả vẫn chạy hoặc tổng hợp tấn công; không cái nào chỉ thuần phát lại một bộ dữ liệu sandbox.

### Dẫn chứng
- **Testbed Gotham** (Sáez-de-Cámara và cộng sự, IEEE TDSC, đăng trực tuyến 22/2/2023, doi 10.1109/TDSC.2023.3247166):
  - Kịch bản: 100 thiết bị giả lập (MQTT, CoAP, RTSP), 30 switch, 10 router, ba tác nhân đe dọa, bao trùm toàn bộ vòng đời Mirai cộng các tấn công DoS, quét và tấn công giao thức IoT. — [arXiv 2207.13981](https://arxiv.org/abs/2207.13981)
  - Cài đặt: GNS3 quản lý tầng mạng. "Máy ảo QEMU để giả lập router và container Docker để giả lập mọi nút IoT, kẻ tấn công, máy chủ và switch."
  - Pipeline: **bộ tạo mẫu** (build Dockerfile và image máy ảo thành mẫu thiết bị GNS3) → **bộ dựng topo** (tạo nút và liên kết qua REST API của GNS3) → **bộ sinh kịch bản** (khởi động nút theo thứ tự, đặt hạn mức CPU/bộ nhớ và giới hạn băng thông, bật/tắt bắt gói trên các liên kết).
  - GNS3 chỉ giới hạn CPU/RAM cho nút QEMU, nên Gotham gọi API Docker để giới hạn container. — [PDF bài Gotham](https://arxiv.org/pdf/2207.13981)
  - Lựa chọn thiết kế: chọn Docker thay vì Mininet vì các host Mininet dùng chung hệ thống file và Mininet "giới hạn được CPU… [nhưng] không hỗ trợ giới hạn bộ nhớ". Với mã độc thật, Docker cho "cách ly toàn diện hơn". — [PDF Gotham](https://arxiv.org/pdf/2207.13981)
  - Các nút Mirai: bot, C&C (có MySQL), bộ nghe kết quả quét, bộ nạp (file tải xuống cho 9 kiến trúc), và một máy chủ tải HTTP. Chúng được build từ mã nguồn Mirai công khai với các bản vá: (i) DNS 8.8.8.8 viết cứng được thay bằng DNS của lab; (ii) địa chỉ bộ nạp đổi sang địa chỉ trong lab; (iii) bỏ các chỉ thị chế độ debug để quét và tấn công vẫn chạy khi ghi log; (iv) bộ sinh IP ngẫu nhiên được vá về dải của testbed. Nền tảng "có thể cô lập hoàn toàn khỏi mạng và nhờ đó ngăn tấn công lan ra". — [PDF Gotham](https://arxiv.org/pdf/2207.13981)
  - Bài gợi ý dùng mức dùng CPU và bộ nhớ của từng nút làm số đo bổ sung. — [PDF Gotham](https://arxiv.org/pdf/2207.13981)
  - Mã nguồn: [github.com/xsaga/gotham-iot-testbed](https://github.com/xsaga/gotham-iot-testbed) (trích là tham khảo [20] trong bài).
- Một bài tổng quan về testbed giả lập botnet P2P ghi nhận Gotham được cô lập khỏi internet nhưng phê bình khả năng tái tạo vì tài liệu chưa đầy đủ. — [Tổng quan BEEI](https://beei.org/index.php/EEI/article/download/8654/4227)
- **Kumar & Lim, "A Secure Contained Testbed for Analyzing IoT Botnets"** (TRIDENTCOM 2018): dựa trên DETERlab, có dịch vụ DHCP/DNS, CnC của Mirai và máy chủ scanListen/loader, "dựng trong môi trường kín an toàn". — [arXiv 1906.07175](https://arxiv.org/abs/1906.07175)
- Kumar & Lim, "Early Detection of Mirai-Like IoT Bots in Large-Scale Networks": dùng một cụm máy tính cô lập và được mô tả là testbed có kiểm soát giả lập hành vi Mirai thật. — [arXiv 1901.04805](https://arxiv.org/pdf/1901.04805)
- **IoT-Flock** (Ghazanfar, Hussain và cộng sự, 2020): bộ sinh lưu lượng IoT mã nguồn mở cho MQTT và CoAP. Dựng kịch bản từ thiết bị tùy biến, sinh lưu lượng bình thường và độc hại trên mạng thật, có chế độ GUI và console, nhập/xuất kịch bản dạng XML. Mã nguồn: ThingzDefense/IoT-Flock. — [arXiv 2004.00844](https://arxiv.org/abs/2004.00844); được dùng sau này trong [Springer SN Comp. Sci. 2024](https://link.springer.com/article/10.1007/s42979-024-02830-4)
- **IoTGemini** (Li, Li và cộng sự, IEEE TMC 2024): một Module mô hình hóa thiết bị lập hồ sơ các chức năng thiết bị; một Module sinh lưu lượng dùng GAN chuỗi gói (PS-GAN) tạo lưu lượng khớp từng trường của gói và thứ tự gói. Đánh giá trên testbed IoT thật. — [Bản ghi NSF PAR](https://par.nsf.gov/biblio/10525943-iotgemini-modeling-iot-network-behaviors-synthetic-traffic-generation)
- **Mininet-IoT** (Setiawan và cộng sự, IoTaIS 2020): mở rộng Mininet với thiết bị IoT ảo hóa và driver 802.15.4; báo cáo mất gói trung bình >15% với 6LoWPAN dưới SDN ONOS. **Framework 6LoWPAN Mininet-WiFi** (Buzura và cộng sự, AQTR 2022) được đề xuất làm nền cho nghiên cứu bảo mật. Không tìm thấy bài nào dùng riêng Mininet-IoT để đánh giá IDS. — [Danh mục CPS-VO](https://archive.cps-vo.org/taxonomy/term/17916)
- DDoSim (ns-3 cộng Docker) giả lập botnet IoT, nhưng phần kiểm chứng tập trung vào botnet lỗi bộ nhớ, không phải Mirai. — [ResearchGate](https://www.researchgate.net/publication/373033558_Creating_a_Large-scale_Memory_Error_IoT_Botnet_Using_NS3DockerEmulator)

### Suy luận
- **Kiến trúc B, "mạng IoT giả lập" (kiểu Gotham), điều chỉnh để không có mã độc thật:**
  ```
  [Máy chủ GNS3 / docker-compose]
   ├─ container nút IoT (MQTT/CoAP lành tính: IoT-Flock)
   ├─ máy ảo "gateway" OpenWrt trên QEMU ── chạy bộ phát hiện (thư viện C) + bộ trích đặc trưng
   ├─ container "kẻ tấn công" ── tcpreplay các cửa sổ pcap Mirai (không chạy file nào)
   └─ bộ thu: tshark trên các liên kết, sar/psutil, log bộ phát hiện → dashboard (SHAP trên máy chủ)
   không có đường lên / không NAT ra internet
  ```
  Kiến trúc này cho thấy một demo mức mạng. Nó chỉ bao được nhóm đặc trưng PCAP, vì đặc trưng syscall/SAR không thể tạo ra bằng cách phát lại gói tin.
- Cách vá Mirai của Gotham là tài liệu tham khảo cho một lab có giám sát, nhưng quy tắc an toàn của dự án (không dùng mã độc thật) loại trừ việc chạy nó.

### Còn thiếu
- Không tìm thấy testbed mở nào kết hợp OpenWrt-trong-QEMU *và* suy luận học máy trên thiết bị với đặc trưng syscall. Thiết kế của ta sẽ là mới và nên mô tả như vậy.
- Phiên này chưa xem mã nguồn Gotham, ngoài những gì bài báo nói về nó.

## Q3. Phương pháp phát lại dữ liệu (mạng và syscall) để đánh giá bộ phát hiện mà không cần mã độc thật

### Ý chính
Dữ liệu mạng có thể phát lại bằng bộ công cụ tcpreplay (giữ đúng nhịp thời gian hoặc điều khiển tốc độ, có viết lại header về dải địa chỉ của lab). Với dữ liệu syscall và tài nguyên thì không tìm thấy công cụ phát lại chuẩn nào. Cách thực tế là một bộ phát nhỏ truyền các bản ghi strace/sar đã ghi, hoặc các cửa sổ đặc trưng đã trích sẵn, tới bộ phát hiện theo timestamp gốc hoặc tăng tốc. Độ trễ phát hiện khi đó được đo từ lúc cửa sổ đến tới lúc ra quyết định.

### Dẫn chứng
- Bộ tcpreplay (GPLv3) gồm các công cụ:
  - `tcpreplay`: phát lại pcap ra mạng theo nhịp gốc, theo pps/Mbps mục tiêu, hoặc tối đa tốc độ đường truyền.
  - `tcprewrite` / `tcpreplay-edit`: viết lại header L2–L4 (MAC/IP/cổng/VLAN/checksum) để chuyển bản ghi sang mạng của lab.
  - `tcpprep`: tách phía client/server.
  - `tcpliveplay`: phát lại một phiên TCP tới một máy chủ đang chạy.
  - tcpreplay thuần chỉ gửi ở L2, không giữ trạng thái phiên.
  - Nguồn: [tcpreplay.appneta.com](https://tcpreplay.appneta.com/)
- Sandbox ghi strace với `-tt -T` (timestamp theo đồng hồ thực và thời lượng từng lời gọi) và sar mỗi 1 s. Các timestamp này cho phép phát lại luồng syscall/tài nguyên đúng nhịp thời gian. — [analysis.py](https://raw.githubusercontent.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/main/sandbox-worker/service/analysis.py)
- Bộ dữ liệu phát hành dạng các dòng đặc trưng parquet đã xử lý theo từng kiến trúc (STRACE/SAR/PCAP). — [Trang bộ dữ liệu](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Nên chia theo từng file thay vì theo dòng để tránh rò rỉ. Điều này quan trọng khi chọn cửa sổ của những file nào để phát lại trong demo. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)

### Suy luận
- **Kiến trúc A, "phát lại dữ liệu vào bộ phát hiện trên thiết bị" (demo chính khuyến nghị):**
  ```
  MÁY CHỦ (Windows/Linux)                      Máy khách OpenWrt trên QEMU (ARM virt / MIPS malta)
  ┌──────────────────────────┐   virtio/tap   ┌───────────────────────────────────────┐
  │ replay_feeder.py          │ ─TCP/UDP/9p─▶ │ detectord (C, predictor.c của TL2cgen) │
  │  - đọc các cửa sổ parquet │               │  - nhận cửa sổ → dự đoán → ghi log     │
  │    giữ riêng (chia theo   │ ◀── kết quả ──│  - timestamp t_recv, t_pred (clock_    │
  │    file, Mirai+lành tính) │               │    gettime MONOTONIC)                  │
  │  - tốc độ gốc hoặc Nx     │               │ sar/top hoặc /proc/self/status → RSS,CPU│
  │ dashboard + SHAP (Python) │               └───────────────────────────────────────┘
  └──────────────────────────┘   không internet (QEMU -netdev user,restrict=on hoặc tap chỉ nối máy chủ)
  ```
  Số đo:
  - Độ trễ suy luận mỗi cửa sổ (t_pred − t_recv), dạng p50/p95/p99.
  - Độ trễ phát hiện đầu-cuối: thời gian từ cửa sổ độc hại đầu tiên của một file tới cảnh báo đầu tiên.
  - Thông lượng (cửa sổ/s).
  - RSS đỉnh, kích thước file, và %CPU lấy từ `/proc` của máy khách.
  - Accuracy/F1 trên các cửa sổ phát lại, phải khớp kết quả ngoại tuyến.
  - Lưu ý thời gian đo dưới QEMU TCG không phải thời gian của phần cứng thật. Báo cáo độ trễ dạng tương đối (Python so với C trên cùng CPU giả lập), không phải độ trễ tuyệt đối của thiết bị.
- **Biến thể A2, phát lại log thô:** truyền các dòng strace.log và mẫu sar kèm timestamp gốc vào một bộ trích đặc trưng C trên thiết bị, dựng ra cùng các đặc trưng theo cửa sổ. Cách này "thời gian thực" hơn, nhưng cần test khớp đặc trưng chính xác với parquet.
- **Kiến trúc C, "sandbox trong vòng lặp":** luồng sandbox UNBCIC (hàng đợi bộ quản lý → worker → máy ảo). Máy ảo chạy bộ phát hiện cùng với một tải *lành tính* hoặc một tiến trình phát lại dữ liệu, thay cho mẫu mã độc. Bộ quản lý lưu log của bộ phát hiện làm kết quả. Cách này dùng lại hệ thống điều phối sẵn có để đánh giá hàng loạt trên nhiều file giữ riêng.
- **Kiến trúc D, "bản sao số" (dạng nhẹ):** máy ảo OpenWrt trên QEMU đóng vai bản sao của một router thật (cùng kiến trúc, nhân, userland BusyBox). Dữ liệu phát lại xấp xỉ hành vi thật của thiết bị đó. Dự án nên trình bày là "bản sao thiết bị giả lập" thay vì nhận là một digital twin đầy đủ.

### Còn thiếu
- Phiên này không tìm thấy bộ sinh chuỗi syscall tổng hợp nào đã công bố cho mã độc IoT.
- Không kiểm chứng được tên chính xác các tùy chọn lặp/thống kê của tcpreplay (URL man page đã đổi và trả về 404).

## Q4. Vòng đời học máy cho triển khai nhúng: train → xuất → biên dịch chéo → kiểm chứng

### Ý chính
Với LightGBM, đường chuẩn là: train bằng Python → lưu `model.txt` → nạp bằng Treelite → sinh C bằng **TL2cgen** (`generate_c_code` / `export_srcpkg`) → biên dịch chéo bằng toolchain của OpenWrt SDK cho từng kiến trúc (ARM, MIPS BE/LE) → chạy trên máy khách QEMU. Sau đó kiểm chứng dự đoán của C khớp `predict` của LightGBM trên cùng các dòng giữ riêng. Phương án khác: m2cgen (C không phụ thuộc thư viện) hoặc ONNX (onnxmltools sang ONNX Runtime; nặng hơn, khó vừa với OpenWrt MIPS).

### Dẫn chứng
- TL2cgen ("TreeLite 2 C GENerator") biên dịch tổ hợp cây quyết định thành C. Từ Treelite 4.0, chức năng sinh mã C chuyển từ Treelite sang TL2cgen; Treelite lo phần nạp mô hình. Treelite nạp LightGBM bằng `treelite.Model.load("lightgbm_model.txt", model_format="lightgbm")`, hoặc trực tiếp từ một Booster. Chuyển đổi mã cũ: `model.compile(...)` → `tl2cgen.generate_c_code(model, ...)`. — [Chuyển từ Treelite sang TL2cgen](https://tl2cgen.readthedocs.io/en/latest/_sources/treelite-migration.rst.txt)
- API của TL2cgen:
  - `generate_c_code(model, dirpath)`
  - `export_lib(model, toolchain="gcc", libpath="./predictor.so")`
  - `export_srcpkg(model, toolchain="cmake", pkgpath="./archive.zip", libname="predictor")`: "Chạy `cmake` trên máy đích". Đây là đường dùng cho biên dịch chéo.
  - `tl2cgen.Predictor` và `tl2cgen.DMatrix` nạp thư viện đã biên dịch từ Python, cho phép test khớp với LightGBM.
  - Nguồn: [tài liệu TL2cgen](https://tl2cgen.readthedocs.io/en/latest/_sources/index.rst.txt)
- m2cgen dịch mô hình scikit-learn/XGBoost/LightGBM sang mã gốc, gồm cả C, không phụ thuộc thư viện nào lúc chạy. — [m2cgen trên PyPI](https://pypi.org/project/m2cgen/)
- Đường ONNX: nạp mô hình LightGBM → `onnxmltools.convert_lightgbm` với đầu vào khai báo `FloatTensorType` (ví dụ `target_opset=13`) → kiểm chứng bằng `onnx`. — [Hướng dẫn ONNX của Microsoft Fabric](https://learn.microsoft.com/fabric/data-science/onnx-overview); [Tài liệu triển khai ONNX của IBM](https://www.ibm.com/docs/SSYOK8/wsj/analyze-data/deploy-onnx-overview.html); [Ví dụ pipeline LightGBM của sklearn-onnx](https://onnx.ai/sklearn-onnx/auto_examples/plot_pipeline_lightgbm.html)
- OpenWrt trong QEMU (tài liệu chính thức):
  - ARM (OpenWrt ≥23 dùng `armsr`, thay cho `armvirt`): `qemu-system-aarch64 -M virt-8.2 -m 512 -nographic -kernel ... -drive file=...ext4-rootfs.img,if=virtio -append "root=/dev/vda rootwait"`.
  - MIPS `malta` có các biến thể BE/LE 32/64-bit: `qemu-system-mips[el] -nographic -m 256 -kernel openwrt-malta-{be,le}-vmlinux-initramfs.elf`.
  - Mạng chế độ user với `hostfwd` (ví dụ 2222→22 để SSH/scp file bộ phát hiện vào).
  - Nguồn: [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)

### Suy luận
- **Kiến trúc E, "pipeline vòng đời học máy" (góc nhìn thành phần):**
  ```
  [1 Dữ liệu] parquet (theo kiến trúc) → chia theo file → danh sách đặc trưng (1147) đóng băng thành features.json
  [2 Train] LightGBM (Python) → chỉ số, SHAP (TreeExplainer) → model.txt + features.json + metrics.json
  [3 Phiên bản] gắn tag: model_v{N}, hash(model.txt), git commit, seed chia dữ liệu (DVC/MLflow không bắt buộc; một file manifest JSON là đủ)
  [4 Xuất] treelite.Model.load(model.txt,"lightgbm") → tl2cgen.generate_c_code / export_srcpkg
  [5 Build] theo kiến trúc: gcc chéo của OpenWrt SDK (arm_cortex-a15/aarch64, mips_24kc, mipsel_24kc) → detectord_<kiến trúc>
  [6 Test khớp] máy chủ: tl2cgen.Predictor so với lgb.predict trên N dòng giữ riêng → assert max|Δp| < 1e-5, cùng nhãn;
                máy khách: detectord trên cùng CSV → so đầu ra (bắt lỗi thứ tự byte/số thực trên MIPS BE)
  [7 Triển khai] scp/9p vào máy khách QEMU (hoặc đóng sẵn vào root.ext4)
  [8 Đánh giá] phát lại dữ liệu (Kiến trúc A) → độ trễ p50/p95, RSS, CPU, F1; so Python-trên-máy-chủ với C-trên-máy-khách
  [9 Giải thích] SHAP tính trên máy chủ cho các cửa sổ bị gắn cờ (SHAP không chạy trên thiết bị)
  ```
- Giữ SHAP ngoài thiết bị. Trên thiết bị, tối đa chỉ đưa ra top-k đặc trưng đóng góp, lấy từ `pred_contrib` của LightGBM tính trên máy chủ cho các cửa sổ có cảnh báo.
- MIPS big-endian khiến test khớp trên máy khách (bước 6) là bắt buộc, nhất là khi có nạp file mô hình hay file đặc trưng dạng nhị phân. Mã C sinh ra với các hằng số tránh được phần lớn vấn đề này.
- ONNX Runtime/TFLite Micro: TFLite Micro nhắm tới mạng nơ-ron trên vi điều khiển, còn ONNX Runtime nặng với máy khách OpenWrt MIPS 256–512 MB. C sinh bởi TL2cgen hoặc m2cgen là lựa chọn tự nhiên cho mô hình cây. Đây là lập luận từ phạm vi của các công cụ, không dựa trên benchmark được trích.

### Còn thiếu
- Không tìm thấy nguồn nào hướng dẫn biên dịch chéo riêng cho đầu ra TL2cgen (tài liệu chỉ ghi "chạy cmake trên máy đích"). Chưa đọc cách dùng toolchain của OpenWrt SDK.
- Không tìm thấy benchmark độ trễ suy luận C của LightGBM trên MIPS/ARM giả lập bằng QEMU. Dự án phải tự đo.
- Phiên này chưa kiểm chứng các tùy chọn TL2cgen như `quantize`, `annotate_branch` và `parallel_comp`.

## Q5. Hướng dẫn đạo đức và an toàn khi làm việc với mã độc IoT trong lab

### Ý chính
Hướng dẫn đã được công nhận (Rossow và cộng sự, "Prudent Practices", IEEE S&P 2012) yêu cầu thí nghiệm mã độc đáp ứng tính minh bạch, sát thực, đúng đắn và **an toàn**, và phải ghi lại cách cô lập. Các testbed IoT mở (Gotham, Kumar & Lim) cô lập khỏi internet và vá các địa chỉ viết cứng của Mirai. Sandbox UNBCIC mặc định bật internet, nên phải khóa lại nếu dùng lại. Lựa chọn phát lại dữ liệu của dự án tránh được phần lớn các rủi ro này và là lập trường dễ bảo vệ cho đồ án.

### Dẫn chứng
- Rossow và cộng sự xem xét 36 bài (2006–2011) có chạy mã độc, và đề xuất hướng dẫn theo bốn mục tiêu: minh bạch, sát thực, đúng đắn, an toàn. 71% số bài không mô tả biện pháp an toàn của mình. — [PDF Prudent Practices (bản dùng cho khóa học UMD)](https://www.cs.umd.edu/class/fall2022/cmsc614/papers/prudent-malware-experiments.pdf); [Bản ghi UTwente](https://research.utwente.nl/en/publications/prudent-practices-for-designing-malware-experiments-status-quo-an/)
- Gotham: cô lập khỏi internet; mã DNS, bộ nạp và dải IP của Mirai được vá để chỉ chạy trong lab; chọn cách ly bằng Docker thay vì Mininet vì dùng mã độc thật. — [PDF Gotham](https://arxiv.org/pdf/2207.13981)
- Sandbox UNBCIC: README cảnh báo máy ảo có internet thật theo thiết kế và chỉ nên chạy trên mạng nghiên cứu cô lập. Mã độc có thể chạm tới các container khác trên `sandboxnet`. `ALLOW_VM_INTERNET=false` thêm luật chặn iptables. — [README sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox); [README worker](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox/tree/main/sandbox-worker)
- Testbed Mirai của Kumar & Lim được "dựng trong môi trường kín an toàn" trên DETERlab. — [arXiv 1906.07175](https://arxiv.org/abs/1906.07175)

### Suy luận
- Danh sách kiểm tra an toàn cho demo:
  1. Không có file mã độc nào trên máy demo; chỉ mang theo các cửa sổ đặc trưng parquet/CSV (và tùy chọn pcap).
  2. Máy khách QEMU dùng `-netdev user` với `restrict=on`, hoặc tap chỉ nối máy chủ, không NAT.
  3. Nếu phát lại pcap bằng tcpreplay, chỉ gửi vào một bridge hoặc veth cô lập không có đường ra ngoài, sau khi đã viết lại IP về dải riêng bằng tcprewrite.
  4. Nếu có chạy sandbox UNBCIC, dùng `ALLOW_VM_INTERNET=false` trên một máy không nối mạng, và không chạy privileged khi có thể.
  5. Ghi lại tất cả điều trên trong mục "an toàn thực nghiệm" của đồ án, trích Rossow và cộng sự.
- Chưa tìm hiểu quy định pháp luật Việt Nam hay quy định đạo đức của trường về xử lý mã độc (ngoài phạm vi).

### Còn thiếu
- Chưa đọc toàn văn hướng dẫn của Rossow (các quy tắc cô lập cụ thể); chỉ dùng phần tóm tắt.
- Phiên này không tìm thấy hướng dẫn đạo đức riêng cho IoT (ngoài cách làm của chính các bài testbed).
