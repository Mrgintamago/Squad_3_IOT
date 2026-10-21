# emu/sandbox/ — Pipeline 4 thiết bị IoT giả lập + 1 máy biên (làm giống sandbox CIC)

Trạng thái: **mới có khung thư mục**, chưa có code. File này nói mỗi thứ nằm ở đâu, làm gì, và những điều **không
được đổi** để số đo giống dataset CIC-YNU-IoTMal 2026. Lý do và số liệu đối chiếu:
`docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`.

Hướng cũ (thiết bị biên OpenWrt nhận đặc trưng phát lại qua TCP) vẫn ở `emu/README.md`, `emu/run_vm.sh`, không đổi.

## 1. Tổng quan

```
Laptop (Windows hoặc Linux)
│  emu/sandbox/host/lab.ps1 | lab.sh   ← mọi lệnh điều khiển, qua SSH trên mạng Host-only
│
└── VMware Ubuntu (card Host-only, IP cố định, không ra Internet)
    ├── netns arm    : tap0 + br0 (192.168.60.2) ── QEMU ARM    (192.168.60.3)
    ├── netns mips   : tap0 + br0 (192.168.61.2) ── QEMU MIPS   (192.168.61.3)
    ├── netns mipsel : tap0 + br0 (192.168.62.2) ── QEMU MIPSEL (192.168.62.3)
    ├── netns x86    : tap0 + br0 (192.168.63.2) ── QEMU x86    (192.168.63.3)
    │     mỗi netns: server.py + analysis.py (worker CIC) + tshark -i tap0
    ├── lệnh `sandbox`: hàng đợi mẫu, bảng trạng thái, menu
    └── máy biên: pcap theo thời gian thực, strace/sar sau pha 2 → đặc trưng → mô hình
```

Mỗi netns (network namespace) là một mạng riêng trong Ubuntu, thay cho một container worker của CIC. Không phải
máy ảo, không tốn RAM. Cần vì code CIC luôn dùng tên `tap0`, và để mỗi pcap chỉ chứa gói của 1 máy IoT.

## 2. Thư mục

| Thư mục | Chạy ở | Chứa gì | Thay cho gì bên CIC |
|---|---|---|---|
| `host/` | Laptop | `lab.ps1` (Windows), `lab.sh` (Linux), `lab.conf.example`; lệnh `lab doctor` kiểm máy | Không có (CIC chạy trên server) |
| `setup/` | Ubuntu | Cài gói apt, venv Python, IP cố định Host-only, tự mở `tmux` khi đăng nhập; `sandbox doctor` kiểm Ubuntu | `sandbox-worker/Dockerfile`, `requirements.txt` |
| `net/` | Ubuntu | Tạo / xoá 4 netns: `veth` (gateway `.1`), `tap0`, `br0`, luật `iptables` cô lập | `run.sh` + mạng `sandboxnet` của `docker-compose.yml` |
| `worker/` | Ubuntu, trong netns | `analysis.py`, `server.py`, `router/`, `config/` chép từ CIC commit `0ce8796` (Apache-2.0), mọi chỗ sửa ghi trong `worker/CHANGES.md` | `sandbox-worker/` |
| `cli/` | Ubuntu | Lệnh `sandbox`: `queue`, `run`, `status`, `watch`, `console`, `menu`, `doctor` | `sandbox-manager` + MongoDB (không ảnh hưởng số đo) |
| `convert/` | Ubuntu | `sar.out` → JSON (chạy `sadf` **trong máy ảo**); `strace.log`, `sar.json`, `network.pcap` → bảng cửa sổ giống parquet | CIC không công bố |
| `edge/` | Ubuntu | Máy biên: đọc pcap live, nhận strace/sar sau pha 2, chấm điểm theo cửa sổ, kết luận theo hash | Không có |
| `benign/` | Ubuntu (build) | Mã nguồn chương trình lành tính, script build ELF cho 4 chip, server cục bộ (HTTP/MQTT) cho chúng gọi tới | CIC sinh bằng LLM, chưa công bố |

Code Python dùng chung với `src/` (ví dụ danh sách cột, `feature_contract.json`) thì import từ `src/`, không chép.

## 3. Dữ liệu khi chạy: nằm trong Ubuntu, **ngoài repo**

Để file mẫu không bao giờ bị `git add` nhầm, mọi thứ sinh ra khi chạy nằm ở `~/sandbox_var/` của Ubuntu:

```
~/sandbox_var/
├── samples/
│   ├── inbox/            ← BỎ MẪU VÀO ĐÂY (lab push <file> từ laptop, hoặc chép tay trong Ubuntu)
│   ├── queue/<chip>/     tự xếp: tên file = SHA-256, chip nhận bằng lệnh `file` như CIC
│   └── rejected/         không phải ELF của 4 chip, kèm lý do
├── data/<sha256>/        thư mục làm việc của worker (đúng cấu trúc CIC: data/<id>/<id>)
├── runs/<chip>/<sha256>/ strace.log  sar.out  sar.json  network.pcap  qemu.log  run.json
├── features/             bảng cửa sổ (giống parquet) + điểm của máy biên
└── logs/                 nhật ký lệnh `sandbox`: bước nào, lúc nào, lỗi gì
```

- Mẫu chép vào ở dạng nén có mật khẩu; `sandbox queue` giải nén trong Ubuntu. Không giải nén mẫu trên Windows.
- Máy IoT tải mẫu bằng `curl http://<IP worker>:8011/api/v1/sandbox-worker/get-task/<sha256>/file -o exec`
  (như CIC). URL này chỉ có trong netns của chip đó, laptop và Internet không gọi được.
- `lab pull` chỉ chép `features/`, `runs/*/*/` (log) và `logs/` về laptop, **không chép `samples/`, `data/`**.
- Kết quả muốn đưa lên git thì chép vào `outputs/results/sandbox/` trên laptop rồi commit từ laptop.

## 4. Những điều KHÔNG được đổi (để giống CIC)

| # | Giữ nguyên | Vì sao / kiểm bằng gì |
|---|---|---|
| 1 | Image `emu/cic_images/` (không sửa, không thêm gói, giải nén mới cho **mỗi** mẫu) | SHA-256 khớp file CIC |
| 2 | Lệnh QEMU trong `ARCH_CONFIGS`: loại máy, RAM (ARM/MIPS không `-m` = 128 MB), **không `-smp`**, card mạng (ARM 2 card virtio, card thứ 2 nối `tap0`) | sar chỉ có `cpu-load[0]` (all) và `cpu-load[1]` (cpu0) = 1 CPU |
| 3 | **Không thêm thiết bị ảo nào** (card mạng, cổng serial, ổ đĩa) | sar ghi tên card theo đúng thứ tự: ARM `lo, eth1, br-lan, eth0`; MIPS/MIPSEL `lo, eth0, hwsim0, br-lan`; x86 `lo, eth0, br-lan`. Thêm card là thêm cột |
| 4 | Mạng: máy ảo = IP worker + 1, gateway `.1`, DNS `8.8.8.8`, bridge `br0` (không NAT riêng) | `Time_To_Live`, ARP trong pcap |
| 5 | Chuỗi lệnh trong máy ảo và thứ tự: `cd /` (trừ ARM), `cp curl /tmp/c`, `ifconfig`, tải mẫu, `chmod`, tshark, `sar -o sar.out 1`, `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec` | Dùng nguyên `analysis.py` |
| 6 | Kết thúc pha 1: dừng tshark, `kill -9` strace rồi sar, chờ `POST_ANALYSIS_WAIT` = 30 s, ngắt QEMU bằng SIGINT | Dòng cuối `strace.log` có thể bị cụt, dataset cũng có (vài cột `Call_` cụt tên) |
| 7 | Pha 2: boot lại, `curl` gửi log lên `server.py` | Dùng nguyên `analysis.py` |
| 8 | Không chạy `e2fsck` trên image ở chế độ thu dữ liệu | CIC boot thẳng image có cờ `needs_recovery` |
| 9 | Mỗi máy ảo 1 mẫu một lúc | File khoá của worker CIC |

Chỉ được **hiệu chỉnh** (ghi giá trị cuối cùng vào `worker/CHANGES.md`):

| Tham số | Mặc định code CIC | Mục tiêu theo dataset |
|---|---|---|
| `ANALYSIS_DURATION` | 30 s | sar trải dài ~120 s mỗi mẫu (đoán 110–115 s, phải chạy thử để chốt) |
| Số máy ảo chạy cùng lúc | 1 mỗi worker | CIC thường ~3 máy cùng chip; MIPS/MIPSEL thiếu ~22 dòng sar trong 120 s, ARM/x86 không thiếu |
| vCPU, RAM của VMware | — | Đủ để khớp các mốc trên |
| Internet | CIC mặc định có | **Nhóm: không** (yêu cầu lab). Đây là khác biệt đã biết, ghi vào báo cáo |

## 5. Đầu ra phải khớp dataset (để `src/` dùng lại được)

| Nguồn | Dataset có | Bộ chuyển trong `convert/` phải ra |
|---|---|---|
| strace | Mỗi dòng = cửa sổ trượt 20 syscall, bước 1 (19 dòng đầu tổng 1→19). số cột `Call_*`: ARM 131, MIPS 127, MIPSEL 129, x86 132; tên syscall khác nhau theo chip (hợp cả 4 chip: 181 cột) | Cùng cách chia, cùng tên cột; syscall không có trong danh sách của chip thì ghi riêng để xem |
| sar | 1 dòng/giây, tên cột kiểu `sadf -j` làm phẳng (`cpu-load[0].usr`, `network.net-dev[1].rxpck`...). ARM 463 cột, MIPS/MIPSEL 394, x86 411. Gồm cpu-load, interrupts, network, serial, disk, filesystems, memory, paging, io, queue, kernel, hugepages, power-management, swap-pages | `sadf` **trong máy ảo** (ARM sysstat 11.6.0, 3 chip kia 12.7.5), cần chọn đủ nhóm (thử `sadf -j sar.out -- -A`), so tập cột với dataset từng chip |
| pcap | Cửa sổ 10 gói (cửa sổ cuối thiếu vẫn giữ), 39 đặc trưng kiểu CICIoT2023, cùng 42 cột ở cả 4 chip | Từng công thức phải đối chiếu với số trong dataset, không chép code CICIoT2023 |
| Nhãn | `Hash`, `MalwareFamily`, `Arch` | `Hash` = SHA-256 file mẫu; họ lấy từ `outputs/results/hash_list.csv`; lành tính ghi `Benign` |

Kiểm tự động sau mỗi lần chạy (lệnh `sandbox check <sha256>`): đủ 4 file log, sar trải ~120 s, tên card mạng
đúng thứ tự ở bảng mục 4, tập cột strace/sar nằm trong tập cột dataset của chip đó, pcap có gói.

## 6. Kiểm máy và tự sửa (`lab doctor`, `sandbox doctor`)

Mỗi mục không đạt: in lý do, rồi **hỏi có muốn sửa không** (y/N), in đúng lệnh sẽ chạy trước khi chạy, ghi vào
`logs/`. Mục nào script không tự sửa được thì in cách sửa tay.

| Mục | Tự sửa? | Cách |
|---|---|---|
| CPU, RAM, ổ trống ít | Một phần | Đề nghị giảm số máy IoT chạy cùng lúc (ghi vào `lab.conf`) |
| Chưa bật VT-x/AMD-V | Không | Hướng dẫn bật trong BIOS |
| Windows bật Hyper-V/VBS (VMware chạy chậm hơn) | Có, cần quyền admin + khởi động lại | Báo trước: tắt Hyper-V làm WSL2 và Docker Desktop ngừng chạy |
| Không có `vmrun` | Không cài hộ được | Chuyển chế độ: VMware Player → chỉ SSH (bật máy tay); VirtualBox → `VBoxManage`; không có gì → link tải VMware Workstation Pro (miễn phí) |
| Thiếu card Host-only | Thử tự động (`vnetlib` trên Windows, `vmware-networks` trên Linux) | Không được thì chỉ cách làm trong Virtual Network Editor |
| Thiếu `ssh`/`scp` trên Windows | Có, cần admin | Bật OpenSSH Client của Windows |
| Không SSH được vào Ubuntu | Một phần | Thử `lab start`, kiểm IP Host-only |
| Ubuntu thiếu gói, venv, `/dev/net/tun`, image sai SHA-256, netns chưa có, luật cô lập chưa bật | Có (`sudo`) | Cài / tạo lại; luật cô lập chưa bật thì **không cho chạy mẫu** |

## 7. Điều khiển và theo dõi

- Laptop: `lab start | stop | status | watch | run | console <chip> | push <file> | pull | menu | doctor`.
- Trong Ubuntu: `sandbox <lệnh>` giống hệt; gõ `sandbox` không kèm gì thì hiện menu.
- Mở thẳng cửa sổ VMware: Ubuntu tự đăng nhập vào `tmux`, 1 ô bảng trạng thái + 4 ô console 4 máy IoT.
- Bảng trạng thái: chip, trạng thái (rảnh / khởi động / pha 1 đang chạy x/y s / pha 2 lấy log / chuyển đổi / lỗi),
  mẫu đang chạy, số gói pcap, cỡ `strace.log`, số dòng sar, số mẫu đang chờ mỗi chip. Dùng `rich`, có chế độ chữ thường.

## 8. Thứ tự làm

| # | Việc | Thư mục | Xong khi |
|---|---|---|---|
| 1 | Cài môi trường Ubuntu + `sandbox doctor` | `setup/` | doctor đạt hết |
| 2 | 4 netns cô lập | `net/` | Máy IoT ping được `.1`, không tới được gì khác |
| 3 | Đưa worker CIC vào, chạy 1 chương trình lành tính | `worker/` | Đủ 4 file log |
| 4 | Lệnh `sandbox` + bảng trạng thái | `cli/` | Chạy hàng đợi 4 chip song song |
| 5 | `lab.ps1`, `lab.sh`, `lab doctor` | `host/` | Điều khiển được từ Windows và Linux |
| 6 | Hiệu chỉnh mục 4 | — | Các mốc ở mục 4 khớp |
| 7 | Bộ chuyển log → bảng | `convert/` | Mục 5 khớp |
| 8 | Mẫu lành tính | `benign/` | Phân bố gần dataset (PSI) |
| 9 | Máy biên | `edge/` | Chấm theo cửa sổ, kết luận theo hash |

Chạy mẫu mã độc thật chỉ khi lab/GVHD cho phép và luật cô lập ở bước 2 đã bật.

## 9. Còn thiếu / chưa rõ

- Mẫu lành tính của CIC (chưa công bố) và một phần mẫu mã độc (hash không có trên MalwareBazaar).
- Code log → parquet của CIC (chưa công bố).
- `ANALYSIS_DURATION` thật lúc ghi dataset; vì sao MIPS/MIPSEL thiếu ~22 dòng sar; vì sao strace ARM chỉ ~50
  syscall mỗi mẫu.
- CIC chạy mã độc (2025) và lành tính (01/2026) ở hai đợt khác nhau, có Internet; nhóm chạy cùng điều kiện, không
  Internet. Hai khác biệt này không tái hiện được.
- `docs/200lab/system-design/spec.md` vẫn mô tả hướng cũ, cần cập nhật theo hướng này.
