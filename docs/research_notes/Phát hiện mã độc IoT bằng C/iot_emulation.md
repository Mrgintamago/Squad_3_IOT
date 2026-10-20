# Giả lập thiết bị IoT (ARM / MIPS / MIPSEL / x86) trên Windows 11 để chạy chương trình C phát hiện mã độc, và cách các sandbox mã độc IoT dùng giả lập

Ngày tìm hiểu: 2026-10-11. Máy chủ: Windows 11 + Docker Desktop + WSL2 + MinGW.
Lệnh có đánh dấu **[chưa kiểm chứng]** là từ hiểu biết chung, không lấy từ nguồn đã đọc. Hãy chạy thử trước khi đưa vào đồ án.

## Q1. QEMU chế độ user và chế độ toàn hệ thống; cài trong WSL2/Docker; các nền tảng Docker

### Ý chính
Chế độ user (`qemu-arm`, `qemu-mips`, `qemu-mipsel`) chạy trực tiếp một file ELF đã biên dịch chéo trên nhân WSL2. Đây là đường nhanh nhất để có "bộ phát hiện C chạy trên ARM/MIPS". Chế độ toàn hệ thống (`qemu-system-arm -M virt`, `qemu-system-mips -M malta`) khởi động một nhân và userland thật như OpenWrt, nên mới đúng là "thiết bị IoT giả lập" và khớp với cách bộ dữ liệu được tạo ra. Bộ hỗ trợ binfmt của Docker có ARM nhưng **không có MIPS 32-bit**, nên với MIPS/MIPSEL hãy dùng `qemu-user-static` cài bằng apt trong WSL2, hoặc QEMU toàn hệ thống.

### Dẫn chứng
- Tài liệu chế độ user của QEMU liệt kê `qemu-arm`, `qemu-armeb`, `qemu-mips` / `qemu-mipsel` (ABI O32), `qemu-mips64` / `qemu-mips64el` (N64), `qemu-mipsn32(el)`, `qemu-i386` và `qemu-x86_64`. Tài liệu là của QEMU 11.1.50, nhánh đang phát triển. — [Tài liệu QEMU chế độ user](https://www.qemu.org/docs/master/user/main.html)
- `-L path` đặt tiền tố đường dẫn cho trình nạp ELF của máy khách, cần cho file liên kết động. — [Tài liệu QEMU chế độ user](https://www.qemu.org/docs/master/user/main.html)
- Theo dõi syscall ở chế độ user dùng biến môi trường `QEMU_STRACE`, và kết quả "không đầy đủ". `strace` thật **không** chạy được dưới chế độ user vì ptrace chưa được cài đặt. Các giới hạn khác: cờ clone bị hạn chế, và mô hình bộ nhớ của máy chủ và máy khách khác nhau. — [Tài liệu QEMU chế độ user](https://www.qemu.org/docs/master/user/main.html)
- Docker Desktop mặc định hỗ trợ chạy và build image đa nền tảng qua giả lập. Không cần "cấu hình gì" vì QEMU đã đóng gói sẵn trong máy ảo của nó. Trên Linux thuần, cài bằng `docker run --privileged --rm tonistiigi/binfmt --install all`, rồi kiểm tra cờ `F` trong `/proc/sys/fs/binfmt_misc/qemu-*`. — [Tài liệu Docker, đa nền tảng](https://docs.docker.com/build/building/multi-platform/)
- Các nền tảng tonistiigi/binfmt ghi trong tài liệu: linux/amd64, arm64, riscv64, ppc64le, s390x, 386, arm/v7, arm/v6. Danh sách trình giả lập **không có MIPS**. Ví dụ kết quả của nó ghi qemu v6.0.0, có thể đã cũ. — [tonistiigi/binfmt](https://github.com/tonistiigi/binfmt)
- multiarch/qemu-user-static cài bằng `docker run --rm --privileged multiarch/qemu-user-static --reset -p yes`. Các ví dụ trong README gồm arm64v8, arm32v6/v7, ppc64le, s390x và i386, không nhắc tới MIPS. Ví dụ kết quả ghi QEMU 4.0.0. — [multiarch/qemu-user-static](https://github.com/multiarch/qemu-user-static)

### Suy luận
- **Đường nhanh khuyến nghị (WSL2 Ubuntu 24.04) [chưa kiểm chứng]:**
  ```bash
  sudo apt update
  sudo apt install qemu-user-static binfmt-support \
       gcc-arm-linux-gnueabihf gcc-mips-linux-gnu gcc-mipsel-linux-gnu gcc-i686-linux-gnu
  arm-linux-gnueabihf-gcc -static -O2 detector.c -o det_arm   -lm
  mips-linux-gnu-gcc      -static -O2 detector.c -o det_mips  -lm
  mipsel-linux-gnu-gcc    -static -O2 detector.c -o det_mipsel -lm
  file det_*                       # kiểm tra có dòng "ELF 32-bit MSB/LSB, ARM/MIPS"
  qemu-arm-static ./det_arm  input.csv   # hoặc chạy thẳng ./det_arm nếu binfmt đã đăng ký
  qemu-mips-static ./det_mips input.csv
  qemu-mipsel-static ./det_mipsel input.csv
  # nếu build động: qemu-mipsel -L /usr/mipsel-linux-gnu ./det_mipsel_dyn
  ```
  Liên kết tĩnh giúp bỏ hẳn bước chỉ sysroot bằng `-L`.
- Nền tảng Docker: linux/arm/v7 và linux/arm64 chạy được ngay trên Docker Desktop, và `docker run --platform linux/arm/v7 debian` là một "thiết bị ARM" rẻ. Tôi không tìm thấy tài liệu nào liệt kê image chính thức cho `linux/mips` hoặc `linux/mipsle` 32-bit. Debian có image `mips64le`, nhưng đó là ABI 64-bit, không phải thứ thiết bị IoT thời Mirai chạy. [chưa kiểm chứng; kiểm tra bằng `docker manifest inspect debian:bookworm`]
- Vì Docker không có nền tảng MIPS 32-bit, MIPS/MIPSEL nên chạy bằng qemu-user-static cài qua apt trong WSL2, hoặc bằng QEMU toàn hệ thống (Q3).
- Với đồ án: chế độ user chứng minh chương trình chạy đúng trên nhiều kiến trúc, còn OpenWrt toàn hệ thống chứng minh "chạy được trên thiết bị giả lập". Nên chuẩn bị cả hai.

### Còn thiếu
- Không có danh sách chính thức, cập nhật về các kiến trúc binfmt mà QEMU đóng gói trong Docker Desktop hỗ trợ. Chạy `ls /proc/sys/fs/binfmt_misc/` trong một container privileged để kiểm tra.
- Chưa kiểm tra QEMU đóng gói trong Docker Desktop có đăng ký mips/mipsel không.

## Q2. Trình biên dịch chéo: gói Debian/Ubuntu, musl, toolchain Buildroot, liên kết tĩnh

### Ý chính
Ubuntu 24.04 (bản WSL mặc định) có `gcc-mipsel-linux-gnu` 12.2, và các gói ARM/MIPS-BE tương ứng đặt tên theo cùng kiểu. Build với `-static` để một file chạy được cả trong qemu-user lẫn trong OpenWrt, vốn dùng libc musl chứ không phải glibc. Cách này tránh lỗi lệch libc.

### Dẫn chứng
- `gcc-mipsel-linux-gnu` có trong Ubuntu 22.04 (4:10.2.0-1) và Ubuntu 24.04 (4:12.2.0-4) cho máy chủ amd64/arm64/ppc64el. — [Tìm kiếm packages.ubuntu.com](https://packages.ubuntu.com/search?keywords=gcc-mipsel-linux-gnu&searchon=names&suite=all&section=all)
- LiSa build các image máy khách nhỏ bằng Buildroot, cho thấy Buildroot là công cụ tạo toolchain/rootfs thường dùng cho sandbox đa kiến trúc. — [LiSa](https://github.com/danieluhricek/LiSa)

### Suy luận
- OpenWrt dùng libc musl. File glibc liên kết động build bằng `mips-linux-gnu-gcc` sẽ không tìm thấy trình nạp trên OpenWrt, nên hãy dùng `-static` (glibc tĩnh dùng được cho bộ phát hiện chỉ tính toán, không gọi NSS/DNS) hoặc một toolchain chéo dùng musl. [chưa kiểm chứng]
- Lựa chọn musl: toolchain dựng sẵn ở musl.cc (ví dụ `mipsel-linux-musl-cross.tgz`, `mips-linux-musl-cross.tgz`, `arm-linux-musleabi-cross.tgz`, `i686-linux-musl-cross.tgz`), hoặc OpenWrt SDK cho đúng target. Dùng đúng toolchain của target đang giả lập cho kết quả sát thực nhất. [chưa kiểm chứng; chưa mở musl.cc]
- MinGW gcc trên Windows chỉ tạo file PE cho Windows. Vô dụng với thiết bị IoT, nên mọi việc biên dịch chéo phải làm trong WSL2 hoặc container Linux.
- Giữ mã mô hình sinh ra không phụ thuộc thư viện tính toán số thực nặng, hoặc liên kết tĩnh `-lm`. Một số CPU MIPS cho IoT không có FPU (soft-float). QEMU vẫn giả lập FPU, nhưng nếu khẳng định chạy được trên thiết bị thật thì phải ghi rõ ABI. [chưa kiểm chứng]

### Còn thiếu
- Chưa mở trang musl.cc hay OpenWrt SDK để xác nhận tên file và phiên bản hiện tại.
- Chưa kiểm tra phiên bản `gcc-mips-linux-gnu` và `gcc-arm-linux-gnueabihf`; đang giả định giống gói mipsel.

## Q3. Image dựng sẵn: OpenWrt, Buildroot, Debian

### Ý chính
Hướng dẫn QEMU chính thức của OpenWrt có lệnh chép là chạy cho malta-BE, malta-LE, armvirt/armsr và x86. Sandbox CIC-YNU-IoTMal cũng chạy OpenWrt, nên đây là lựa chọn dễ bảo vệ nhất cho đồ án. `qemu_mips32r2_malta_defconfig` và `qemu_arm_vexpress_defconfig` của Buildroot là phương án tự build.

### Dẫn chứng
- OpenWrt MIPS LE: `qemu-system-mipsel -kernel openwrt-malta-le-vmlinux-initramfs.elf -nographic -m 256`. — [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt MIPS BE có ổ đĩa và chuyển tiếp SSH: `qemu-system-mips -M malta -nographic -hda openwrt-malta-be-rootfs-ext4.img -kernel openwrt-malta-be-vmlinux.elf -append 'root=/dev/sda console=ttyS0' -nic hostfwd=tcp::1122-:22`. — [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt ARM: `qemu-system-arm -nographic -M virt -m 64 -kernel openwrt-armvirt-zImage-initramfs`. Từ OpenWrt 23 trở đi target tên là `armsr` (các bản: 25.12.5, 24.10.8, 23.05.6), còn 22.03 trở về trước tên là `armvirt`. — [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)
- OpenWrt x86: `qemu-system-x86_64 -M q35 -drive file=openwrt-x86_64-combined-ext4.img,id=d0,if=none,bus=0,unit=0 -device ide-hd,drive=d0,bus=ide.0`. Trước đó nới dung lượng bằng `qemu-img resize -f raw openwrt-*.img 300M`. — [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)
- Mạng: NAT chế độ user cho dải 10.0.2.0/24, tài liệu cũng có cách dùng tap/bridge. Trong phép thử của hướng dẫn, virtio-net-pci nhanh hơn e1000 rất nhiều. — [Hướng dẫn QEMU của OpenWrt](https://openwrt.org/docs/guide-user/virtualization/qemu)
- Các readme của Buildroot (board/qemu/mips32r2-malta, board/qemu/arm-vexpress) cho lệnh QEMU theo từng defconfig. Malta khởi động kernel + rootfs.ext2 với card mạng PCnet và mạng chế độ user. vexpress-a9 khởi động zImage + DTB + rootfs.ext2 trên thẻ SD với card mạng LAN9118. Console nối tiếp hiện ngay trong terminal khởi chạy. — [Readme malta của Buildroot](https://raw.githubusercontent.com/buildroot/buildroot/master/board/qemu/mips32r2-malta/readme.txt), [Readme arm-vexpress của Buildroot](https://raw.githubusercontent.com/buildroot/buildroot/master/board/qemu/arm-vexpress/readme.txt), [Danh sách thư Buildroot: thẻ defconfig cho mỗi lệnh qemu](https://buildroot.uclibc.org/lists/buildroot/2020-April/267893.html)

### Suy luận
- Quy trình Buildroot (WSL2) [chưa kiểm chứng cờ chính xác; xem readme]:
  ```bash
  git clone https://gitlab.com/buildroot.org/buildroot.git && cd buildroot
  make qemu_mips32r2el_malta_defconfig   # mipsel; qemu_mips32r2_malta_defconfig cho BE; qemu_arm_vexpress_defconfig cho ARM
  make -j$(nproc)                         # ~30-60 phút; tạo ra output/images/ + output/host/bin/<triple>-gcc
  qemu-system-mipsel -M malta -kernel output/images/vmlinux \
    -drive file=output/images/rootfs.ext2,format=raw -append "rootwait root=/dev/sda" \
    -nographic -net nic,model=pcnet -net user
  ```
  Thêm một lợi ích: Buildroot cho luôn trình biên dịch chéo khớp với image.
- Đưa bộ phát hiện vào máy khách OpenWrt: thêm `-nic user,hostfwd=tcp::2222-:22`, đặt mật khẩu root, `scp -P 2222 -O det_mipsel root@localhost:/tmp/`, rồi `ssh -p 2222 root@localhost /tmp/det_mipsel`. Với image initramfs, `/tmp` nằm trên RAM. [chưa kiểm chứng]
- Ngay trên Windows, QEMU cho Windows (bộ cài qemu.weilnetz.de) chạy được các lệnh này. Trong WSL2 thì đơn giản hơn: `sudo apt install qemu-system-mips qemu-system-arm qemu-system-x86`. [chưa kiểm chứng]
- Debian cũng có image netboot armhf/mipsel cho malta/vexpress, nhưng nặng hơn và ít "giống IoT" hơn OpenWrt.

### Còn thiếu
- Không mở được nguyên văn các readme của Buildroot, nên lệnh ở trên là dựng lại.
- Chưa kiểm tra OpenWrt 24.10/25.12 còn phát hành image malta trong thư mục tải về không.

## Q4. Framework giả lập firmware: Firmadyne, FirmAE, EMUX/ARMX, Greenhouse

### Ý chính
Các framework này chạy lại **image firmware của hãng** để tìm lỗ hổng, thường là ở dịch vụ web. Dùng chúng để chạy chương trình C của bạn thì quá nặng và dễ hỏng. Hãy trích chúng làm bối cảnh, còn demo thật thì dùng QEMU + OpenWrt/Buildroot.

### Dẫn chứng
- FirmAE là framework giả lập và phân tích lỗ hổng hoàn toàn tự động. Nó nâng tỷ lệ giả lập thành công từ 16,28% của Firmadyne lên 79,36% trên 1.124 image router/camera IP của 8 hãng, và được thử trên Ubuntu 20.04. — [FirmAE GitHub](https://github.com/pr0v3rbs/FirmAE)
- Greenhouse (USENIX Security 2023) chạy lại *một dịch vụ* từ firmware trong **qemu-user** thay vì toàn hệ thống. Nó chạy lại được 2.841 trên 7.140 image (39,7%) và tìm ra 717 lỗ hổng N-day và 26 lỗ hổng 0-day. Artifact là một Docker image. — [Trang USENIX](https://www.usenix.org/conference/usenixsecurity23/presentation/tay), [phụ lục artifact](https://usenix.org/system/files/usenixsecurity23-appendix-tay.pdf), [PDF bài báo](https://www.usenix.net/system/files/usenixsecurity23-tay.pdf)
- EMUX (trước đây là ARMX) của Saumil Shah là bộ script, nhân và hệ thống file dùng với QEMU để giả lập thiết bị IoT Linux ARM và MIPS. Phát hành dạng Docker image (`build-emux-volume`, `build-emux-docker`, `run-emux-docker`), các target có Damn Vulnerable ARM/MIPS Router, Tenda AC15 và Archer C9. Được trình bày tại CanSecWest 2022. — [README bản sao EMUX](https://github.com/Zzero00/emux), [CanSecWest 2022](https://www.secwest.net/csw22presentations/launching-emux-a-framework-for-emulating-arm-and-mips-iot-devices)

### Suy luận
- Trong bốn framework, EMUX dễ dùng nhất trên Windows vì chạy bằng Docker. Nó cho phép thả bộ phát hiện vào một router "thật" được giả lập (ví dụ Damn Vulnerable MIPS Router) để demo sát thực hơn, đổi lại tốn công cài đặt. Firmadyne và FirmAE giả định Ubuntu 20.04 chạy trực tiếp có PostgreSQL, nên trong WSL2 sẽ gặp trục trặc. [chưa kiểm chứng]
- Cách trình bày trong đồ án: chạy lại toàn hệ thống (Firmadyne/FirmAE/EMUX) sát thực nhưng tỷ lệ thành công thấp, còn chạy lại ở không gian user (Greenhouse, Qiling) thì thực dụng. Lựa chọn của bạn phản ánh đúng sự đánh đổi này.

### Còn thiếu
- Chưa mở trực tiếp repo gốc therealsaumil/emux hay repo Firmadyne; bản sao và trang tổng hợp ghi lần push cuối là 8/2025.

## Q5. Các bộ dữ liệu / sandbox mã độc IoT thu strace/sar/pcap trong máy giả lập như thế nào

### Ý chính
Chính CIC-YNU-IoTMal 2026 chạy mẫu trong **máy ảo QEMU toàn hệ thống cài OpenWrt**, mỗi kiến trúc (ARM/MIPS/MIPSEL/x86) một máy ảo, chọn theo header ELF. Họ ghi `strace` và `sar` (mỗi 1 giây) trong máy ảo và `tshark` trên card mạng tap. Sandbox là mã nguồn mở và được điều phối bằng Docker. Vì vậy máy khách OpenWrt trên QEMU là môi trường gần nhất với môi trường sinh dữ liệu.

### Dẫn chứng
- Bộ dữ liệu: 10.000 mẫu mã độc từ IoTPOT (Mirai, Bashlite/Gafgyt, DarkNexus, Rudedevil, Agent, Generic, Tsunami), cùng mẫu lành tính sinh bằng LLM, chạy trong "máy ảo QEMU cài OpenWrt". Kiến trúc nhận từ header ELF. strace ghi syscall kèm thời điểm/thời lượng trong máy ảo, sar ghi CPU/bộ nhớ/I/O mỗi 1 giây trong máy ảo, và tshark bắt gói trên card tap ảo. Trích dẫn: Dadkhah và cộng sự, "CIC-YNU-IoTMal: A comprehensive multilayer dataset for static and dynamic analysis of IoT malware behavior," *Information Systems* (2026) 102722. — [Trang bộ dữ liệu UNB CIC](https://unb.ca/cic/datasets/ynu-iot-2026.html)
- Repo sandbox: một bộ quản lý FastAPI + MongoDB cùng các worker chạy QEMU trên mạng Docker `sandboxnet`. Pha 1 khởi động máy ảo, cấu hình mạng và chạy mẫu dưới strace/sar/tshark. Pha 2 khởi động lại và chép `strace.log` và `sar.out` ra ngoài. Cần máy chủ Linux có TUN/TAP và container privileged, chạy bằng `docker compose up --build`, có tùy chọn `ALLOW_VM_INTERNET=false`. README cảnh báo máy ảo có internet thật "theo thiết kế". Không ghi loại máy QEMU, phiên bản OpenWrt hay thời gian chạy tối đa. — [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox)
- Một preprint trên Research Square ghi 20.273 file (so với 10.000 của UNB) và cho rằng chia ngẫu nhiên theo dòng làm rò rỉ thông tin. Khi chia theo từng file, 15,8% file tấn công không bị phát hiện. Đây là preprint, chưa bình duyệt. — [Research Square rs-10427932](https://www.researchsquare.com/article/rs-10427932)
- LiSa hỗ trợ x86_64, i386, arm, mips và aarch64 qua QEMU, với image máy khách build bằng Buildroot. Nó dùng module nhân SystemTap để theo dõi syscall, file và cây tiến trình, Radare2 để phân tích tĩnh, phân tích DNS/HTTP/Telnet/IRC, và chạy trên Celery/RabbitMQ. — [LiSa GitHub](https://github.com/danieluhricek/LiSa)
- V-Sandbox (Le & Ngo, IEEE Access tập 8, 2020, tr. 145768–145786, DOI 10.1109/ACCESS.2020.3014891) là sandbox botnet IoT dựa trên QEMU, hỗ trợ kết nối C&C, thư viện dùng chung và đa kiến trúc, đánh giá trên 6.141 mẫu. — [Bản ghi DOAJ](https://doaj.org/article/bb5a705af0cf4f9cb931d714b9416e12)
- IoT-BDA dùng QEMU với một nhóm máy ảo cho nhiều kiến trúc CPU, cộng một nhóm máy ảo Debian cũ để chạy lại các mẫu bị lỗi. — [arXiv 2105.11061](https://arxiv.org/pdf/2105.11061)
- IoTPOT (WOOT 2015) là honeypot cung cấp mẫu cho CIC-YNU. — [Bài IoTPOT](https://christian-rossow.de/publications/iotpot-woot2015.pdf)
- Một phương án chế độ user: cyber.wtf giả lập mã độc xóa dữ liệu AcidRain trên MIPS bằng Qiling (dựa trên Unicorn) trong Docker thay vì QEMU toàn hệ thống. Nhanh hơn và dễ gắn công cụ theo dõi hơn, nhưng giả lập syscall không chính xác như nhân thật. — [cyber.wtf 2024](https://cyber.wtf/2024/03/28/destructive-iot-malware-emulation-part-1-of-3-environment-setup/)

### Suy luận
- Đặc trưng dùng để train (strace/sar) đến từ **máy khách OpenWrt toàn hệ thống**. Nếu có lúc bộ phát hiện C cần đọc đặc trưng trực tiếp trên thiết bị, nó phải chạy trong cùng loại máy khách đó. Dưới qemu-user không có `strace` và `sar`, vì ptrace không được hỗ trợ (xem Q1).
- Demo đồ án có thể tự dựng lại một "worker": khởi động OpenWrt malta trong QEMU với card tap, `opkg install strace sysstat` (nếu có gói), chạy bộ phát hiện, và chạy tshark trên card tap của máy chủ. Cài tshark ở phía máy chủ. [chưa kiểm chứng tên gói]
- An toàn: chỉ chạy *bộ phát hiện* và các file CSV đặc trưng đã trích sẵn. Không chạy mẫu mã độc thật trên máy cá nhân. Nếu bắt buộc phải chạy, dùng `ALLOW_VM_INTERNET=false` / `-nic none` và không nối tap vào mạng LAN.

### Còn thiếu
- README không ghi phiên bản OpenWrt chính xác, loại máy QEMU và thời gian chạy tối đa mỗi mẫu của sandbox CIC-YNU. Đọc mã nguồn (phần worker) hoặc bài trên Information Systems để lấy.
  **Cập nhật 2026-10-20:** đã đọc trực tiếp image và mã nguồn worker (OpenWrt 18.06.1 cho ARM, SNAPSHOT cho MIPS/MIPSEL/x86, lệnh QEMU, 30 s mỗi mẫu). Xem `iot_emulation_kiem_chung.md` (cùng thư mục); image ở `emu/cic_images/`.
- Không đọc được toàn văn V-Sandbox để xác nhận image theo từng kiến trúc.

## Q6. Hiệu năng / chi phí: độ trễ đo trong QEMU có đại diện được không? Phương án phần cứng thật

### Ý chính
Không. Thời gian đo dưới QEMU TCG **không** đại diện cho phần cứng IoT thật. Chi phí phụ trội vào khoảng một bậc độ lớn (cỡ 10 lần) và thay đổi theo cấu hình, và một máy x86 nhanh còn có thể chạy MIPS 32-bit giả lập nhanh hơn một SoC router thật 580 MHz. Chỉ báo cáo số đo QEMU như số tương đối hoặc để chứng minh chạy đúng, còn độ trễ thật thì đo trên phần cứng giá rẻ.

### Dẫn chứng
- Linaro đo thời gian khởi động Android dưới TCG (máy khách aarch64 trên máy chủ x86-64) chậm khoảng 10 lần so với chạy trực tiếp. Bật thuật toán xác thực con trỏ mặc định tốn kém (QARMA5) làm chậm thêm, nên con số này nhạy với cấu hình. — [Linaro wiki](https://linaro.atlassian.net/wiki/x/CgBP3AY), [Blog Linaro](https://www.linaro.org/blog/qemu-a-tale-of-performance-analysis/)
- Một bài arXiv năm 2025 cho rằng TCG chậm vì bước biểu diễn trung gian (IR). Bản thử nghiệm của họ nhanh hơn QEMU-TCG tới 35 lần khi chạy RISC-V trên x86. — [arXiv 2501.03427](https://arxiv.org/abs/2501.03427)
- Chọn chế độ user hay chế độ hệ thống làm thay đổi đáng kể mức chậm đo được (chỉ là bối cảnh năm 2012). — [Fedora devel 2012](https://lists.fedoraproject.org/pipermail/devel/2012-March/164714.html)

### Suy luận
- QEMU kiểm chứng được: thứ tự byte (MIPS-BE so với MIPSEL khi đọc trọng số mô hình và phân tích đặc trưng), ABI, kích thước file tĩnh, lượng bộ nhớ dùng (`/usr/bin/time -v` hoặc VmRSS trong `/proc/self/status` của máy khách), và các chỉ số kiểu số lệnh thực thi. Giới hạn máy khách bằng `-m 64` cho một phép thử thiếu RAM đáng tin.
- QEMU không kiểm chứng được: độ trễ theo đồng hồ thực và %CPU. Nếu báo cáo thì ghi là "độ trễ giả lập (QEMU TCG trên <CPU máy chủ>)" và chỉ so *tương đối* giữa các kiến trúc trên cùng máy chủ, không bao giờ gọi là độ trễ của thiết bị.
- `-icount shift=N` của QEMU cho thời gian ảo tất định, có ích để so sánh lặp lại được nhưng vẫn không phải phần cứng thật. [chưa kiểm chứng]
- Phần cứng thật giá rẻ [chưa kiểm chứng giá và model, chưa tìm hiểu lần này]: Raspberry Pi (ARMv7/ARMv8; chạy trực tiếp file tĩnh armhf) cho ARM. Router OpenWrt cũ (MediaTek MT7621 = MIPS LE 1004Kc; Atheros/Qualcomm AR9xxx đời cũ = MIPS BE) cho MIPS/MIPSEL, với cùng userland OpenWrt như bộ dữ liệu. Cả hai đồ cũ khoảng dưới 30–60 USD.

### Còn thiếu
- Chưa tìm thấy benchmark công bố nào so MIPS32 giả lập bằng QEMU với SoC router MIPS thật, hay ARM-trên-x86 chế độ user với Raspberry Pi. Nếu thời gian quan trọng thì phải tự đo.
- Lần này chưa tìm hiểu giá và model Raspberry Pi hay router có nguồn dẫn.
