# emu/ — Giả lập thiết bị IoT giống môi trường CIC tạo dataset

File này ghi (1) image và cấu hình chính xác của CIC, (2) rà soát 6 câu hỏi Q1–Q6 trong
`docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation.md` theo từng môi
trường (Windows QEMU, WSL2, Docker, Linux), (3) các bước còn thiếu, làm đầu vào
cho script cài môi trường của nhóm.

Ngày rà soát: 2026-10-20. Ký hiệu: **[đã chạy thử]** = đã chạy trên Ubuntu 24.04
(giống bản WSL2 mặc định); **[đọc từ file]** = đọc trực tiếp trong image/mã nguồn
CIC; **[chưa kiểm chứng]** = chưa chạy, cần thử trước khi đưa vào script.

## 0. Cài đặt nhanh

| Máy | Làm gì |
|---|---|
| **Linux** (Ubuntu/Debian) | `bash emu/setup_env.sh` → chọn **1** |
| **Windows đã có WSL2 + Ubuntu** | Mở Ubuntu, clone repo vào `~` (không vào `/mnt/c`), `bash emu/setup_env.sh` → chọn **2** |
| **Windows chưa có WSL2** | PowerShell: `powershell -ExecutionPolicy Bypass -File emu\setup_windows.ps1` → chọn **1** (kiểm tra), **2** (cài WSL2 + Ubuntu 24.04), **3** (clone repo vào Ubuntu và chạy `setup_env.sh`) |

Chưa có repo trên Windows: repo đang để riêng tư, nên đăng nhập GitHub, mở `emu/setup_windows.ps1`
trên trang repo → nút **Download raw file**, rồi chạy file vừa tải. Ở bước 3, `git clone` trong Ubuntu
sẽ hỏi tên GitHub và mật khẩu: dùng Personal Access Token thay mật khẩu.

### `setup_env.sh` (Linux, WSL2)

1. Menu: **0** thoát, **1** Linux, **2** WSL2 (hoặc `--platform linux|wsl2` để bỏ qua menu). Script tự kiểm tra máy có đúng là WSL không và hỏi lại nếu chọn lệch.
2. Kiểm tra trước, **hỏi bạn đồng ý** ở mỗi lưu ý, chưa cài gì:
   - Không phải Ubuntu 24.04, hoặc máy không phải x86_64 (toolchain OpenWrt chỉ có bản x86_64).
   - WSL2: repo nằm trên `/mnt/c` (chậm, lỗi quyền), có vẻ là WSL1, thiếu `/dev/net/tun`, chưa bật systemd.
   - Dung lượng trống dưới ~2,5 GB.
   - Lựa chọn: cho user bắt gói bằng `tshark` không cần sudo; khởi động thử 4 image; cài Docker Engine (gói `docker.io`) trong máy và thêm user vào nhóm `docker`.
   - Docker đã có thì không cài thêm. Docker Desktop (Windows) có sẵn nhưng chưa bật WSL integration thì báo cách bật và hỏi trước khi cài Docker Engine.
3. **Quyền**: chạy bằng user thường. Script nói rõ việc nào cần sudo (cài gói apt, thêm nhóm, bật Docker, sửa `/etc/wsl.conf`) rồi mới hỏi mật khẩu. User không thuộc nhóm sudo → dừng và ghi cách xin quyền. Chạy bằng `sudo bash ...` → cảnh báo file sẽ thuộc root, hỏi có tiếp không.
4. In kế hoạch cài, hỏi lần cuối, rồi cài: gói apt → kiểm SHA-256 và giải nén image → tải và kiểm SHA-256 toolchain OpenWrt → biên dịch chéo + chạy thử 4 kiến trúc → khởi động thử 4 image → Docker (nếu chọn).
5. Cuối cùng sinh **`emu/setup_summary.md`** cho máy đó (thư mục nào là gì, vì sao có; lệnh biên dịch, khởi động từng máy ảo, tắt máy ảo, chạy lại, cài lại, khởi động lại WSL2/Docker) và **`emu/setup_env.log`**.
6. Chạy lại được nhiều lần: bước đã xong thì bỏ qua.

Đã chạy thử (2026-10-20): trên Ubuntu 24.04 có sẵn gói; trong container Ubuntu 24.04 sạch (cài từ đầu,
kể cả Docker Engine 29.1.3); user không thuộc nhóm sudo; user có sudo nhưng không nhập được mật khẩu;
chọn 0; chọn 2 trên máy không phải WSL. **Chưa chạy trên WSL2 thật.** Lệnh khởi động máy ảo
trong `setup_summary.md` đã chạy thử với MIPSEL (tắt bằng `poweroff`) và ARM (thoát bằng Ctrl+A X).

### `setup_windows.ps1` (Windows)

| Chọn | Việc | Quyền |
|---|---|---|
| 1 | Kiểm tra: bản Windows (cần build ≥ 19041), ảo hoá trong BIOS, WSL đã cài chưa, distro nào chạy WSL mấy, vị trí ổ `ext4.vhdx`, Docker Desktop | thường |
| 2 | Bước A: `wsl --install --no-distribution` (bật 2 tính năng Windows, thường phải khởi động lại). Bước B: `wsl --install -d Ubuntu-24.04` cho đúng tài khoản Windows của bạn; distro đang WSL1 thì chuyển sang WSL2 | A cần Administrator (script hỏi rồi mở lại bằng UAC); B thường |
| 3 | Trong Ubuntu: clone repo vào `~/Squad_3_IOT` (hoặc `git pull`), chạy `bash emu/setup_env.sh --platform wsl2` (tự chọn WSL2, không hỏi menu) | thường (sudo của Ubuntu do `setup_env.sh` hỏi) |
| 4 | Giải thích 2 cách dùng Docker | — |

**Cài ở đâu, theo diện nào**

- **WSL2**: tính năng của Windows. Mỗi distro (ở đây Ubuntu 24.04) là một máy Linux chạy trong máy ảo nhẹ của Windows, ổ đĩa là một file `ext4.vhdx` trong thư mục người dùng (`%LOCALAPPDATA%`; chọn 1 để xem đường dẫn chính xác). File Linux mở từ Explorer qua `\\wsl.localhost\Ubuntu-24.04\home\<user>`.
- **Repo, image, toolchain, QEMU**: đều nằm **trong Ubuntu** (`~/Squad_3_IOT`), không nằm trên ổ C:.
- **Docker, cách nhóm dùng: Docker Engine trong WSL2.** Gói `docker.io` cài **bên trong Ubuntu** (dữ liệu ở `/var/lib/docker` trong `ext4.vhdx`), chạy bằng systemd của WSL2, chỉ dùng trong distro đó, không cài gì trên Windows. Cài bằng chọn 3 → trả lời **y** ở câu "Cài Docker Engine".
- **Docker Desktop** (không bắt buộc): cài trên Windows (`C:\Program Files\Docker`), daemon chạy trong distro riêng `docker-desktop`; muốn dùng trong Ubuntu thì bật WSL integration. Không dùng chung với Docker Engine trong cùng distro.

**Chưa chạy trên Windows thật** (máy cloud không có Windows): mới kiểm tra cú pháp bằng PowerShell 7.4
và chạy menu (chọn 4, chọn sai, chọn 0). Các lệnh `wsl` là lệnh chính thức của Microsoft nhưng cần
người trong nhóm chạy thử lần đầu và báo lại.

## 1. Nội dung thư mục

```
emu/
├── README.md              # file này
├── setup_env.sh           # cài môi trường cho Linux / WSL2 (mục 0)
├── setup_windows.ps1      # Windows: cài WSL2 + Ubuntu 24.04 rồi gọi setup_env.sh (mục 0)
├── run_malta.cmd          # Windows: OpenWrt 25.12.6 malta-le tự tải (image KHÔNG có trên git)
├── cic_images/            # image máy ảo CHÍNH XÁC của CIC (có trên git, ~39 MB)
    ├── LICENSE            # Apache-2.0, giấy phép của repo gốc
    ├── ARM/image.zip      # image/zImage + image/root.ext4
    ├── MIPS/image.zip     # image/vmlinux + image/root.ext4
    ├── MIPSEL/image.zip   # image/vmlinux + image/root.ext4
    └── x86/image.zip      # image/vmlinux + image/root.ext4
# Sinh ra khi chạy setup_env.sh (không lên git):
├── vm/<ARCH>/image/       # image đã giải nén; root.ext4 để chỉ đọc
├── run/<ARCH>/            # bản sao root.ext4 + network.pcap mỗi lần chạy máy ảo
├── toolchains/            # toolchain OpenWrt cho MIPS/MIPSEL
├── env.sh                 # biến CC_*, RUN_* (source emu/env.sh)
├── setup_env.log          # log chi tiết lần cài gần nhất
└── setup_summary.md       # hướng dẫn riêng cho máy đó: thư mục, lệnh chạy lại, khởi động máy ảo
```

Nguồn: `sandbox-worker/<ARCH>/image.zip` trong
[UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox),
commit `0ce8796` (2026-03-23), giấy phép Apache-2.0. Không sửa file zip; giải nén
ra thư mục làm việc rồi chạy trên **bản sao** `root.ext4` (máy ảo ghi vào đĩa).

SHA-256:

```
1775e3285b3975dd6fe12ab17047fb2270b65a0876037028e3975917d66d7095  ARM/image.zip
0aa4928e2c35dcf986443cfe58bd48525f0a68fde8d2366ebdf7d6eaaa6733a6  MIPS/image.zip
56de03fbea56754bb692746a4b584afd52dec2731f061d88cfa30bafa4f9674b  MIPSEL/image.zip
cea13867521ba8dd2ab916c1c9434f7d25a9ac33fac8a687dd15eaddbffa0055  x86/image.zip
```

## 2. Phát hiện: môi trường CIC dùng để tạo dataset

### 2.1 Image máy ảo **[đọc từ file]**

Đọc `/etc/openwrt_release` và `/lib/modules` trong từng `root.ext4`:

| Kiến trúc | OpenWrt | Target / gói | Kernel | Kernel file | rootfs |
|---|---|---|---|---|---|
| ARM | **18.06.1** r7258-5eb055306f | armvirt/32, `arm_cortex-a15_neon-vfpv4` | 4.14.63 | zImage 1,8 MB | 256 MB |
| MIPS | SNAPSHOT r30207-2b0b353104 | malta/be, `mips_24kc` | 6.6.94 | vmlinux 11 MB | 104 MB |
| MIPSEL | SNAPSHOT r30200-7aecbefb52 | malta/le, `mipsel_24kc` | 6.6.94 | vmlinux 11 MB | 104 MB |
| x86 | SNAPSHOT r30238-165ca3f375 | x86/generic, `i386_pentium4` | 6.12.34 | vmlinux 5,9 MB | 104 MB |

- Cả 4 image **cài sẵn `/usr/bin/strace`, `/usr/bin/sar`, `/usr/bin/curl`**, không cần `opkg install`.
- ARM khác hẳn 3 kiến trúc còn lại (OpenWrt 18.06, kernel 4.14). Khi so số liệu chéo kiến trúc, đây là một nguyên nhân có thể khiến ARM lệch (baseline: LightGBM test trên ARM chỉ đạt F1 0,28).

### 2.2 Lệnh QEMU **[đọc từ file]** (`sandbox-worker/service/analysis.py`, `ARCH_CONFIGS`)

| Kiến trúc | Lệnh (rút gọn phần mạng) | Card mạng trong máy ảo | Chờ boot |
|---|---|---|---|
| ARM | `qemu-system-arm -M virt-2.9 -kernel zImage -no-reboot -nographic -device virtio-net-pci -device virtio-net-pci,netdev=net1 -drive file=root.ext4,if=virtio,format=raw -append "root=/dev/vda"` | `eth1` (có 2 card, card thứ 2 nối tap) | 100 s |
| MIPS | `qemu-system-mips -M malta -kernel vmlinux -hda root.ext4 -append "root=/dev/sda" -nographic -no-reboot -device pcnet,netdev=net0` | `br-lan` | 30 s |
| MIPSEL | `qemu-system-mipsel -m 512 -kernel vmlinux -hda root.ext4 -append "root=/dev/sda" -nographic -no-reboot -device pcnet,netdev=net0` | `br-lan` | 30 s |
| x86 | `qemu-system-i386 -m 512 -kernel vmlinux -hda root.ext4 -append "root=/dev/sda" -nographic -no-reboot -device pcnet,netdev=net0` | `br-lan` | 20 s |

Phần mạng của mọi kiến trúc: `-netdev tap,id=net0,ifname=tap0,script=no,downscript=no`.
ARM và MIPS không ghi `-m` nên dùng RAM mặc định của QEMU là 128 MB (`free` trong máy ảo báo 120 MB và 115 MB) **[đã chạy thử]**.
Worker CIC build từ `ubuntu:22.04` (QEMU 6.2); Ubuntu 24.04 có QEMU 8.2.2 và vẫn có
máy `virt-2.9` và `malta` **[đã chạy thử `-M help`]**.

### 2.3 Quy trình thu dữ liệu **[đọc từ file]** (`analysis.py`, `run.sh`, `.env.example`)

1. **Mạng phía máy chủ** (`run.sh`): `tunctl -t tap0`, tạo bridge `br0` gồm `tap0` và card thật của container. Nếu `ALLOW_VM_INTERNET=false` thì `iptables` chỉ cho `tap0` nói chuyện với worker. Mặc định là `true` (máy ảo **có Internet**).
2. **Pha 1**: boot, chờ dòng `Please press Enter to activate this console.`, rồi trong máy ảo:
   ```sh
   ip addr add <ip_worker+1>/24 brd + dev <card>      # br-lan, ARM là eth1
   route add default gw <x.x.x.1> dev <card>
   echo "nameserver 8.8.8.8" > /etc/resolv.conf
   cd /                                               # trừ ARM
   cp /usr/bin/curl /tmp/c                            # dự phòng nếu mã độc xoá curl
   curl ... -o exec && chmod +x ./exec                # tải mẫu từ worker
   sar -o sar.out 1 >/dev/null 2>&1 & echo $! > sar_pid
   strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec & echo $! > strace_pid
   ```
   Cùng lúc trên máy chủ: `tshark -i tap0 -w network.pcap`.
3. Chạy **`ANALYSIS_DURATION=30` giây**, rồi `kill -9` strace và sar, chờ **`POST_ANALYSIS_WAIT=30` giây** để ghi hết xuống đĩa, tắt máy ảo. (Đây là giá trị mặc định trong repo; chưa chắc lúc tạo dataset dùng đúng số này.)
4. **Pha 2**: boot lại, cấu hình mạng như trên, chờ thêm 10 s (trừ ARM), `curl` gửi `strace.log` và `sar.out` lên worker.
5. Đầu ra mỗi mẫu: `strace.log`, `sar.out`, `network.pcap`, `qemu.log`.
6. **Không có trong repo CIC**: code biến các file log này thành `sar/pcap/strace.parquet` (cửa sổ 20 syscall, cột `Call_*`, 40 đặc trưng pcap). Nhóm phải tự viết nếu muốn thu dữ liệu mới.

### 2.4 So với máy ảo nhóm đang chạy (`run_malta.cmd`)

| | CIC (MIPSEL) | `run_malta.cmd` |
|---|---|---|
| OpenWrt | SNAPSHOT r30200, kernel 6.6.94 | 25.12.6 |
| RAM | 512 MB | 64 MB |
| CPU | MIPS 24Kc, **không có FPU** | như CIC (cùng `-M malta`) |
| strace / sar | có sẵn | phải tự cài |
| Mạng | `tap0` + bridge, có Internet mặc định | `-netdev user,restrict=on` (chặn Internet), SSH 2222, cổng 9000 |
| Bắt gói | `tshark -i tap0` trên máy chủ | chưa có |

→ Đổi sang image CIC và `-m 512` là đủ để khớp phần máy ảo. Mạng: `setup_env.sh` dựng giống CIC (`tap0` + NAT, ra được Internet), xem mục 2.7.

### 2.5 Kết quả boot thử image CIC **[đã chạy thử]**

Chạy trên Ubuntu 24.04, QEMU 8.2.2, đúng lệnh mục 2.2 nhưng đổi mạng `tap0` thành
`-netdev user,id=n0,restrict=on -object filter-dump,id=d0,netdev=n0,file=network.pcap`
(chặn Internet, QEMU tự ghi pcap). Trong máy ảo chạy đúng lệnh `strace`/`sar` của CIC
trên một lệnh lành tính (`ls`, `wget` tới máy chủ, `sleep`) khoảng 8 giây.

| | ARM | MIPS | MIPSEL | x86 |
|---|---|---|---|---|
| Boot tới dấu nhắc console | 7 s | 10 s | 10 s | 15 s |
| CPU trong máy ảo | ARMv7 rev 0 (v7l) | MIPS 24Kc | MIPS 24Kc | QEMU Virtual CPU 2.5+, có FPU |
| RAM thấy được | 120 MB | 115 MB | 477 MB | 491 MB |
| `strace -f -tt -T -y -yy` ghi `/strace.log` | OK (246 dòng) | OK (452) | OK (457) | OK (478) |
| `sar -o sar.out 1` | OK | OK | OK | OK |
| pcap qua `filter-dump` | OK | OK | OK (có TCP khi đặt IP) | OK (có TCP) |
| Lấy `strace.log` ra sau `poweroff` bằng `debugfs dump` | OK | OK | OK | OK |
| File C tĩnh build bằng gcc Ubuntu (glibc) | **chạy được** | **`Illegal instruction`** | **`Illegal instruction`** | **chạy được** |

Bốn điều cần biết khi viết script:

1. **MIPS/MIPSEL: gcc của Ubuntu không dùng được cho file chạy trên image CIC.** CPU là 24Kc, không có FPU, còn glibc của Ubuntu bản MIPS là hard-float (thêm `-msoft-float` thì ld báo lệch ABI với `crt1.o`). Cùng file đó chạy được bằng `qemu-mipsel-static -cpu 24Kf` nhưng chết với `-cpu 24Kc`. → **Đã giải quyết bằng toolchain của OpenWrt** (mục 2.6). ARM (hard-float `vfpv4`) và x86 dùng gcc Ubuntu được.
2. **`root.ext4` của MIPS, MIPSEL, x86 có cờ `needs_recovery`** (đóng máy chưa sạch). Nếu ghi file vào đĩa bằng `debugfs` mà chưa chạy `e2fsck -fy` trên bản sao, kernel phát lại journal khi boot và **xoá mất file vừa ghi** (đã gặp với x86). Luôn chạy `e2fsck -fy root.ext4` trên bản sao trước.
3. **Phải chờ mạng lên rồi mới đặt IP**, đúng như CIC chờ dòng `entered forwarding state`: MIPSEL tạo `br-lan` ở giây thứ ~29, x86 bật link ở giây ~27. Đặt IP sớm hơn sẽ báo `can't find device 'br-lan'`. Với `-netdev user`, x86 tự nhận `10.0.2.15` qua DHCP; MIPS/MIPSEL phải đặt tay `ip addr add 10.0.2.15/24 brd + dev br-lan` và `route add default gw 10.0.2.2`.
4. `filter-dump` ghi được pcap mà không cần `tap0`/`tshark`, nên là cách bắt gói dùng chung được cho Windows **[mới thử trên Linux]**.

### 2.6 Toolchain cho MIPS/MIPSEL: OpenWrt 24.10.8 **[đã chạy thử]**

Dùng toolchain chính thức của OpenWrt cho đúng target `malta` (gcc 13.3.0 + musl,
soft-float, `-march=24kc` mặc định). Chọn dòng 24.10 vì cùng kernel 6.6 với image CIC.
Không đưa vào git (38–44 MB mỗi file), tải trực tiếp:

| Target | File (thư mục `https://downloads.openwrt.org/releases/24.10.8/targets/malta/<le\|be>/`) | SHA-256 |
|---|---|---|
| MIPSEL | `openwrt-toolchain-24.10.8-malta-le_gcc-13.3.0_musl.Linux-x86_64.tar.zst` (37,8 MB) | `a78ef1e62ef38a504ba6566cc93acb33aacfc63813a947f1ee2d0a74ffc5f2a9` |
| MIPS | `openwrt-toolchain-24.10.8-malta-be_gcc-13.3.0_musl.Linux-x86_64.tar.zst` (44,4 MB) | `6c61707645a0c1a49a6e4e3263d1c169273286c6b6d931e2dd11eef739bb1b2a` |

```bash
tar --zstd -xf openwrt-toolchain-24.10.8-malta-le_gcc-13.3.0_musl.Linux-x86_64.tar.zst
export STAGING_DIR=$PWD/openwrt-toolchain-24.10.8-malta-le_gcc-13.3.0_musl.Linux-x86_64/toolchain-mipsel_24kc_gcc-13.3.0_musl
$STAGING_DIR/bin/mipsel-openwrt-linux-musl-gcc -static -O2 det.c -o det_mipsel -lm
qemu-mipsel-static -cpu 24Kc ./det_mipsel        # thử nhanh, PHẢI có -cpu 24Kc
```

Kết quả với một chương trình thử tính softmax 7 lớp bằng `exp()` (giống bước cuối của LightGBM):

| Đích | Trình biên dịch | Tĩnh | Động | Trong image CIC | Kết quả softmax |
|---|---|---|---|---|---|
| MIPSEL | OpenWrt 24.10.8 musl | 244 KB | 8,8 KB | tĩnh và động đều chạy | khớp từng bit với x86 |
| MIPS | OpenWrt 24.10.8 musl | 245 KB | 8,8 KB | tĩnh và động đều chạy | khớp từng bit với x86 |
| ARM | gcc 13.2 Ubuntu (`arm-linux-gnueabihf`) | ~420 KB | — | chạy (chương trình hello) | khớp (qemu-user `-cpu cortex-a15`) |
| x86 | gcc 13.2 Ubuntu (`i686-linux-gnu`) | ~710 KB | — | chạy | khớp (qemu-user) |

- Bản động nhỏ vì dùng musl có sẵn trong image (`/lib/ld-musl-*`). Bản tĩnh an toàn hơn khi đổi sang thiết bị khác.
- Kết quả số thực giống hệt giữa 4 kiến trúc trên phép thử này. Khi xuất mô hình thật vẫn phải so C với Python trên toàn bộ `X_test` (xem `tree_model_to_c.md` Q8).
- Toolchain OpenWrt cũng có cho ARM (`armsr`) và x86, nhưng image ARM của CIC là OpenWrt 18.06 (musl cũ), nên với ARM giữ bản glibc tĩnh của Ubuntu.

### 2.7 Mạng giống CIC: `tap0` + NAT **[đã chạy thử]**

CIC nối `tap0` vào mạng của container Docker (container ra Internet qua NAT của Docker), máy ảo có IP trong
`192.168.40.0/24`, gateway `.1`, DNS `8.8.8.8`. Trên máy nhóm, `setup_summary.md` (sinh bởi `setup_env.sh`)
dựng tương đương mà không cần bridge card mạng thật: `tap0` có IP `192.168.40.1`, bật `net.ipv4.ip_forward`,
`iptables -t nat ... MASQUERADE` cho `192.168.40.0/24`, và 2 luật `FORWARD` (cần khi máy có Docker, vì Docker
đặt `FORWARD` mặc định là DROP). Bắt gói bằng `tshark -i tap0` như CIC.

Chạy thử trên máy cloud: máy ảo MIPSEL hỏi DNS `8.8.8.8`, gói rời máy chủ qua `eth0` với IP của máy chủ (đã
NAT) và có phản hồi quay về; bộ đếm các luật NAT/FORWARD đều tăng. Máy cloud không ra Internet trực tiếp nên
chưa thử tải trang web thật. QEMU chạy bằng user thường được nếu user mở được `/dev/net/tun` (Ubuntu mặc định
`crw-rw-rw-`); không thì chạy QEMU bằng `sudo`.

So `tshark -i tap0` với `filter-dump` trên cùng máy ảo (25 gói): cùng số gói, cùng nội dung; khác ở 3 gói từ
máy chủ vào máy ảo ngắn hơn 60 byte (`filter-dump` đệm lên 60 byte), thời gian lệch cố định ~0,24 s, định dạng
pcap thay vì pcapng. Vì vậy `filter-dump` chỉ là cách dự phòng.

## 3. Rà soát 6 câu hỏi theo môi trường

Q1–Q6 là **các câu hỏi nghiên cứu** trong `iot_emulation.md`; Q1, Q3, Q4 là các
*cách* để chọn, Q2 là công cụ, Q5–Q6 là kiến thức nền. Môi trường: **Win** = QEMU
cho Windows chạy thẳng; **WSL2** = Ubuntu 24.04 trong WSL2; **Docker** = container
(Docker Desktop trên WSL2, hoặc Docker trên Linux); **Linux** = máy Linux thật.

### Q1. QEMU user mode hay full-system

| | Win | WSL2 / Linux | Docker |
|---|---|---|---|
| User mode (`qemu-mipsel-static ./file`) | **Không có**: user mode của QEMU chỉ chạy trên máy chủ Linux | **Được** cả 4 kiến trúc **[đã chạy thử]** | Linux: được qua binfmt; image `tonistiigi/binfmt` không có MIPS 32-bit (xem Q1 gốc) |
| Full-system (`qemu-system-*`) | **Được**: nhóm đã chạy `qemu-system-mipsel` | Được: `apt install qemu-system-arm qemu-system-mips qemu-system-x86`, boot cả 4 image CIC **[đã chạy thử, mục 2.5]** | Được: đúng cách CIC chạy (container `privileged`) |

- User mode chỉ để thử nhanh file C. Nó **không chạy được `strace` thật** (thiếu ptrace). QEMU có `-strace` riêng nhưng định dạng khác strace (không có `-tt -T`, không có `-y`) **[đã chạy thử]**, nên **không dùng để tạo đặc trưng giống dataset**.
- Muốn giống CIC thì bắt buộc **full-system + image CIC**.
- Trong một số container `binfmt_misc` không được mount: khi đó phải gọi `qemu-<arch>-static ./file` thay vì `./file` **[đã gặp khi chạy thử]**.

### Q2. Biên dịch chéo

| | Win | WSL2 / Linux | Docker |
|---|---|---|---|
| Có trình biên dịch chéo | **Không**: MinGW chỉ sinh file `.exe` | ARM, x86: `apt install gcc-arm-linux-gnueabihf gcc-i686-linux-gnu`. MIPS, MIPSEL: toolchain OpenWrt 24.10.8 (mục 2.6) **[đã chạy thử]** | Được, dùng image Ubuntu 24.04 cài như WSL2 |

Kết quả chạy thử (`-static -O2`, chương trình C nhỏ in pid và thứ tự byte):

| Đích | Phiên bản gcc | Kích thước | `file` | Chạy bằng qemu-user |
|---|---|---|---|---|
| ARM | 13.2.0 | 424 KB | ELF 32-bit LSB, ARM EABI5 | OK, little-endian |
| MIPS | 12.2.0 | 678 KB | ELF 32-bit MSB, MIPS32 rel2 | OK, big-endian |
| MIPSEL | 12.2.0 | 678 KB | ELF 32-bit LSB, MIPS32 rel2 | OK, little-endian |
| x86 | 13.2.0 | 711 KB | ELF 32-bit LSB, Intel 80386 | OK, little-endian |

- Trong image CIC **[đã chạy thử, mục 2.5]**: file glibc tĩnh chạy được trên **ARM và x86**, nhưng **MIPS/MIPSEL báo `Illegal instruction`** vì CPU 24Kc không có FPU còn glibc Ubuntu là hard-float. qemu-user mặc định giả lập CPU có FPU nên không phát hiện ra lỗi này; muốn thử đúng thì chạy `qemu-mipsel-static -cpu 24Kc`.
- → Với MIPS/MIPSEL dùng **toolchain OpenWrt 24.10.8** (soft-float, musl): chạy được trong image, file nhỏ hơn (244 KB tĩnh, 8,8 KB động). Chi tiết mục 2.6.

### Q3. Image: OpenWrt, Buildroot hay Debian

**Đã có câu trả lời tốt nhất: dùng `cic_images/`** (chính image CIC). Không cần tải
OpenWrt 25.12 hay tự build Buildroot cho mục tiêu "giống dataset".
OpenWrt bản mới hoặc Buildroot chỉ dùng khi muốn thử "thiết bị đời mới hơn dataset".

| | Win | WSL2 / Linux | Docker |
|---|---|---|---|
| Boot image CIC | Dự kiến được (cùng lệnh, đổi `-netdev tap` thành `-netdev user`) **[chưa kiểm chứng trên Windows]** | **Được cả 4 kiến trúc**, 7–15 s **[đã chạy thử, mục 2.5]** | **Được**: container `ubuntu:24.04 --privileged`, boot MIPSEL với `tap0` **[đã chạy thử trên Docker Linux; chưa thử Docker Desktop]** |
| Đưa file vào máy ảo | `scp -P 2222` qua `hostfwd` | `scp`, hoặc ghi thẳng vào bản sao `root.ext4` trước khi boot: `e2fsck -fy root.ext4` rồi `debugfs -w -R "write det /det" root.ext4` **[đã chạy thử; bỏ `e2fsck` thì mất file, mục 2.5]** | như Linux |
| Lấy log ra | `scp` | `scp`, hoặc tắt máy rồi `debugfs -R "dump /strace.log strace.log" root.ext4` **[đã chạy thử `dump`]** | như Linux |

### Q4. Framework giả lập firmware (Firmadyne, FirmAE, EMUX, Greenhouse): **tại sao không dùng**

1. **Sai mục đích.** Các framework này chạy lại *firmware của hãng* (router, camera) để **tìm lỗ hổng**, chủ yếu ở dịch vụ web. Đồ án cần *tái tạo môi trường của dataset* để chạy thử mô hình phát hiện.
2. **Không khớp dataset.** Dataset sinh ra trên OpenWrt của CIC (mục 2.1). Firmware của hãng có kernel, libc, tiến trình nền khác, nên phân bố syscall và chỉ số sar khác. Mô hình train trên CIC đem sang đó không còn so sánh "cùng phần cứng" được nữa, đi ngược mục tiêu so sánh tương đồng với dataset.
3. **Tỷ lệ chạy được thấp.** Firmadyne 16,28%, FirmAE 79,36% trên 1.124 image, Greenhouse 39,7% trên 7.140 image. Nghĩa là thường phải thử nhiều firmware mới có cái chạy.
4. **Greenhouse chỉ chạy một dịch vụ trong user mode**, nên mắc cùng giới hạn Q1: không có strace thật, không có sar toàn hệ thống.
5. **Cài đặt nặng, khó trên máy nhóm.** Firmadyne/FirmAE cần Ubuntu 20.04 + PostgreSQL, dễ trục trặc trong WSL2. EMUX chạy bằng Docker nhưng target là router cố tình có lỗi (Damn Vulnerable ARM/MIPS Router), không cài sẵn strace/sar.
6. **Không cần.** Image CIC đã có, boot bằng QEMU thường (Q3) là đủ.

→ Chỉ trích Q4 làm bối cảnh trong báo cáo. Nếu sau này muốn demo "chạy trên firmware hãng thật" thì EMUX là lựa chọn dễ nhất, coi là phần mở rộng.

### Q5. Cách CIC thu strace / sar / pcap

Đã trả lời đầy đủ ở mục 2.3 (thay cho phần "Còn thiếu" của Q5 gốc: đã biết phiên bản OpenWrt, thời gian chạy mặc định 30 s, lệnh QEMU chính xác).

| | Win | WSL2 / Linux | Docker |
|---|---|---|---|
| `tap0` + bridge như CIC | Khó: cần driver TAP-Windows và quyền admin | Được: `/dev/net/tun` có sẵn, `ip tuntap add dev tap0 mode tap` **[đã chạy thử]** | Được với container `--privileged`: tạo `tap0`, máy ảo ping được máy chủ, `tshark -i tap0` bắt được ARP/ICMP **[đã chạy thử]** |
| Bắt gói | `tshark` không thấy được mạng `-netdev user`. Thay bằng QEMU tự ghi: `-object filter-dump,id=d0,netdev=n0,file=network.pcap` **[chạy được trên Linux; chưa thử trên Windows]** | `tshark -i tap0 -w network.pcap` (tshark 4.2.2) **[đã cài và mở được tap thử]**, hoặc `filter-dump` **[đã chạy thử, có TCP]** | `tshark` trong container |
| strace, sar trong máy ảo | Có sẵn trong image CIC | Chạy đúng lệnh CIC cả 4 kiến trúc **[đã chạy thử]** | như WSL2 / Linux |
| Ra Internet như CIC | `-netdev user` (NAT có sẵn của QEMU) | `tap0` + NAT `iptables MASQUERADE` **[đã chạy thử, mục 2.7]**, hoặc `-netdev user` | Mặc định của CIC (`ALLOW_VM_INTERNET=true`) |

Lưu ý cài gói trong container: `apt-get install --no-install-recommends qemu-system-mips` (như Dockerfile của CIC) trên Ubuntu 24.04 **thiếu ROM**, QEMU báo `failed to find romfile "vgabios-cirrus.bin"` rồi `"efi-pcnet.rom"`. Cài bình thường (có gói khuyến nghị) thì chạy **[đã gặp và sửa khi chạy thử]**.

### Q6. Số đo thời gian trên QEMU

Như nhau ở mọi môi trường: QEMU TCG giả lập CPU khác loại nên **không có tăng tốc
phần cứng** (KVM/WHPX chỉ giúp x86 trên x86). Thời gian đo chỉ để so **tương đối**
(cùng máy chủ, cùng image: Python so với C, hoặc giữa các phiên bản C), ghi kèm CPU
máy chủ và phiên bản QEMU. Thời gian thật cần thiết bị thật (Raspberry Pi cho ARM,
router OpenWrt MIPS cho MIPS/MIPSEL).

## 4. Tóm tắt: nên dùng môi trường nào

| Việc | Khuyến nghị |
|---|---|
| Biên dịch chéo chương trình chạy trong máy ảo | **WSL2** (hoặc Linux) |
| Thử nhanh file C trên 4 kiến trúc | **WSL2**, `qemu-<arch>-static` |
| Chạy máy ảo giống CIC, thu strace/sar/pcap | **WSL2 / Linux** (tap + tshark giống hệt CIC). Windows được nhưng phải dùng `filter-dump` thay tshark |
| Chạy nguyên sandbox CIC (`docker compose`) | **Linux** (hoặc Docker trên WSL2). Chạy mẫu mã độc thật thì đặt `ALLOW_VM_INTERNET=false` |
| Demo cho người xem | Windows QEMU hoặc WSL2 đều được |

## 5. Việc còn thiếu (đầu vào cho script cài môi trường)

| # | Việc | Trạng thái |
|---|---|---|
| 1 | Boot thử 4 image CIC bằng lệnh mục 2.2 (đổi mạng sang `-netdev user,restrict=on`), ghi thời gian boot | **Xong trên Linux** (mục 2.5); chưa thử trên Windows |
| 2 | Kiểm tra `filter-dump` ghi được pcap trên Windows và Linux | **Xong trên Linux**; chưa thử trên Windows |
| 3 | Chạy `strace`/`sar` đúng lệnh CIC bên trong image, lấy log ra | **Xong** (mục 2.5) |
| 4 | Chạy file C biên dịch chéo bên trong image | **Xong**: ARM, x86 chạy được; MIPS/MIPSEL cần toolchain soft-float |
| 4b | Dựng toolchain soft-float cho MIPS/MIPSEL và thử lại trong image | **Xong**: OpenWrt 24.10.8 (mục 2.6) |
| 4c | Chạy trong Docker như CIC (`--privileged`, `tap0`, `tshark`) | **Xong trên Docker Linux**; chưa thử Docker Desktop trên Windows |
| 5 | Script cài môi trường | **Xong**: `setup_env.sh` (Linux/WSL2, đã chạy thử trên Linux), `setup_windows.ps1` (chưa chạy trên Windows thật). Mục 0 |
| 6 | Lệnh chạy 4 máy ảo | Có trong `emu/setup_summary.md` sinh sau khi cài (lệnh đầy đủ theo đường dẫn của máy đó). Chưa có script tự động thu dữ liệu 2 pha |
| 7 | Trích đặc trưng từ `strace.log`/`sar.out`/`network.pcap` cho giống parquet | Chưa: CIC không công bố code |

## 6. An toàn

- `docs/req.png` không yêu cầu chặn mạng, và đồ án không chạy mẫu mã độc thật, nên máy ảo được cho ra Internet giống CIC.
- **Nếu có ai chạy mẫu mã độc thật**: bỏ bước NAT (cách A) hoặc thêm `restrict=on` (cách B), không nối máy ảo ra mạng thật. Sandbox CIC thì đặt `ALLOW_VM_INTERNET=false`.
