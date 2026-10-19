# Đưa bộ phát hiện Mirai xuống C và chạy trên thiết bị IoT giả lập

**Trả lời ngắn:** Đồ án có thể đáp ứng yêu cầu "phát hiện Mirai theo thời gian thực" mà không cần làm lại mô hình. Có bốn việc cần làm. (1) Xuất mô hình LightGBM sang mã C bằng **Treelite + TL2cgen**, là công cụ còn được duy trì và hỗ trợ gcc/clang/MSVC lẫn gói mã nguồn C99 để biên dịch chéo ([TL2cgen docs](https://tl2cgen.readthedocs.io/en/latest/)). (2) Định nghĩa "thời gian thực" bằng hai con số đo được: **thời gian đến khi phát hiện** (số cửa sổ syscall hoặc số giây từ lúc mẫu bắt đầu chạy) và **độ trễ suy luận cho mỗi cửa sổ**. Cách đo này theo các nghiên cứu phát hiện sớm như Rhode và cộng sự, đạt khoảng 93% độ chính xác chỉ sau 5 giây hành vi ([ar5iv 1708.03513](https://ar5iv.labs.arxiv.org/html/1708.03513)). (3) Chạy file C trên ARM/MIPS/MIPSEL bằng QEMU, rồi trên OpenWrt giả lập. OpenWrt trên QEMU cũng chính là môi trường đã tạo ra bộ dữ liệu ([UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html)). (4) Sửa vài lỗi rò rỉ dữ liệu nhỏ trong repo trước khi báo cáo số liệu. Có một rủi ro lớn cần nói thẳng trong đồ án: một preprint trên chính bộ dữ liệu này cho biết **15,8% mã nhị phân độc hại bị bỏ sót, và tỉ lệ này lên tới 87,1% với các mẫu Mirai "ngủ"** gần như không có hoạt động mạng ([Research Square, preprint](https://www.researchsquare.com/article/rs-10427932)). Vì vậy phát hiện sớm chỉ hứa hẹn được với những mẫu Mirai thực sự hoạt động.

---

## Nguồn tư liệu và cách đọc báo cáo

Báo cáo chỉ dùng **nguồn hợp pháp, truy cập mở**: trang chính thức (UNB, OpenWrt, QEMU, Docker), tài liệu thư viện, kho GitHub, arXiv, PMC/MDPI, kỷ yếu USENIX/NeurIPS mở và báo cáo công khai của hãng bảo mật. Không dùng trang lậu như Sci-Hub hay LibGen. Bài báo gốc của bộ dữ liệu (Elsevier, *Information Systems*) có thể phải trả phí nên chưa được đọc toàn văn.

| Ký hiệu | Ý nghĩa |
|---|---|
| **[preprint]** | Chưa bình duyệt (arXiv, Research Square) |
| **[chỉ tóm tắt]** | Chỉ đọc được phần tóm tắt hoặc đoạn trích từ máy tìm kiếm, chưa đọc toàn văn |
| **[chưa kiểm chứng]** | Lệnh hoặc chi tiết lấy từ kiến thức chung, chưa chạy thử và chưa có nguồn xác nhận |
| **[ước lượng]** | Ước lượng của người viết, không phải số liệu đã công bố |

---

## 1. TL2cgen là đường an toàn nhất để biến LightGBM thành C

Mô hình tốt nhất hiện tại là LightGBM_CW (F1-macro 0,697), có khoảng 300 vòng lặp × 7 lớp ≈ **2.100 cây**, độ sâu tối đa 8, trên 1.147 đặc trưng. Có năm cách đưa mô hình này sang C:

| Công cụ | Hỗ trợ LightGBM nhiều lớp? | Tình trạng | Hợp với đồ án? |
|---|---|---|---|
| **Treelite + TL2cgen** | Có. Nạp từ file text của LightGBM, xuất mã C99 | Đang duy trì. Từ Treelite 4.0, phần sinh mã C tách sang TL2cgen ([TL2cgen](https://tl2cgen.readthedocs.io/en/latest/)) | **Chọn.** Biên dịch được bằng gcc trên Windows và gcc chéo cho ARM/MIPS |
| m2cgen | Có, xuất `void score(double* input, double* output)` kèm softmax ([ví dụ lightgbm.c](https://raw.githubusercontent.com/BayesWitnesses/m2cgen/master/generated_code_examples/c/classification/lightgbm.c)) | Bản cuối 0.10.0 (04/2022) ([PyPI](https://pypi.org/project/m2cgen/)). CI chỉ thử tới LightGBM 3.3.5 ([issues](https://github.com/BayesWitnesses/m2cgen/issues?q=lightgbm)) | Phương án dự phòng. Rủi ro với LightGBM 4.x **[chưa kiểm chứng]** |
| lleaves (LLVM) | Có | Nhanh nhất trong benchmark của chính tác giả, nhưng "chỉ Linux và macOS" ([README](https://github.com/siboehm/lleaves)) | Chỉ dùng làm mốc so sánh trong WSL, không đưa lên MIPS được |
| emlearn | Không. Chỉ hỗ trợ RF/ExtraTrees/DecisionTree của sklearn ([docs](https://emlearn.readthedocs.io/en/latest/tree_based_models.html)) | Dành cho vi điều khiển, "từ 2 kB FLASH" ([README](https://github.com/emlearn/emlearn)) | Làm mô hình RF dự phòng siêu nhỏ |
| `convert_model` của LightGBM | Có | Chỉ có trên CLI. Mã C++ sinh ra cần header nội bộ của LightGBM ([Parameters](https://lightgbm.readthedocs.io/en/latest/Parameters.html), [gbdt_model_text.cpp](https://raw.githubusercontent.com/microsoft/LightGBM/master/src/boosting/gbdt_model_text.cpp)) | Không dùng được. Mã không đứng độc lập |

**Quy trình TL2cgen.** Lưu mô hình bằng `clf.booster_.save_model("model.txt")`. Nạp bằng `treelite.frontend.load_lightgbm_model(...)` ([Treelite import](https://treelite.readthedocs.io/en/latest/tutorials/import.html)). Gọi `tl2cgen.export_srcpkg(..., toolchain="gcc")` để có một file zip gồm `Makefile`, `.c`, `.h`, rồi biên dịch bằng `gcc ... -std=c99 -lm` ([deploy tutorial](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)). Tham số `parallel_comp` chia hàm dự đoán thành nhiều file để biên dịch nhanh hơn ([first tutorial](https://tl2cgen.readthedocs.io/en/latest/tutorials/first.html)). Với 2.100 cây, tham số này cần thiết.

**Bẫy sai số cần kiểm tra.** LightGBM so sánh `giá trị <= ngưỡng` với ngưỡng kiểu `double`. Giá trị NaN được xử lý theo bit `decision_type` (đi theo nhánh mặc định) ([tree.h](https://raw.githubusercontent.com/microsoft/LightGBM/master/include/LightGBM/tree.h)). Giao diện TL2cgen được ghi trong tài liệu lại dùng `float fvalue` và đánh dấu giá trị thiếu bằng `missing = -1` ([deploy](https://tl2cgen.readthedocs.io/en/latest/tutorials/deploy.html)). Vì vậy một dòng có giá trị nằm sát ngưỡng có thể đi sai nhánh. Chữ ký hàm `predict` cho bài toán nhiều lớp ở phiên bản hiện tại **[chưa kiểm chứng]**: phải mở file `.h` sinh ra để xem. Cách kiểm tra bắt buộc: chạy cả Python và C trên toàn bộ tập test, báo cáo **tỉ lệ trùng argmax** (mục tiêu ≥ 99,9%) và **|Δxác suất| lớn nhất**. Khi chỉ cần nhãn lớp, lấy argmax trên tổng điểm thô là đủ, không cần tính softmax (suy luận của người viết).

**Đo độ trễ.** Chưa có benchmark công khai nào về TL2cgen/m2cgen trên ARM hay MIPS, nên đồ án phải tự đo. Mốc tham chiếu duy nhất là benchmark của lleaves trên CPU i7-4770. Với 1 dòng, LightGBM Python mất **52,3 µs**, Treelite **28,0 µs**, lleaves **9,6 µs** ([lleaves README](https://github.com/siboehm/lleaves)). Mô hình của lleaves nhỏ hơn mô hình 2.100 cây của repo, nên con số thực tế sẽ khác. Quy trình đo đề xuất như sau. Dùng cùng 10.000 dòng test, chạy khởi động (warm-up) trước, rồi đo từng dòng. Trên Windows dùng `QueryPerformanceCounter` (độ phân giải dưới 1 µs, [Microsoft Learn](https://learn.microsoft.com/en-us/windows/win32/sysinfo/acquiring-high-resolution-time-stamps)), trên Linux/ARM dùng `clock_gettime(CLOCK_MONOTONIC)`. Báo cáo trung vị, p95, p99, kích thước file nhị phân và RAM. Ghi kết quả vào một biến `volatile` để trình biên dịch không xóa mất vòng lặp đo.

---

## 2. "Thời gian thực" nên đo bằng hai con số, không phải một

Các bài báo thường trộn ba khái niệm khác nhau. (a) **Độ trễ phát hiện**: cần quan sát bao nhiêu giây hành vi trước khi kết luận đúng. (b) **Độ trễ suy luận**: mô hình chấm một mẫu mất bao lâu. (c) **Thông lượng và tài nguyên** (CPU, RAM). Một ví dụ cho thấy phải cộng chúng lại: Kitsune cần khoảng 1 giây để cuộc tấn công tích lũy, cộng thêm 0,54 giây suy luận ([DeviceRadar, arXiv 2404.12738](https://arxiv.org/abs/2404.12738)). Định nghĩa đề xuất cho đồ án: pipeline đạt thời gian thực nếu **thông lượng lớn hơn tốc độ sinh cửa sổ syscall** và **thời gian đến khi phát hiện (TTD) ngắn hơn lúc Mirai bắt đầu quét Telnet**.

| Nghiên cứu | Kết quả liên quan |
|---|---|
| Rhode và cs. 2018 (Windows, GRU trên 10 chỉ số hệ thống/giây) | Độ chính xác **80% sau 1 s, 93% sau 5 s, 96% sau 19 s**. Các chỉ số này gần với dữ liệu SAR. Nhóm "bot" đạt khoảng 90% ngay từ đầu ([ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)) |
| Rhode và cs. 2019 (phát hiện theo tiến trình, tự động diệt tiến trình) | Ngăn 92% file bị ransomware mã hóa nhưng FPR 14%. Lấy **trung bình trượt 2 cửa sổ** hoặc **chỉ báo động khi có ít nhất 2 cảnh báo** giúp TNR tăng 10–20 điểm, chỉ mất khoảng 3 điểm TPR ([arXiv 1902.02598](https://arxiv.org/pdf/1902.02598)) **[preprint]** |
| Shamim và cs. 2023 (Raspberry Pi 4, đoạn khoảng 32 syscall) | **8 ms/đoạn, 28,4% CPU, 37,9 MB RAM** ([PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)) |
| PROPEDEUTICA | Phát hiện trong dưới 0,1 s trên CPU ([arXiv 1712.01145](https://arxiv.org/abs/1712.01145)) **[chỉ tóm tắt]** |

**Cách làm với repo.** Pipeline hiện tại gộp *toàn bộ* các dòng của mỗi Hash thành mean/std/max. Như vậy mô hình chỉ đưa ra quyết định sau khi mẫu đã chạy xong. Để phát hiện sớm, ta tính cùng các đặc trưng đó nhưng chỉ trên **N cửa sổ đầu tiên**, với N ∈ {1, 2, 3, 5, 10, 20, 50, 100}. Sau đó vẽ đường F1/Recall Mirai theo N, tương tự Bảng 7 của Rhode ([ar5iv](https://ar5iv.labs.arxiv.org/html/1708.03513)). Ở chế độ trực tuyến, một mô hình chấm từng cửa sổ và cho ra xác suất p_t. Hệ thống báo động khi trung bình p của m cửa sổ gần nhất vượt ngưỡng τ, hoặc khi có k cảnh báo trong m cửa sổ. Chọn (k, m, τ) trên tập validation sao cho FPR tính theo từng mẫu lành tính không quá khoảng 1%. Nên tách riêng bài toán **Mirai so với lành tính** (nhị phân) để đáp ứng đúng yêu cầu "ít nhất 1 loại mã độc".

**Vì sao Mirai là lựa chọn hợp lý.** Kết quả cross-architecture của repo cho Mirai **recall > 0,99 trên cả 4 kiến trúc**. Điểm yếu là precision trên ARM chỉ 0,58, tức là nhiều mẫu thuộc lớp khác bị nhận nhầm là Mirai. Mô hình nhị phân Mirai/lành tính có ngưỡng được hiệu chỉnh sẽ xử lý trực tiếp điểm yếu này. Về mặt hành vi, Mirai quét TCP SYN ngẫu nhiên vào cổng 23/2323 ([Antonakakis và cs. 2017](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf)), khoảng 90% vào cổng 23 và 10% vào 2323 ([arXiv 1901.04805](https://arxiv.org/abs/1901.04805)). Vì vậy số lời gọi `socket`/`connect` trong vài cửa sổ đầu là tín hiệu mạnh. Đây là suy luận, chưa có bài báo nào công bố đường cong độ chính xác theo thời gian cho Mirai trên syscall. **Giới hạn cần ghi rõ:** các mẫu Mirai "ngủ" không quét nên sẽ không bị phát hiện sớm. Hãy báo cáo nhóm này riêng ([Research Square](https://www.researchsquare.com/article/rs-10427932) **[preprint, chỉ tóm tắt]**).

**Điều cần kiểm tra trong dữ liệu.** Trang UNB không nói kích thước cửa sổ strace và không nói thời gian chạy mỗi mẫu ([UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html)). Hãy dùng `src/inspect_columns.py` để xem file STRACE.parquet có cột thời gian hoặc thứ tự cửa sổ không. Nếu không có thì không đổi được N cửa sổ sang giây, và đồ án chỉ báo cáo TTD theo số cửa sổ.

**Khi triển khai thật.** strace dựa trên ptrace nên tốn kém: làm RocksDB chậm 1,71 lần, trong khi các công cụ eBPF chỉ làm chậm 1,04–1,37 lần ([arXiv 2304.08569](https://arxiv.org/abs/2304.08569)). Trong bài kiểm tra cực đoan, strace làm chậm 102 lần, còn eBPF 2,4 lần ([syscount.bt man page](https://dyn.manpages.debian.org/testing/bpftrace/syscount.bt.8.en.html)). Đồ án nên viết rằng strace chỉ là cách thu thập ngoại tuyến, còn khi triển khai có thể dùng eBPF. Lưu ý nhiều kernel OpenWrt không bật eBPF **[chưa kiểm chứng]**.

---

## 3. QEMU chứng minh bộ phát hiện chạy được trên ARM/MIPS, không đo được độ trễ thật

| Chế độ | Dùng để làm gì | Hạn chế |
|---|---|---|
| **QEMU user-mode** (`qemu-arm`, `qemu-mips`, `qemu-mipsel`) | Chạy thẳng một file ELF biên dịch chéo. Nhanh nhất để chứng minh "chạy đúng trên ARM/MIPS" ([QEMU docs](https://www.qemu.org/docs/master/user/main.html)) | Không chạy được `strace` thật vì không hỗ trợ ptrace ([QEMU docs](https://www.qemu.org/docs/master/user/main.html)) |
| **QEMU full-system + OpenWrt** | Thiết bị IoT giả lập thật sự, cùng loại môi trường đã sinh ra bộ dữ liệu ([UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html), [Sandbox repo](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)) | Cài đặt lâu hơn. OpenWrt dùng musl nên phải liên kết tĩnh |
| Docker `--platform` | ARM chạy ngay trên Docker Desktop ([Docker docs](https://docs.docker.com/build/building/multi-platform/)) | **Không có MIPS 32-bit** trong danh sách binfmt ([tonistiigi/binfmt](https://github.com/tonistiigi/binfmt)) |
| Firmadyne / FirmAE / EMUX | Giả lập firmware của router thật. FirmAE nâng tỉ lệ thành công từ 16,28% lên 79,36% ([FirmAE](https://github.com/pr0v3rbs/FirmAE)) | Quá nặng nếu chỉ để chạy một file C. Nên chỉ trích dẫn làm tổng quan |

Lệnh OpenWrt chính thức cho MIPS LE: `qemu-system-mipsel -kernel openwrt-malta-le-vmlinux-initramfs.elf -nographic -m 256`. Cho ARM: `qemu-system-arm -nographic -M virt -m 64 -kernel openwrt-armvirt-zImage-initramfs`. Từ OpenWrt 23 trở đi, target ARM đổi tên thành `armsr` ([OpenWrt QEMU guide](https://openwrt.org/docs/guide-user/virtualization/qemu)). Ubuntu 24.04 trong WSL có sẵn gói `gcc-mipsel-linux-gnu` 12.2 ([packages.ubuntu.com](https://packages.ubuntu.com/search?keywords=gcc-mipsel-linux-gnu&searchon=names&suite=all&section=all)). **MinGW chỉ sinh file .exe cho Windows**, nên mọi bản build cho thiết bị IoT phải làm trong WSL. Chuỗi lệnh đề xuất **[chưa kiểm chứng]**: `apt install qemu-user-static gcc-arm-linux-gnueabihf gcc-mips-linux-gnu gcc-mipsel-linux-gnu`, sau đó `<cross>-gcc -static -O2 ... -lm`, rồi `qemu-mipsel-static ./det_mipsel input.csv`.

**Về độ trễ đo trong QEMU.** Giả lập TCG chậm khoảng **10 lần** so với chạy native, và con số này thay đổi theo cấu hình ([Linaro blog](https://www.linaro.org/blog/qemu-a-tale-of-performance-analysis/)). Vì vậy chỉ được ghi là "độ trễ giả lập (QEMU TCG trên CPU X)" và chỉ so sánh tương đối giữa các kiến trúc. QEMU kiểm chứng được tính đúng về endianness (MIPS big-endian so với little-endian), kích thước file nhị phân và RAM khi giới hạn bằng `-m 64`. Muốn có số liệu thiết bị thật, cách rẻ nhất là một Raspberry Pi (ARM) hoặc một router OpenWrt cũ dùng chip MIPS **[chưa kiểm chứng về giá và model]**. **An toàn:** chỉ chạy bộ phát hiện và các file đặc trưng đã trích xuất. Không chạy mẫu mã độc thật trên máy cá nhân.

---

## 4. Tư liệu lý thuyết có trích dẫn cho từng chương

### Chương tổng quan: Mirai dạy ta vì sao IoT dễ bị chiếm quyền

Nguồn mã độc của bộ dữ liệu là honeypot **IoTPOT** của Đại học Quốc gia Yokohama. IoTPOT ghi nhận tấn công Telnet vào thiết bị IoT tăng vọt từ năm 2014 ([USENIX WOOT'15](https://www.usenix.org/conference/woot15/workshop-program/presentation/pa)), với 900.000 cuộc tấn công từ 150.000 thiết bị trong giai đoạn 4–7/2015 ([YNU](https://www.ripo.ynu.ac.jp/topics/YNUResearch/YNUResearchen001_20161130.pdf)). Mirai thử 10 cặp tài khoản/mật khẩu chọn ngẫu nhiên từ danh sách 62 cặp. Mạng botnet này đạt khoảng 65.000 thiết bị trong 20 giờ đầu và đỉnh khoảng 600.000 thiết bị. **Brazil, Colombia và Việt Nam chiếm 41,5% số thiết bị nhiễm** ([Antonakakis và cs. 2017](https://www.usenix.org/system/files/conference/usenixsecurity17/sec17-antonakakis.pdf)). Mã nguồn Mirai bị công bố ngày 30/9/2016 và sinh ra nhiều biến thể (cùng nguồn). Các họ mã độc khác: DarkNexus được biên dịch cho 12 kiến trúc ([Bitdefender](https://www.bitdefender.com/files/News/CaseStudies/study/319/Bitdefender-PR-Whitepaper-DarkNexus-creat4349-en-EN-interactive.pdf)); Tsunami/Kaiten điều khiển qua IRC ([AhnLab ASEC](https://asec.ahnlab.com/en/54647/)). Số liệu gần đây là telemetry của các hãng, cần ghi rõ như vậy khi trích. Theo Zscaler (11/2025), Mirai chiếm khoảng 40% giao dịch mã độc IoT bị chặn, và Mirai + Mozi + Gafgyt chiếm khoảng 75% ([Zscaler](https://ir.zscaler.com/node/15351)). Cloudflare ghi nhận botnet IoT Aisuru tạo ra cuộc DDoS kỷ lục 29,7 Tbps ([Cloudflare Q3/2025](https://blog.cloudflare.com/ddos-threat-report-2025-q3/)). Không trích con số "tăng 124%" của SonicWall khi chưa kiểm tra báo cáo gốc.

### Chương dữ liệu: CIC-YNU-IoTMal khác các bộ trước ở dữ liệu host đa kiến trúc

| Bộ dữ liệu | Năm | Loại dữ liệu | Nguồn |
|---|---|---|---|
| N-BaIoT | 2018 | Mạng, 9 thiết bị, Mirai/BASHLITE | [UCI](https://archive.ics.uci.edu/dataset/442/detection+of+iot+botnet+attacks+n+baiot) |
| Bot-IoT | 2019 | Mạng (mô phỏng), >72 triệu bản ghi | [UNSW](https://research.unsw.edu.au/projects/bot-iot-dataset) |
| IoT-23 | 2020 | Mạng, 23 lần bắt gói tin | [Stratosphere](https://www.stratosphereips.org/datasets-iot23) |
| TON_IoT | 2019–21 | Kết hợp: telemetry, mạng, log hệ điều hành | [UNSW](https://research.unsw.edu.au/projects/toniot-datasets) |
| MedBIoT | 2020 | Mạng, 83 thiết bị | [NAU](https://experts.nau.edu/en/publications/medbiot-generation-of-an-iot-botnet-dataset-in-a-medium-sized-iot/) |
| CICIoT2023 | 2023 | Mạng, 105 thiết bị, 33 kiểu tấn công | [MDPI](https://www.mdpi.com/1424-8220/23/13/5941) |
| **CIC-YNU-IoTMal** | 2026 | **Host (strace, sar) + mạng (pcap), 4 kiến trúc** | [UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html) |

Theo trang UNB, mỗi mẫu được chạy trong máy ảo QEMU/OpenWrt. tshark bắt gói tin trên giao diện tap, strace ghi syscall kèm thời gian, sar ghi CPU/RAM/I/O mỗi giây. Có 7 họ mã độc được liệt kê, nhưng phần đóng góp lại viết "8 loại" (mâu thuẫn ngay trên trang). Số dòng STRACE: ARM 645.518, MIPS 430.540, MIPSEL 516.679, x86 529.212 ([UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)). DOI 10.1016/j.is.2026.102722 **[chưa kiểm chứng]**. Bảng kết quả gốc (Table 8) của bài báo không truy cập được. Đặc trưng **tĩnh** (opcode, CFG) rẻ nhưng gặp khó vì nhiều kiến trúc và bị nén/làm rối mã. Đặc trưng **động** không phụ thuộc kiến trúc tập lệnh nhưng bỏ sót mẫu "ngủ" ([arXiv 2509.03442](https://arxiv.org/abs/2509.03442); [ICT Express survey](https://doaj.org/article/02336859a85441ffad7970739e4d0ff1)). Một cách thay thế bằng đặc trưng tĩnh, trích syscall từ ELF ARM, đạt F1 96,86% ([Electronics 2024](https://doi.org/10.3390/electronics13152906)).

### Chương mô hình: cây tăng cường thắng học sâu trên dữ liệu bảng

Các công trình gốc nên trích: Random Forest ([Breiman 2001, PDF tác giả](https://www.stat.berkeley.edu/~breiman/randomforest2001.pdf)), XGBoost ([arXiv 1603.02754](https://arxiv.org/abs/1603.02754)), LightGBM với GOSS/EFB ([NeurIPS 2017](https://papers.nips.cc/paper/2017/hash/6449f44a102fde848669bdd9eb6b76fa-Abstract.html)), LSTM (DOI [10.1162/neco.1997.9.8.1735](https://doi.org/10.1162/neco.1997.9.8.1735), bài gốc phải trả phí). Kết quả của repo, LightGBM tốt hơn LSTM, khớp với hai benchmark: cây vẫn thắng học sâu trên dữ liệu dạng bảng ([Grinsztajn và cs. 2022](https://arxiv.org/abs/2207.08815); [Shwartz-Ziv & Armon](https://arxiv.org/abs/2106.03253)). LSTM chỉ có lợi thế khi được nạp các cửa sổ *liên tiếp* của cùng một mẫu theo đúng thứ tự thời gian.

### Chương chọn và trích xuất đặc trưng: ba họ phương pháp

Ba họ phương pháp là **lọc** (phương sai, MI, χ², ANOVA-F), **bao** (RFE) và **nhúng** (độ quan trọng từ cây, L1) ([Guyon & Elisseeff, JMLR 2003](https://www.jmlr.org/papers/v3/guyon03a.html)). scikit-learn có sẵn `VarianceThreshold`, `SelectKBest`, `RFECV`, `SelectFromModel` ([sklearn](https://scikit-learn.org/stable/modules/feature_selection.html)). Độ quan trọng tính theo impurity bị lệch về các đặc trưng có nhiều giá trị khác nhau, nên dùng permutation importance để kiểm tra lại ([sklearn](https://scikit-learn.org/stable/modules/permutation_importance.html)). Một ví dụ áp dụng cho IoT: MI kết hợp PCA và ANOVA-F trên N-BaIoT ([PMC8749651](https://www.ncbi.nlm.nih.gov/pmc/articles/PMC8749651/)). Repo hiện chỉ lọc theo phương sai gần bằng 0. Giảm 1.147 đặc trưng xuống khoảng 100–200 sẽ thu nhỏ mã C và tăng tốc suy luận **[ước lượng]**. Bước chọn đặc trưng phải chỉ fit trên tập train.

### Chương XAI: TreeSHAP cho cây, LIME để so sánh

SHAP dựa trên giá trị Shapley, là nghiệm duy nhất thỏa mãn ba tính chất local accuracy, missingness và consistency ([Lundberg & Lee 2017](https://arxiv.org/abs/1705.07874)). TreeSHAP tính SHAP chính xác cho cây trong thời gian đa thức ([arXiv 1905.04610](https://arxiv.org/abs/1905.04610)). LIME khớp một mô hình tuyến tính quanh từng mẫu ([arXiv 1602.04938](https://arxiv.org/abs/1602.04938)). Repo đã có `src/shap_explain.py`. Phần đáng làm thêm là so sánh top đặc trưng SHAP giữa các kiến trúc, đặc biệt trên ARM, nơi F1 chỉ 0,28, để phát hiện **tương quan giả**. Đây là một trong 10 cạm bẫy ML trong bảo mật của Arp và cs. ([arXiv 2010.09470](https://arxiv.org/abs/2010.09470)). Chưa tìm thấy bài báo mở nào áp dụng SHAP cho đặc trưng strace/sar của mã độc IoT. Đây có thể là điểm mới của đồ án (chưa tra cứu hết).

### Chương đánh giá: F1-macro và MCC, chia theo mã nhị phân

Accuracy gây hiểu lầm khi dữ liệu mất cân bằng. MCC chỉ cao khi mô hình làm tốt ở cả bốn ô của ma trận nhầm lẫn ([Chicco & Jurman 2020](https://bmcgenomics.biomedcentral.com/articles/10.1186/s12864-019-6413-7)). Với dữ liệu mất cân bằng, đường PR có ích hơn ROC ([Saito & Rehmsmeier 2015](https://journals.plos.org/plosone/article?id=10.1371/journal.pone.0118432)). Trên bộ dữ liệu này, chia ngẫu nhiên theo dòng làm rò rỉ thông tin: mọi cửa sổ test đều có cùng Hash với dữ liệu train, và 3,04% là bản trùng y hệt ([Research Square](https://www.researchsquare.com/article/rs-10427932) **[preprint, chỉ tóm tắt]**). Repo đã tránh được lỗi này vì gộp theo Hash *trước* khi chia.

---

## 5. Repo đã chia đúng theo mã nhị phân nhưng còn ba lỗ rò nhỏ

| Vấn đề | Vị trí | Mức độ | Cách sửa |
|---|---|---|---|
| Điền NaN bằng giá trị trung bình tính trên **toàn bộ** dữ liệu trước khi chia | `src/data_loader.py` (khoảng dòng 178) | Nhẹ. Thuộc nhóm "selective snooping" của Arp và cs. ([arXiv 2010.09470](https://arxiv.org/abs/2010.09470)) | Tính mean trên tập train, giống cách `src/cross_architecture_test.py` đang làm |
| Lọc phương sai gần 0 trên toàn bộ dữ liệu | `src/data_loader.py` (khoảng dòng 278) | Nhẹ | Gọi `drop_near_zero_variance` sau khi chia, chỉ trên tập train |
| `StandardScaler` của LSTM fit trên toàn bộ dữ liệu | `src/train_lstm.py` (khoảng dòng 157) | Nhẹ | Fit trên tập train |
| `ARCHITECTURES` viết hoa, thư mục `dataset/arm...` viết thường | `src/config.py` dòng 41 | **Hỏng trên Linux/WSL** (Windows không phân biệt hoa thường) | Dùng `arch.lower()` trong `get_arch_paths` |
| Python 3.14 thiếu pyarrow | môi trường | Không đọc được parquet | Tạo venv Python 3.13 |
| Chưa đo độ trễ suy luận, chưa chọn đặc trưng | toàn repo | Thiếu nội dung cho yêu cầu "thời gian thực" | Xem kế hoạch bên dưới |

Kết quả cross-architecture (F1-macro: ARM 0,28, MIPS 0,76, MIPSEL 0,76, x86 0,54) cho thấy mô hình học nhiều đặc điểm riêng của từng kiến trúc. Ghi chú nghiên cứu nêu giả thuyết rằng số hiệu syscall và ABI khác nhau giữa các kiến trúc, nên số đặc trưng mỗi kiến trúc cũng khác (392–461) ([UNB](https://unb.ca/cic/datasets/ynu-iot-2026.html)). Giả thuyết này chưa được kiểm chứng. Nếu đúng, chuẩn hóa tên syscall giữa các kiến trúc trước khi gộp có thể cải thiện kết quả ARM.

---

## Kế hoạch hành động theo thứ tự ưu tiên

Thời gian là **[ước lượng]** cho một sinh viên làm việc toàn thời gian.

**Nhóm A: dọn nền (làm trước, khoảng 1–1,5 ngày)**

| # | Việc | File | Thời gian |
|---|---|---|---|
| A1 | Tạo venv Python 3.13 có pyarrow. Sửa `get_arch_paths` dùng chữ thường | `src/config.py`, `requirements.txt` | 1 giờ |
| A2 | Chuyển bước điền NaN và lọc phương sai vào sau khi chia, fit trên train | `src/data_loader.py`, `src/train_tree_models.py` | 3 giờ |
| A3 | Fit scaler LSTM trên tập train | `src/train_lstm.py` | 1 giờ |
| A4 | Chạy lại, báo cáo F1-macro **và MCC** trước/sau khi sửa | `src/evaluate.py` | 3 giờ |

**Nhóm B: mô hình sang C và đo độ trễ (khoảng 4–5 ngày)**

| # | Việc | File | Thời gian |
|---|---|---|---|
| B1 | Chọn đặc trưng (SelectFromModel/SHAP, top 100–200, chỉ trên train). Huấn luyện mô hình **Mirai so với lành tính** và một bản nhiều lớp gọn hơn | mới: `src/select_features.py` | 1 ngày |
| B2 | Xuất mô hình: `booster_.save_model` → Treelite → `tl2cgen.export_srcpkg(parallel_comp=…)` | mới: `src/export_to_c.py` → `c/model/` | 0,5 ngày |
| B3 | Viết `c/ioc_infer.c`: đọc CSV đặc trưng, gọi `predict`, đo QPC/`clock_gettime`, in median/p95/p99 | mới: `c/ioc_infer.c`, `c/Makefile` | 1 ngày |
| B4 | So khớp Python và C trên toàn tập test (tỉ lệ trùng argmax, Δxác suất lớn nhất). Đo `predict_proba` 1 dòng bằng `perf_counter_ns` làm mốc | mới: `src/benchmark_latency.py` | 1 ngày |
| B5 | Bảng kết quả: µs/dòng (Python, C/MinGW), kích thước nhị phân, RAM | `outputs/latency/` | 0,5 ngày |

**Nhóm C: phát hiện sớm Mirai (khoảng 4–6 ngày)**

| # | Việc | File | Thời gian |
|---|---|---|---|
| C1 | Kiểm tra STRACE.parquet có cột thứ tự/thời gian cửa sổ không | `src/inspect_columns.py` | 2 giờ |
| C2 | Tạo đặc trưng tiền tố: mean/std/max trên N cửa sổ đầu, N ∈ {1, 2, 3, 5, 10, 20, 50, 100}. Chia `GroupShuffleSplit` theo Hash | mới: `src/early_detection.py` | 1,5 ngày |
| C3 | Vẽ đường F1/Recall Mirai và FPR lành tính theo N | `src/visualize_results.py` | 1 ngày |
| C4 | Mô phỏng chế độ trực tuyến: p_t từng cửa sổ, quy tắc k-trong-m hoặc trung bình trượt. Báo cáo trung vị/p90 TTD | `src/early_detection.py` | 1,5 ngày |
| C5 | Tách riêng mẫu Mirai "ngủ" (ít cửa sổ hoặc ít syscall mạng), báo cáo ngoài đường cong | `src/early_detection.py` | 0,5 ngày |

**Nhóm D: chạy trên thiết bị IoT giả lập (khoảng 3–4 ngày)**

| # | Việc | File | Thời gian |
|---|---|---|---|
| D1 | Trong WSL Ubuntu 24.04: cài `qemu-user-static` và gcc chéo cho ARM/MIPS/MIPSEL | mới: `emu/setup_wsl.sh` | 2 giờ |
| D2 | Biên dịch tĩnh `ioc_infer` cho 3 kiến trúc. Kiểm tra bằng `file`. Chạy qua `qemu-*-static` và so kết quả với bản x86 | mới: `emu/build_cross.sh`, `emu/run_user.sh` | 1 ngày |
| D3 | Khởi động OpenWrt malta-le/malta-be/armsr bằng `qemu-system-*` với `-m 64`. Chép file nhị phân vào qua scp, chạy, đo RSS | mới: `emu/run_openwrt.sh` | 1,5 ngày |
| D4 | Ghi kết quả dưới tên "độ trễ giả lập", so sánh tương đối giữa các kiến trúc. Nếu mượn được Raspberry Pi thì đo thêm trên máy thật | `outputs/latency/` | 0,5 ngày |

**Nhóm E: viết lý thuyết và XAI (khoảng 3 ngày, làm song song)**

| # | Việc | File | Thời gian |
|---|---|---|---|
| E1 | Viết chương tổng quan và chương dữ liệu từ mục 4 (bảng so sánh dataset) | báo cáo đồ án | 1 ngày |
| E2 | Chạy SHAP theo từng kiến trúc, so sánh top-20 đặc trưng giữa ARM và MIPS để tìm tương quan giả | `src/shap_explain.py` | 1 ngày |
| E3 | Thêm LIME cho vài mẫu Mirai bị nhầm trên ARM | `src/shap_explain.py` | 0,5 ngày |
| E4 | Kiểm tra lại DOI của bài báo gốc, xin bản toàn văn qua thư viện hoặc giảng viên | — | 0,5 ngày |

---

## Kết luận

Điểm then chốt là **mô hình không phải nút thắt cổ chai**. Theo suy luận từ benchmark lleaves và số liệu trên Raspberry Pi, một rừng cây biên dịch sang C chấm một cửa sổ chỉ mất vài đến vài chục micro-giây, nhanh hơn nhiều so với thời gian sinh ra một cửa sổ syscall ([lleaves](https://github.com/siboehm/lleaves); [PMC9861298](https://pmc.ncbi.nlm.nih.gov/articles/PMC9861298/)). Hai yếu tố thực sự quyết định "thời gian thực" là cần quan sát bao nhiêu cửa sổ trước khi kết luận và chi phí thu thập syscall. Vì vậy chương đóng góp của đồ án nên lấy **đường cong F1 Mirai theo số cửa sổ** và **bảng độ trễ C trên 3 kiến trúc giả lập** làm kết quả chính, không chỉ đưa ra con số F1-macro toàn cục.

Nhược điểm hiện có cũng có thể biến thành điểm mạnh nếu trình bày thẳng thắn. F1 ARM 0,28 khi đánh giá chéo kiến trúc, cùng nguy cơ bỏ sót Mirai "ngủ", đều là minh chứng cụ thể cho các cạm bẫy mà Arp và cs. cảnh báo ([arXiv 2010.09470](https://arxiv.org/abs/2010.09470)). Kết hợp SHAP theo kiến trúc với phân tích nhóm mẫu "ngủ" sẽ cho thấy mô hình học hành vi thật hay học đặc điểm riêng của môi trường thu thập. Đây là câu hỏi mà một hội đồng chấm thi gần như chắc chắn sẽ đặt ra.
