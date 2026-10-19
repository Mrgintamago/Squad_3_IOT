# Các kiến trúc đã công bố phát hiện mã độc IoT chạy ngay trên thiết bị (host-based)

Phạm vi: các kiến trúc mà bộ phát hiện chạy ngay trên thiết bị IoT (hoặc trên router đóng vai thiết bị). Với mỗi kiến trúc, ghi chú gồm pipeline (bộ thu → đặc trưng → mô hình → phản ứng), mỗi phần chạy ở đâu, viết bằng ngôn ngữ gì, chi phí đo được, và ưu nhược điểm. Bối cảnh dự án: CIC-YNU-IoTMal 2026 (số đếm Call_<syscall> từ cửa sổ strace, chỉ số sar, luồng pcap), LightGBM trên 1147 đặc trưng, triển khai lên QEMU ARM/MIPS chạy OpenWrt.

Ghi chú phương pháp: các PDF arXiv được tải về và chuyển bằng pdftotext, rồi đọc trực tiếp từng phần. Mọi bài được trích đều truy cập mở (arXiv, trang tác giả hoặc luận văn). Bài tạp chí IJIS 2023 của UZH chỉ được thấy qua tóm tắt hoặc danh mục và có đánh dấu như vậy.

---

## Q1. IDS trên máy cho IoT/Linux nhúng dùng syscall (module nhân, eBPF, ptrace/strace, auditd): cái nào đã chạy trên phần cứng thật cỡ ARM/MIPS/OpenWrt, và tốn bao nhiêu?

### Ý chính
Trong nhóm này, IDS móc syscall duy nhất được đo trên thiết bị IoT tiêu dùng MIPS/ARM thật là HADES-IoT. Đó là một module nhân nạp được (LKM) móc `execve` và so với danh sách trắng. Trên 7 router và camera IP, nó dùng khoảng 5,5% bộ nhớ còn trống với tải CPU thấp, và chặn Mirai ngay lúc khởi chạy. Các cảm biến syscall bằng eBPF như ebpH và cảm biến router của Drexel tốn dưới một micro giây mỗi syscall trên máy trạm x86, nhưng cần nhân Linux mới. ptrace/strace, bộ thu dùng để tạo bộ dữ liệu của ta, có thể làm tiến trình bị theo dõi chậm hơn 100 lần, nên không hợp làm bộ thu chạy thường trực.

### Dẫn chứng

**Kiến trúc A: HADES-IoT (LKM, danh sách trắng execve). Breitenbacher, Homoliak, Aung, Tippenhauer, Elovici. Đăng tại AsiaCCS 2019, bản mở rộng trên arXiv:1905.01027.**
- Pipeline (vẽ bằng chữ, theo Hình 3 và 4 của bài):
  ```
  [Không gian nhân, trên thiết bị]
  syscall execve() --> móc vào bảng syscall (hàm chặn của LKM)
        --> SHA256(file [+ngữ cảnh]) --> tra danh sách trắng bằng bảng băm O(1)
        --> khớp?  có: gọi execve gốc
                   không: chặn chạy (tiến trình không bao giờ chạy) --> báo cho ứng dụng báo cáo
  [Không gian user, trên thiết bị] ứng dụng báo cáo/điều khiển từ xa (cổng TCP, xác thực bằng chuỗi băm)
        --> cảnh báo chủ thiết bị, lệnh: stop/start/profile/protect
  ```
  — [HADES-IoT arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Nguồn dữ liệu: chỉ `execve` (sinh tiến trình), cộng chặn `kill` để tự bảo vệ. Có chế độ lập hồ sơ, trong đó danh sách trắng được dựng từ các lời gọi execve quan sát được kể cả khi khởi động lại (khoảng 1 giờ lập hồ sơ là đủ với mọi thiết bị), và chế độ thực thi. Mã định danh trong danh sách trắng là SHA256 của file, kèm ngữ cảnh thêm cho BusyBox và insmod. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Ngôn ngữ và vị trí: module nhân viết bằng C, biên dịch sẵn cho từng thiết bị theo đúng phiên bản và cấu hình nhân. Chống can thiệp: giữ file của chính nó và script khởi động trong bộ nhớ, kiểm soát insmod/rmmod, và chặn syscall kill. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Phần cứng đã thử (Bảng 1): ASUS RT-N16 (MIPS, nhân 2.6.15, RAM 128 MB), ASUS RT-N56U (MIPSel, 2.6.21), Cisco Linksys E4200 (MIPSel, RAM 64 MB, còn trống 18,63 MB), D-Link DCS-942L (MIPSel), camera IP SimpleHome XCS7-1001 (ARM, RAM 32 MB, còn trống 1,90 MB), và camera Provision PT-737E (ARM, nhân 3.0.8 và 3.4.35). — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Build đa kiến trúc: module được biên dịch sẵn bằng nhân Linux công khai chung và toolchain công khai cho mọi thiết bị đã thử, tức chủ của thiết bị đời cũ cũng triển khai được. Một số thiết bị cần sửa cấu hình riêng (chế độ preemption đọc từ /proc/version, tắt `CONFIG_ARM_UNWIND`, `CONFIG_FS_POSIX_ACL`), và trình biên dịch phải tối ưu theo hiệu năng thay vì kích thước. Kích thước file và bộ nhớ khác nhau theo thiết bị vì dùng các trình biên dịch chéo khác nhau. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Chi phí: trung bình khoảng 5,5% bộ nhớ còn trống và tải CPU thấp. Tải CPU tăng trên thiết bị định kỳ sinh hàng trăm tiến trình, và trên một số thiết bị khi người dùng thao tác với giao diện web. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Phát hiện: phát hiện và ngăn 100% các tấn công thật, gồm Mirai (telnet với tài khoản mặc định), IoTReaper, VPNFilter và các khai thác theo CVE. File Mirai bị "chặn ngay lúc khởi chạy". — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Cập nhật: cập nhật firmware phải dừng HADES-IoT, lập hồ sơ lại rồi bật lại chế độ bảo vệ bằng lệnh từ xa có xác thực. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)

**Kiến trúc B: ebpH (eBPF, hồ sơ syscall theo từng chương trình). William Findlay, Đại học Carleton, khóa luận danh dự (2020), hướng dẫn bởi A. Somayaji.**
- Pipeline:
  ```
  [Nhân, eBPF]  tracepoint sys_enter/sys_exit (mọi syscall) + tracepoint/kprobe của bộ lập lịch
        --> chuỗi syscall theo tiến trình --> bảng cặp nhìn trước u8 flags[SYSCALLS][SYSCALLS] cho từng chương trình (cửa sổ 9)
        --> bất thường nếu xuất hiện cặp mới sau khi hồ sơ đã "bình thường"
  [Không gian user] daemon ebphd (Python3 + bcc) đọc perf buffer, lưu/nạp hồ sơ, ghi log ra /var/log/ebpH
        <--> công cụ CLI (ebph-admin, ebph-ps) qua UNIX socket /var/run/ebph.sock
  ```
  — [Findlay, khóa luận ebpH (PDF)](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Phản ứng: pH gốc làm chậm syscall (cơ chế cân bằng nội môi). Bản mẫu ebpH chưa làm chậm syscall; chỉ phát hiện và ghi log. — [khóa luận ebpH](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Chi phí, đo trên máy trạm x86 ("bronte", 16 nhân logic), không phải phần cứng IoT: thêm dưới 1 µs mỗi syscall đơn giản, khoảng 5 µs (khoảng 2,7%) khi tạo tiến trình, 1,25 tới 1,7 µs với IPC qua pipe và UNIX socket, và khoảng 10,6% thời gian hệ thống khi biên dịch nhân Linux (so với 38% của pH gốc). — [khóa luận ebpH](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Yêu cầu: repo hiện tại nhắm tới Linux 5.8+ có BPF LSM và BTF. — [ebpH GitHub (willfindlay/ebpH)](https://github.com/willfindlay/ebpH); xem thêm [Findlay, bài về bảo mật BPF](https://cisl.carleton.ca/~will/written/findlay20bpfsec.pdf)

**Kiến trúc C: cảm biến syscall và gói tin bằng eBPF trên router gia đình, kèm bộ phát hiện bất thường BERT. Carter, Mancoridis, Protopapas, Mitchell, Lilley (Drexel/Harvard), arXiv:2601.00783 (1/2026).**
- Pipeline:
  ```
  [Nhân router] cảm biến eBPF tự viết "SkyShark": tracepoint/kprobe syscall (chỉ tham số, PID, metadata;
                lọc + gộp ngay trong nhân) + eBPF tầng TC/socket cho gói tin (gắn với PID)
        --> ring buffer --> không gian user
  [Pipeline] tách token syscall / ngôn ngữ trừu tượng hóa gói tin --> sys2vec / net2vec (kiểu Word2Vec, 64 chiều)
        --> bộ mã hóa BERT (HuggingFace BertModel, 768 chiều, học tương phản có tăng cường), cửa sổ 100 token
        --> điểm bất thường Isolation Forest --> làm mượt EMA --> cảnh báo trực tuyến
  ```
  — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)
- Testbed: router gia đình loại phổ thông "IoTOwl" làm gateway cho một cảm biến PurpleAir, một máy đo SpO2 (BLE), một bóng đèn Hue (Zigbee), một Google Home, một điện thoại và một laptop. Dashboard Grafana trên cloud chỉ dùng để hiển thị. — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)
- Vì sao chọn eBPF thay vì ftrace: eBPF lọc ngay trong nhân và truyền qua ring buffer chi phí thấp, cho "dữ liệu sạch hơn, tốn ít hơn" so với tận dụng lại ftrace. — [arXiv:2601.00783](https://arxiv.org/abs/2601.00783)

**ptrace/strace (bộ thu của bộ dữ liệu).**
- ptrace dừng tiến trình bị theo dõi hai lần mỗi syscall (lúc vào và lúc ra), mỗi lần đều chuyển ngữ cảnh sang trình theo dõi. Trong phép thử `dd` trường hợp xấu nhất, `strace -eaccept` làm thông lượng chậm 442 lần (0,10 s tăng lên 45,96 s), dù `accept()` không hề được gọi. Man page của strace cảnh báo "Tiến trình bị theo dõi chạy chậm". — [Brendan Gregg, "strace Wow Much Syscall" (2014)](https://www.brendangregg.com/blog/2014-05-11/strace-wow-much-syscall.html)
- HADES-IoT ghi nhận nhà sản xuất không bật SELinux, auditd hay ACL trên thiết bị IoT, "chủ yếu vì lý do hiệu năng". Bài cũng loại bỏ cách móc libc vì các thiết bị dùng những bản libc khác nhau. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)

**eBPF có dùng được trên OpenWrt/MIPS không.**
- JIT eBPF cho MIPS32 được thêm vào Linux 5.1 và bị gỡ ở 5.5. OpenWrt khôi phục JIT cBPF cho MIPS32 trên nhân 5.4 của họ. — [Commit OpenWrt (lede-commits, 7/2020)](https://lists.infradead.org/pipermail/lede-commits/2020-July/007346.html)
- Một chuỗi thảo luận LKML năm 2019 phát hiện nhân MIPS có thể build với `CONFIG_BPF_SYSCALL=y` nhưng không có cả JIT lẫn trình thông dịch, và một bản sửa đã được đưa vào mips-fixes. — [LKML: MIPS eBPF JIT pre-32R2](https://lkml.iu.edu/hypermail/linux/kernel/1912.0/04415.html)
- Một bài nói tại FOSDEM 2026 cho biết ràng buộc của bộ kiểm tra eBPF, các hàm helper có sẵn, độ hoàn thiện của JIT và chi phí khác nhau giữa các kiến trúc RISC, kể cả ARM64. — [FOSDEM 2026: eBPF Observability on RISC](https://fosdem.org/2026/schedule/event/8SRBCB-ebpf_observability_on_risc_what_works_what_breaks_and_how_to_test_it/)

### Suy luận
- Với máy khách OpenWrt trên QEMU, các bộ thu syscall thực tế là: (1) một LKM tự viết móc vài syscall, như HADES-IoT; (2) tracepoint eBPF, nhưng chỉ khi nhân OpenWrt từ 5.x trở lên và đã bật `CONFIG_BPF_SYSCALL`, kprobe và tracepoint, việc này dễ trên ARM (armvirt/armsr) hơn trên MIPS (malta) do lịch sử JIT; (3) strace/ptrace chỉ trên các PID đáng ngờ, hoặc trong các cửa sổ lấy mẫu ngắn, cách này giữ đúng ý nghĩa đặc trưng của bộ dữ liệu nhưng tốn nặng cho mỗi syscall bị theo dõi.
- Vì đặc trưng của CIC-YNU-IoTMal được dựng từ cửa sổ strace 20 syscall, mọi bộ thu trong nhân (LKM hay eBPF) phải tái tạo đúng cách chia cửa sổ và cách đếm, nếu không thì phải train lại mô hình trên dữ liệu từ bộ thu đó.

### Còn thiếu
- Chưa tìm thấy benchmark độc lập đã công bố nào của Falco hay Tetragon trên Raspberry Pi hay phần cứng OpenWrt. Các hãng nói chi phí thấp nhưng không có số liệu IoT. — [Isovalent Tetragon](https://isovalent.com/tetragon); [tổng quan của groundcover ghi rằng chi phí eBPF chênh nhau tới nhiều bậc độ lớn](https://www.groundcover.com/guides/ebpf-monitoring-performance-overhead)
- Chi phí của ebpH chỉ đo trên x86. Chưa tìm thấy số đo trên ARM/MIPS.
- Với bài router của Drexel, phần văn bản tôi trích chưa làm rõ kiến trúc CPU của router hay suy luận BERT chạy trên router hay trên một máy riêng. Coi trạng thái "chạy trên thiết bị" của nó là chưa xác nhận.
- Chưa tìm thấy bài nào chạy IDS dựa trên auditd trên phần cứng IoT.

---

## Q2. Bộ phát hiện học máy gọn nhẹ chạy trên thiết bị, dùng chỉ số tài nguyên hoặc syscall với mô hình cây hoặc mạng nơ-ron nhỏ: độ trễ và RAM đo được

### Ý chính
Có hai pipeline học máy trên thiết bị có số đo và liên quan. Framework ElectroSense của UZH trên Raspberry Pi 4 dùng bộ đếm sự kiện nhân của perf và Random Forest: giám sát tốn 1-4% một nhân và 6,14 MB, mỗi vector mất 0,0427 s, nhưng mô hình tốn 89,55 MB khi chạy bằng Python. IDS tối ưu theo phần cứng trên Raspberry Pi 3 B+ chạy một LightGBM 75 KB flash và khoảng 1,13 KB RAM trong 27 ms, với trích đặc trưng dưới 1 ms. Cây tăng cường (LightGBM/XGBoost) luôn thắng Random Forest và CNN về độ trễ và năng lượng mỗi lần suy luận.

### Dẫn chứng

**Kiến trúc D: framework lấy dấu vân tay hành vi và MTD của UZH/Murcia trên cảm biến phổ tần IoT (Raspberry Pi 4). von der Assen, Huertas Celdrán, Sánchez Sánchez, Cedeño, Bovet, Martínez Pérez, Stiller, arXiv:2210.07719 (2022).**
- Pipeline (Hình 2 của bài):
  ```
  [Thiết bị RPi4] Thu dữ liệu: bộ đếm sự kiện nhân của Linux `perf` (CPU, bộ nhớ, mạng, hệ thống file,
                 bộ lập lịch, driver, số ngẫu nhiên) mỗi 5 s
        --> Xử lý dữ liệu: trích đặc trưng + gán nhãn (co giãn min-max)
        --> Phát hiện hành vi: bộ phân loại RF có giám sát (bình thường so với C&C Bashlite, ransomware, rootkit, backdoor)
        --> Quyết định MTD (phản ứng: theo lớp phát hiện được; chủ động: chính sách theo thời gian)
        --> Thực thi MTD: xáo trộn địa chỉ IP (chống botnet C&C), đổi định dạng file/honeypot + diệt tiến trình mã hóa,
            làm sạch thư viện (/etc/ld.so.preload), giấu dữ liệu
  ```
  — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Phần cứng: cảm biến ElectroSense trên Raspberry Pi 4 (CPU 1,5 GHz, RAM 3,7 GB). Mã độc đã thử: Bashlite (botnet), một ransomware PoC, Beurk và Bdvl (rootkit), và TheTick, một backdoor Python và một httpBackdoor (backdoor). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Chi phí giám sát (Bảng II): 5 s giám sát cộng 5,21 s xử lý, 1-4% CPU, 6,14 MB bộ nhớ, 6,98 kB lưu trữ mỗi vector. Cả vòng mất khoảng 10 s, tác giả gọi là "chấp nhận được … để phát hiện sớm mã độc". — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Mô hình: RF và XGB đều đạt F1 trung bình 0,98. RF được chọn để triển khai. Train trên RPi4 mất 39,46 s trên một nhân. Tiền xử lý và đánh giá một vector mất 0,0427 s, và mô hình cần 89,55 MB bộ nhớ. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Ví dụ phản ứng: MTD cho ransomware theo dõi CPU từng tiến trình, lọc bỏ tiến trình trong danh sách trắng và diệt tiến trình nào có số file đang mở vượt ngưỡng. Thời gian giảm thiểu từ 12 tới 112 s tùy hành vi (Bảng IV). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Bộ dữ liệu syscall liên quan của cùng nhóm: MalwSpecSys chứa syscall của một cảm biến ElectroSense trên Raspberry Pi 3 lần lượt bị nhiễm Bashlite, TheTick, Bdvl và một ransomware PoC (DOI 10.21227/nvmb-eg69). — [IEEE DataPort: MalwSpecSys](https://ieee-dataport.org/documents/malwspecsys-dataset-containing-syscalls-iot-spectrum-sensor-affected-heterogeneous)
- Một bản tạp chí (Int. J. Information Security 22(3):541–561, 2023) dùng dấu vân tay hành vi theo sự kiện nhân cùng học máy để phát hiện botnet, rootkit, backdoor, ransomware và cryptojacker trên cảm biến thật. Tôi chỉ thấy tóm tắt hoặc danh mục. — [Danh mục công bố UZH CSG](https://www.csg.uzh.ch/publications/details.php?id=1766)

**Kiến trúc E: IDS dùng cây và 1D-CNN tối ưu theo phần cứng trên Raspberry Pi 3 B+. Diab, Chehade, Ragusa, Gastaldo, Zunino, Baghdadi, Rizk, arXiv:2512.02272 (12/2025).**
- Pipeline:
  ```
  [Gateway RPi3 B+, Cortex-A53 1,4 GHz, 1 GB] bắt gói tin --> gộp luồng --> trích đặc trưng (0,93 ms)
        --> mô hình cây (LightGBM/XGBoost/RF, định dạng suy luận mặc định) hoặc 1D-CNN tìm bằng HW-NAS (float32, không lượng tử hóa)
        --> nhãn lớp (lành tính / 5 nhóm tấn công)
  ```
  Chọn mô hình là một bài toán tối ưu có ràng buộc về flash, RAM đỉnh và số phép tính: tìm lưới có ràng buộc cho cây và HW-NAS cho CNN. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Dung lượng: LightGBM accuracy 95,3% với 74,93 KB flash, 1,13 KB RAM và khoảng 1,2 nghìn phép tính. XGBoost 266,59 KB flash và 4,27 nghìn phép tính. RF tốn RAM hơn (4,61 KB). CNN accuracy 97,2% với 190 KB flash, 6,89 KB RAM và 838,89 nghìn FLOP. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Độ trễ và năng lượng mỗi lần dự đoán đo trên thiết bị (Bảng VII):

  | Mô hình | Độ trễ | Năng lượng |
  |---|---|---|
  | RF | 70 ms | 22,75 mJ |
  | LightGBM | 27 ms | 6,75 mJ |
  | XGBoost | 22 ms | 5,50 mJ |
  | CNN | 300 ms | 82,5 mJ |

  Tác giả cho rằng RF tốn hơn vì truy cập bộ nhớ kém hiệu quả khi duyệt cây. — [arXiv:2512.02272](https://arxiv.org/abs/2512.02272)
- Lưu ý: đây là IDS theo luồng mạng trên Edge-IIoTset, không phải phát hiện mã độc dựa trên syscall. Ở đây chỉ dùng làm bằng chứng về chi phí của mô hình cây trên ARM.

**Chuyển cây sang C/C++.**
- emlearn sinh mã C cho tổ hợp cây theo hai chế độ. "Inline" sinh mã if/else không phụ thuộc header và thường được cho là nhanh nhất. "Loadable" dùng cấu trúc dữ liệu. — [tài liệu emlearn: mô hình cây](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)
- emlearn-micropython báo cáo thời gian suy luận thấp tới khoảng 100 µs và RAM cùng flash mỗi thứ dưới 2 kB. Đây là trường hợp tốt nhất do chính dự án nêu, không phải benchmark độc lập. — [README emlearn-micropython](https://emlearn-micropython.readthedocs.io/en/stable/_sources/source/README.md.txt)

### Suy luận
- Kiến trúc D cho thấy Python cộng scikit-learn trên thiết bị chạy được trên RPi4, nhưng tốn khoảng 90 MB RAM. Không vừa với một máy khách OpenWrt QEMU thông thường (64-256 MB) hay router thật như trong HADES-IoT (E4200 còn trống 18 MB). Xuất mô hình LightGBM sang C (emlearn, m2cgen, treelite hoặc bộ sinh mã C++ `convert_model` của chính LightGBM) và biên dịch bằng toolchain musl tĩnh là cách dự án nên làm cho phần "cải thiện suy luận bằng C/C++".
- Khoảng cách độ trễ giữa RF (70 ms) và LightGBM (27 ms) trên Pi 3 ủng hộ việc giữ LightGBM. Cắt từ 1147 đặc trưng xuống vài chục (các đặc trưng đứng đầu theo SHAP) sẽ thu nhỏ mã và chi phí thu dữ liệu nhiều hơn hẳn so với việc đổi mô hình.

### Còn thiếu
- Chưa tìm thấy số đo đã công bố nào của mô hình cây dùng số đếm syscall (Call_<syscall>) chạy trong máy khách OpenWrt, trên QEMU hay phần cứng thật.
- Chưa tìm thấy triển khai TFLite Micro hay emlearn nào đã công bố riêng cho mã độc IoT trên Linux. Các công trình đó nhắm tới bài toán cảm biến trên MCU.

---

## Q3. Hành động phản ứng trên thiết bị (diệt, báo gateway, cách ly)

### Ý chính
Các hệ thống trên máy đã công bố dùng ba kiểu phản ứng: chặn chạy ngay tại `execve` (HADES-IoT), diệt tiến trình vi phạm (MTD chống ransomware của UZH), và thay đổi kiểu mục tiêu di động ở tầng mạng như xáo trộn IP để chống C&C, cộng cảnh báo cho chủ thiết bị qua kênh có xác thực. Làm chậm syscall kiểu pH là phản ứng nhẹ hơn mà ebpH chưa cài đặt.

### Dẫn chứng
- HADES-IoT: một execve không được phép sẽ không bao giờ chạy (hàm chặn trả về mà không gọi hàm gốc), nó chặn các lời gọi `kill` không được phép nhắm vào dịch vụ được bảo vệ, và một hệ thống con báo cáo thông báo cho chủ thiết bị. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- Framework UZH: diệt tiến trình đang mã hóa (ransomware), xáo trộn địa chỉ IP để chống botnet C&C, làm sạch `/etc/ld.so.preload` để chống rootkit LD_PRELOAD và giấu file dữ liệu. Phản ứng do một bộ chính sách chọn, theo kiểu phản ứng từ kết quả bộ phân loại hoặc chủ động theo bộ hẹn giờ. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- pH/ebpH: làm chậm syscall tỷ lệ với số bất thường gần đây (pH). ebpH chỉ ghi log. — [khóa luận ebpH](https://www.cisl.carleton.ca/~will/written/coursework/undergrad-ebpH-thesis.pdf)
- Chính Mirai diệt các tiến trình cạnh tranh và chiếm hoặc diệt dịch vụ trên các cổng như 23, 22 và 80, điều bên phòng thủ phải tính tới: tác tử trên thiết bị có thể bị mã độc diệt nếu không được bảo vệ, ví dụ bằng cách chạy dưới dạng module nhân. — [Tác động của tấn công DoS lên thiết bị IoT hạn chế tài nguyên: nghiên cứu Mirai, arXiv:2104.09041](https://arxiv.org/abs/2104.09041); [Virus expeller chống Mirai, arXiv:1706.05779](https://arxiv.org/abs/1706.05779)

### Suy luận
- Cho dự án: cảnh báo trước (syslog cộng một tin HTTP hoặc MQTT tới gateway), rồi SIGKILL PID mà đặc trưng theo cửa sổ thuộc về, có danh sách trắng các daemon hệ thống của OpenWrt (procd, dropbear, uhttpd, netifd) để tránh tự làm sập thiết bị. Có thể thêm luật drop iptables/nftables cho các IP từ xa của tiến trình đó như một bước "cách ly". Tự bảo vệ là cần thiết vì module diệt đối thủ của Mirai có thể nhắm vào bộ phát hiện.

### Còn thiếu
- Chưa tìm thấy bài nào đo tỷ lệ diệt nhầm hay thời gian diệt của phản ứng do học máy điều khiển trên OpenWrt.

---

## Q4. Cập nhật mô hình và nhiều kiến trúc CPU (biên dịch chéo)

### Ý chính
Các hệ thống đã công bố xử lý đa dạng kiến trúc bằng cách biên dịch chéo cho từng target. HADES-IoT cho thấy cây nguồn nhân chung và toolchain công khai là đủ, nhưng tùy chọn cấu hình nhân của từng thiết bị lại quan trọng. Cập nhật được làm bằng cách lập hồ sơ lại (HADES-IoT) hoặc train lại và thay file mô hình (UZH train ngay trên thiết bị).

### Dẫn chứng
- LKM của HADES-IoT phải khớp phiên bản và cấu hình nhân. Tác giả biên dịch sẵn bằng nhân chung và toolchain công khai cho thiết bị MIPS, MIPSel và ARM. Danh sách trắng được cập nhật bằng các lệnh stop, re-profile và protect gửi từ xa có xác thực. Mô hình triển khai cho nhà sản xuất (Hình 5) tích hợp nó vào firmware với seed và khóa ngay lúc sản xuất. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- UZH: mô hình được train trên RPi4 (39,46 s) và tuần tự hóa (đối tượng Python ra file), nên cập nhật nghĩa là train lại hoặc thay mô hình đã tuần tự hóa. — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Chế độ "loadable" của emlearn nạp được mô hình từ file lúc chạy, cho phép cập nhật mô hình mà không biên dịch lại. Chế độ "inline" thì phải build lại. — [tài liệu emlearn](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)

### Suy luận
- Trong dự án này, bộ phát hiện chạy ở không gian user tránh được vấn đề phải khớp nhân như HADES-IoT. OpenWrt SDK cho từng target (armvirt, malta-be/le, x86) build một file C cho mỗi kiến trúc. Đưa mô hình thành một file dữ liệu (ngưỡng, mảng cây) tách khỏi file thực thi cho phép cập nhật bằng `scp` hoặc tải qua HTTP, có kiểm tra chữ ký, mà không cần build lại.

### Còn thiếu
- Chưa tìm thấy giao thức cập nhật mô hình OTA nào đã công bố dành riêng cho bộ phát hiện mã độc IoT chạy trên thiết bị.

---

## Q5. Các kiến trúc phát hiện sớm Mirai ngay trên thiết bị

### Ý chính
HADES-IoT là hệ thống phía máy đã công bố rõ ràng nhất có khả năng chặn sớm Mirai: nó chặn file Mirai tại `execve`, trước khi quét hay tấn công bắt đầu. Phần lớn công trình "phát hiện sớm Mirai" khác là dựa trên mạng, ở gateway hoặc nhà mạng, và một số tác giả phản đối thẳng việc phát hiện trên máy cho IoT vì khó triển khai.

### Dẫn chứng
- HADES-IoT chặn Mirai (telnet với tài khoản mặc định) ngay khi khởi chạy. — [arXiv:1905.01027](https://arxiv.org/abs/1905.01027)
- UZH phát hiện Bashlite, họ hàng của Mirai, từ bộ đếm perf trên RPi4 bằng RF/XGB với F1 trung bình 0,98 (chi tiết theo lớp nằm trong ma trận nhầm lẫn của bài). — [arXiv:2210.07719](https://arxiv.org/abs/2210.07719)
- Có công trình phát hiện sớm bot kiểu Mirai phía mạng bằng lưu lượng quét đã lấy mẫu con, và tác giả của chúng ưu tiên phát hiện trên mạng hơn trên máy. — [Kumar & Lim, arXiv:1901.04805](https://arxiv.org/abs/1901.04805); [EDIMA, arXiv:1906.09715](https://arxiv.org/abs/1906.09715)
- N-BaIoT cho rằng phát hiện trên máy kém thực tế với IoT vì không thể trông cậy nhà sản xuất cài tác tử. — [Meidan và cộng sự, arXiv:1805.03409](https://arxiv.org/abs/1805.03409)

### Suy luận
- Kiến trúc ứng viên cho dự án, kết hợp A, D và E (là đề xuất, không phải hệ thống đã công bố):
  ```
  [Máy khách OpenWrt, QEMU ARM/MIPS]
   (1) Bộ thu: số đếm syscall theo PID qua tracepoint eBPF hoặc LKM nhỏ (dự phòng: strace -c trên các PID được lấy mẫu)
       + /proc/stat, /proc/meminfo, /proc/net/dev mỗi 1 s (thay cho sar)
   (2) Bộ trích đặc trưng (C): cửa sổ trượt 20 syscall -> số đếm Call_<syscall>; chênh lệch tài nguyên mỗi 1 s;
       chỉ lấy top-K đặc trưng SHAP của LightGBM
   (3) Mô hình (C): LightGBM xuất sang C (emlearn/m2cgen/lgbm convert_model), file musl tĩnh cho mỗi kiến trúc
   (4) Quyết định: điểm > ngưỡng trong N cửa sổ liên tiếp -> gửi cảnh báo JSON tới gateway; SIGKILL PID (danh sách
       trắng các daemon OpenWrt); tùy chọn drop bằng nftables
   [Máy chủ/gateway] nhận cảnh báo, tính SHAP ngoại tuyến cho cửa sổ bị gắn cờ, đẩy bản cập nhật mô hình có chữ ký
  ```
  Có thể so với một mốc danh sách trắng execve (kiểu HADES-IoT), cách này bắt được Mirai lúc thả file nhưng không phát hiện được mã độc không dùng file hay lạm dụng file nằm trong danh sách trắng.

### Còn thiếu
- Chưa tìm thấy bộ phát hiện Mirai trên thiết bị nào đã công bố dùng học máy trên số đếm syscall bên trong OpenWrt và có báo cáo độ trễ. Đây có vẻ là một khoảng trống thật mà dự án có thể lấp.
