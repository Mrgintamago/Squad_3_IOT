# emu/sandbox/ — Pipeline 4 thiết bị IoT giả lập + 1 máy biên (làm giống sandbox CIC)

> **Đọc trước (bản cho cả nhóm, cập nhật 27/10):** [`docs/sandbox/01_architecture.md`](../../docs/sandbox/01_architecture.md)
> (kiến trúc, mạng của máy IoT), [`02_install.md`](../../docs/sandbox/02_install.md) (cài và chạy),
> [`03_data_for_tam.md`](../../docs/sandbox/03_data_for_tam.md) (dữ liệu cho mô hình), [`04`](../../docs/sandbox/04_how_it_works.md)
> (từng script), [`05`](../../docs/sandbox/05_compare_with_cic.md) (so với CIC, cách đo). File này giữ làm tra cứu chi tiết;
> số liệu cấu hình hiện tại ở `01_architecture.md` mục 6.

Gồm: script dựng môi trường (`setup/`, `net/`), lệnh `sandbox` trong Ubuntu (`cli/`), bộ chuyển log → bảng (`convert/`),
dashboard (`dashboard/`) và **1 script cho người dùng**: `lab.ps1` (Windows) / `lab.sh` (Linux). File này nói
mỗi thứ nằm ở đâu, làm gì, và những điều **không được đổi** để số đo giống dataset CIC-YNU-IoTMal 2026. Lý do và số
liệu đối chiếu: `docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md`. Cách dựng từ đầu: mục 10.

Hướng cũ (thiết bị biên OpenWrt nhận đặc trưng phát lại qua TCP, dùng cho demo) chuyển vào `emu/edge_openwrt/`, cách chạy không đổi.

## 1. Tổng quan

```
Laptop (Windows hoặc Linux)
│  emu/sandbox/lab.ps1 | lab.sh   ← LỆNH DUY NHẤT, qua SSH trên mạng Host-only (trong Ubuntu: lab.sh chạy tại chỗ)
│
└── VMware Ubuntu (card Host-only, IP cố định, không ra Internet)
    ├── máy arm    : netns sbx-arm    tap0 + br0 (192.168.60.2) ── QEMU ARM    (.3) ── eth0 ⇄ gw0 netns sbxg-arm (.1)
    ├── máy arm-2  : netns sbx-arm-2  tap0 + br0 (192.168.64.2) ── QEMU ARM    (.3) ── eth0 ⇄ gw0 netns sbxg-arm-2 (.1)
    ├── máy arm-3  : ... 192.168.68.x        (SLOTS_<CHIP> máy: ARM 2, chip khác 3)
    ├── máy mips   : netns sbx-mips   192.168.61.x,  mips-2 192.168.65.x, ...
    ├── máy mipsel : netns sbx-mipsel 192.168.62.x,  mipsel-2 192.168.66.x, ...
    ├── máy x86    : netns sbx-x86    192.168.63.x,  x86-2 192.168.67.x, ...
    │     mỗi máy: server.py + analysis.py (worker CIC) + tshark -i tap0
    │     gateway sbxg-<máy>: ngõ cụt; mặc định DROP hết (cô lập); chạy --silent (chuẩn) thì DNS / HTTP + responder giả Internet trả lời
    ├── lệnh `sandbox`: hàng đợi mẫu theo chip, chạy theo đợt từng chip, bảng trạng thái mỗi dòng 1 máy, menu
    ├── forwarder realtime (cli/realtime.py): đọc strace/sar từ RAM máy IoT + pcap, ghi live/events.jsonl (+ luồng NDJSON tới RT_EDGE)
    └── máy biên (trong chính Ubuntu này): nhận luồng NDJSON sống strace + sar + pcap → đặc trưng cộng dồn → mô hình theo tầm (src/realtime/ của Tâm)
```

Mỗi netns (network namespace) là một mạng riêng trong Ubuntu, thay cho một container worker của CIC. Không phải
máy ảo, không tốn RAM. Cần vì code CIC luôn dùng tên `tap0`, và để mỗi pcap chỉ chứa gói của 1 máy IoT.

**Máy (slot):** như CIC nhân bản `sandbox-worker-N` trong `docker-compose.yml`, mỗi chip có `SLOTS_PER_CHIP` máy
(`~/sandbox_var/sandbox.conf`, 1–10). Máy 1 mang tên chip (`arm`, subnet 60–63 như cũ), máy k là `<chip>-k`, subnet
`192.168.<60..63 + 4(k-1)>`. Hàng đợi và kết quả vẫn theo chip. `sandbox run` chạy **theo đợt từng chip** như dataset
(hết chip này mới sang chip khác; trung vị 3 máy cùng chip chạy chồng nhau, ARM 2; số liệu trong
`cic_sandbox_doi_chieu.md`), mỗi lúc tối đa `min(SLOTS_PER_CHIP, MAX_PARALLEL)` máy. Worker máy 1 bật lúc khởi động;
máy 2.. do `sandbox run` bật khi tới đợt của chip đó và tắt khi xong (đỡ RAM).

**Gateway `.1`** nằm trong netns riêng `sbxg-<máy>`, nối với `br0` bằng 1 cặp `veth`. Ubuntu **không có card nào**
trong các subnet này, nên máy IoT không có đường chạm tới Ubuntu. Mạng giả chỉ bật trong netns gateway của đúng máy
đang chạy mẫu và tắt ngay khi lấy xong log: chuẩn (27/10) là **im lặng + responder** (DNS / HTTP + RST / SYN-ACK / ICMP
unreachable cho một phần đích, `net/responder.conf`); INetSim + dnsmasq (trả lời mọi cổng) chỉ để đối chiếu. Chi tiết và
so với CIC: `docs/sandbox/05_compare_with_cic.md`.

**Máy hàng xóm** (D17, 28–29/10): ở CIC các máy IoT chung một mạng lớp 2 nên gói quét của máy cùng đợt lọt vào pcap /
sar máy khác. `net/neighbors.py` chép gói đi ra (đích ngoài 192.168/16) của mỗi máy sang `tap0` các máy cùng chip đang
chạy, xác suất `NB_<CHIP>` đo từ dataset (MIPS 0,322, MIPSEL 0,225). ARM không bật (D18: pcap xấu đi theo E9), x86
không bật (vượt dataset), chạy 1 máy, tắt `sysntpd` trước khi đo (D20, `NTP_OFF="x86"`). DNS AAAA trả NODATA (D18,
`DNS_AAAA=nodata`). Từ 6/12 đây là **mặc định repo** (`net/responder.conf`, `setup/sandbox.conf.example` `SLOTS_ARM="2"`
`SLOTS_X86="1"`), khớp `run.json` đợt 2/11 và 3/11. Máy đã cài: `~/sandbox_var/responder.conf` (nếu có) đè mặc định repo
và `~/sandbox_var/sandbox.conf` không tự đổi, phải chép / sửa tay. Kiến trúc: `docs/sandbox/01_architecture.md` mục 3.4.

## 2. Thư mục

| Thư mục | Chạy ở | Chứa gì | Thay cho gì bên CIC |
|---|---|---|---|
| `lab.sh`, `lab.ps1` (ngay trong `emu/sandbox/`) | Linux (laptop **và** Ubuntu) / Windows | Lệnh duy nhất người dùng gọi: `lab help` liệt kê đủ. Trên laptop gửi lệnh qua SSH; trong Ubuntu (`lab.sh`, hoặc lệnh `lab` sau khi cài) làm tại chỗ. `lab.conf.example`: cấu hình laptop | Không có (CIC chạy trên server) |
| `setup/` | Ubuntu VM | `sandbox_env.sh` (cài + `check`): gói apt, venv, systemd unit, IP cố định Host-only, `tmux` khi đăng nhập; `boottest.py` (bật thử máy IoT, kiểm cô lập từ trong máy IoT, đo RAM); `ram_profile.conf` (bảng RAM, dùng chung với `lab`); `sandbox.conf.example` | `sandbox-worker/Dockerfile`, `requirements.txt` |
| `net/` | Ubuntu VM | `sandbox_net.sh`: tạo / xoá / kiểm netns mỗi máy (`tap0`, `br0`, `eth0`) + netns gateway `.1`, luật `iptables` cô lập, `probe` kiểm thật bằng máy dò, `sim-up`/`sim-down` mạng giả INetSim | `run.sh` + mạng `sandboxnet` của `docker-compose.yml` |
| `worker/` | Ubuntu VM, trong netns | `analysis.py`, `server.py`, `router/`, `config/` chép từ CIC commit `0ce8796` (Apache-2.0), mọi chỗ sửa ghi trong `worker/CHANGES.md` | `sandbox-worker/` |
| `cli/` | Ubuntu VM | `sandbox.py` (phần bên trong của `lab`: `queue`, `run`, `selftest`, `status`, `watch`, `console`, `tmux`, `realtime`, `net`, `menu`, `check`), `realtime.py` (forwarder realtime → JSONL + NDJSON cho máy biên), `ram_read.py` (đọc strace từ RAM máy IoT), `sar_ram.py` + `sarfile.py` (dựng lại sar.out từ RAM, giải mã bằng `sadf` ghim bản), `sandbox_worker.sh` (chạy `server.py` trong netns bằng user thường, `/tmp` riêng) | `sandbox-manager` + MongoDB (không ảnh hưởng số đo) |
| `convert/` | Ubuntu VM | `sandbox convert <sha\|--all>`: `strace.log` (cửa sổ 20, bước 1), `sar.out` (giải mã bằng `sadf` 12.7.9 build trên Ubuntu, `setup/build_sadf.sh`), `network.pcap` (theo `pcap2csv` CICIoT2023, cửa sổ 10 gói) → `features/<tập>/<chip>/*.parquet` giống dataset; luật bỏ lượt hỏng + nhãn; `sar_agent.py` trừ lưu lượng forwarder khỏi cột mạng sar (lượt `--realtime agent`); `compare.py` PSI/KS từng cột so với dataset (mặc định nhóm mã độc); test: `python -m unittest discover -s emu/sandbox/convert/tests` | CIC không công bố |
| `edge/` | Ubuntu VM | Máy biên (chạy trong chính VM Ubuntu này): nhận luồng NDJSON sống cả 3 nguồn (`cli/edge_ndjson.py`, `RT_EDGE`), chấm bằng pipeline của Tâm (`src/realtime/`, nhánh `dev`), kết luận theo lần chạy. Thư mục này để chỗ cho phần chạy máy biên khi gộp code của Tâm | Không có |

Code Python dùng chung với `src/` (ví dụ danh sách cột, `feature_contract.json`) thì import từ `src/`, không chép.

## 3. Dữ liệu khi chạy: nằm trong Ubuntu, **ngoài repo**

Để file mẫu không bao giờ bị `git add` nhầm, mọi thứ sinh ra khi chạy nằm ở `~/sandbox_var/` của Ubuntu:

```
~/sandbox_var/
├── sandbox.conf          cấu hình (IP Host-only, MAX_PARALLEL, ANALYSIS_DURATION, SAMPLE_RUN_APPROVED...)
├── samples/
│   ├── inbox/            ← BỎ MẪU VÀO ĐÂY (lab push <file> từ laptop, hoặc chép tay trong Ubuntu)
│   ├── queue/<chip>/     tự xếp: tên file = SHA-256, chip nhận bằng lệnh `file` như CIC
│   ├── done/<chip>/      mẫu đã chạy xong
│   └── rejected/         không phải ELF của 4 chip, kèm lý do
├── data/<sha256>/        thư mục làm việc của worker (đúng cấu trúc CIC: data/<id>/<id>), xoá sau khi chép log
├── runs/<chip>/<sha256>/ strace.log  sar.out  network.pcap  qemu.log  run.json  (sar.json: việc của convert/)
│                         inetsim/ (chỉ khi chọn mạng giả): service.log, dns.log, main.log, report/ của mạng giả
├── features/             bảng cửa sổ (giống parquet) + điểm của máy biên
├── selftest/<chip>/      busybox lấy từ image, dùng cho `sandbox selftest`
├── live/                 events.jsonl (sự kiện realtime mọi máy); live/<máy>/<sha>/
│                         của lượt đang đọc (chạy mẫu có realtime: chuyển vào runs/<chip>/<sha>/live/ khi xong)
├── logs/                 nhật ký: setup_*, net_*, sandbox_*, worker_<máy>.log, realtime_<máy>.log, boottest/
├── venv/  worker/<máy>/ (.env + liên kết image)  tmp/<máy>/ (/tmp riêng của worker)  run/<máy>.json (trạng thái)
```

- Mẫu chép vào ở dạng nén có mật khẩu; `sandbox queue` giải nén trong Ubuntu. Không giải nén mẫu trên Windows.
- Máy IoT tải mẫu bằng `curl http://<IP worker>:8011/api/v1/sandbox-worker/get-task/<sha256>/file -o exec`
  (như CIC). URL này chỉ có trong netns của máy đó, laptop và Internet không gọi được.
- `run.json` ghi `slot` (máy đã chạy), `concurrent_at_start` (máy nào đang chạy lúc mẫu bắt đầu), `dispatch` (theo
  đợt / song song, `--gap`), `fake_net` (`null` = cô lập; khác `null` = có mạng giả, kèm phiên bản INetSim/dnsmasq,
  dịch vụ, `silent` và `redirect.responder` = thông số responder theo chip). **Mẫu chạy cô lập và chạy mạng giả phải tách tập, không trộn** (pcap khác nhau). Đọc realtime không còn ảnh
  hưởng số đo: lấy từ RAM máy IoT, chuỗi lệnh trong máy giữ nguyên CIC.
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
| 6 | Kết thúc pha 1: dừng tshark, `kill -9` strace rồi sar, ngắt QEMU bằng SIGINT. **Đã đổi có lý do:** trước khi tắt gửi `sync` và chờ dấu `SBX_SYNCED`, `POST_ANALYSIS_WAIT` 30 → 5 s | Tắt khi `sync` chưa xong làm mất đuôi `strace.log` (6/180 lượt); lệnh chạy sau khi đã dừng strace / sar / bắt gói nên không đổi số đo (`worker/CHANGES.md`) |
| 7 | Lấy log: CIC boot lại pha 2 rồi `curl` gửi lên. **Đã đổi có lý do:** đọc `strace.log` / `sar.out` thẳng từ ổ đĩa ảo (`EXFILTRATE=disk`; `EXFILTRATE=boot` = đúng CIC) | Mẫu phá máy IoT thì pha 2 không gửi được; cùng 2 file, lấy sau khi đã dừng đo |
| 8 | Không chạy `e2fsck` trên image ở chế độ thu dữ liệu | CIC boot thẳng image có cờ `needs_recovery` |
| 9 | Mỗi máy ảo 1 mẫu một lúc | File khoá của worker CIC |

Chỉ được **hiệu chỉnh** (ghi giá trị cuối cùng vào `worker/CHANGES.md`):

| Tham số | Mặc định code CIC | Mục tiêu theo dataset |
|---|---|---|
| `ANALYSIS_DURATION` | 30 s | sar trải dài ~120 s mỗi mẫu (đoán 110–115 s, phải chạy thử để chốt) |
| Số máy ảo chạy cùng lúc | 1 mỗi worker, nhân bản nhiều worker | `SLOTS_<CHIP>` / `RUN_GAP_<CHIP>` (ARM 2 máy / 60 s, chip khác 3 / 25 s, ≤ `SLOTS_PER_CHIP`) + chạy theo đợt từng chip: CIC trung vị 3 máy cùng chip chạy chồng (ARM 2), hai lần bắt đầu cách nhau 24–27 s (ARM 60 s); MIPS/MIPSEL thiếu ~22 dòng sar trong 120 s, ARM/x86 không thiếu. **x86 chạy 1 máy** (máy IoT x86 chậm, 3 máy kém 1 máy cả strace / sar / pcap; D17) |
| vCPU, RAM của VMware | — | Đủ để khớp các mốc trên |
| Internet | CIC mặc định có (Internet thật) | **Nhóm: không có Internet thật** (không có phòng lab và người chịu trách nhiệm). Chuẩn Phần I: mạng im lặng + responder giả phần Internet trả lời (tỉ lệ đo từ dataset); cô lập (`ALLOW_VM_INTERNET=false`) và INetSim để đối chiếu. MIPS / MIPSEL thêm máy hàng xóm, DNS AAAA NODATA mọi chip (D17, D18). Đều khác CIC; ghi vào báo cáo, các tập không trộn |

## 5. Đầu ra phải khớp dataset (để `src/` dùng lại được)

| Nguồn | Dataset có | Bộ chuyển trong `convert/` phải ra |
|---|---|---|
| strace | Mỗi dòng = cửa sổ trượt 20 syscall, bước 1 (19 dòng đầu tổng 1→19). số cột `Call_*`: ARM 131, MIPS 127, MIPSEL 129, x86 132; tên syscall khác nhau theo chip (hợp cả 4 chip: 181 cột) | Cùng cách chia, cùng tên cột; syscall không có trong danh sách của chip thì ghi riêng để xem |
| sar | 1 dòng/giây, tên cột kiểu `sadf -j` làm phẳng (`cpu-load[0].usr`, `network.net-dev[1].rxpck`...). ARM 463 cột, MIPS/MIPSEL 394, x86 411. Gồm cpu-load, interrupts, network, serial, disk, filesystems, memory, paging, io, queue, kernel, hugepages, power-management, swap-pages `sadf -j sar.out -- -A` của sysstat **12.7.9 chạy trên Ubuntu** (`setup/build_sadf.sh`; sysstat trong máy IoT ARM 11.6.0 / chip khác 12.7.5 thiếu `memory.shared` và gọi `retrseg` là `retrans`). File ARM nâng định dạng bằng `sadf -c` trước. Tập cột và thứ tự cột trùng dataset cả 4 chip |
| pcap | Cửa sổ 10 gói (cửa sổ cuối thiếu vẫn giữ), 39 đặc trưng kiểu CICIoT2023, cùng 42 cột ở cả 4 chip | Bài báo CIC ghi dùng `pcap2csv` của CICIoT2023 (tr. 9): bắt đầu từ code đó, vẫn đối chiếu từng cột với dataset |
| Nhãn | `Hash`, `MalwareFamily`, `Arch` | `Hash` = SHA-256 file mẫu; họ lấy từ `outputs/results/hash_list.csv`; selftest (busybox) ghi `Benign` |

Kiểm tự động sau mỗi lần chạy (lệnh `sandbox check <sha256>`): đủ 4 file log, sar trải ~120 s, tên card mạng
đúng thứ tự ở bảng mục 4, tập cột strace/sar nằm trong tập cột dataset của chip đó, pcap có gói.

## 6. Kiểm máy và tự sửa (`lab doctor`, `sandbox check`)

Mỗi mục không đạt: in lý do, rồi **hỏi có muốn sửa không** (y/N), in đúng lệnh sẽ chạy trước khi chạy, ghi vào
`logs/`. Mục nào script không tự sửa được thì in cách sửa tay.

| Mục | Tự sửa? | Cách |
|---|---|---|
| CPU, RAM, ổ trống ít | Một phần | Đề nghị giảm số máy IoT chạy cùng lúc (ghi vào `lab.conf`) |
| Chưa bật VT-x/AMD-V | Không | Hướng dẫn bật trong BIOS |
| Windows bật Hyper-V/VBS (VMware chạy chậm hơn) | Chỉ khi đã tự gỡ Windows Hello và chạy `doctor -ConfirmHelloRemoved`; sao lưu trước, quay lại bằng `hyperv-restore` | Chỉ là LƯU Ý, không chặn cài / chạy. Tắt Hyper-V làm WSL2 và Docker Desktop ngừng chạy |
| Không có `vmrun` | Không cài hộ được | Chuyển chế độ: VMware Player → chỉ SSH (bật máy tay); VirtualBox → `VBoxManage`; không có gì → link tải VMware Workstation Pro (miễn phí) |
| Thiếu card Host-only | Thử tự động (`vnetlib` trên Windows, `vmware-networks` trên Linux) | Không được thì chỉ cách làm trong Virtual Network Editor |
| Thiếu `ssh`/`scp` trên Windows | Có, cần admin | Bật OpenSSH Client của Windows |
| Không SSH được vào Ubuntu | Một phần | Thử `lab start`, kiểm IP Host-only |
| Ubuntu thiếu gói, venv, `/dev/net/tun`, image sai SHA-256, netns chưa có, luật cô lập chưa bật | Có (`sudo`) | Cài / tạo lại; luật cô lập chưa bật thì **không cho chạy mẫu** |
| Luật cô lập có nhưng không chặn thật | Có (dựng lại) | `sandbox check` và mỗi lần `sandbox run` gắn 1 máy dò vào `br0` (chỗ của máy IoT) của **từng máy** rồi thử kết nối: phải tới được cổng worker, phải bị chặn tới gateway `.1`, Ubuntu, máy IoT khác (kể cả máy cùng chip), Internet; kèm đối chứng ARP. Kiểm lúc mạng giả tắt (còn sót từ lần trước thì `run` tắt trước). `check --boot-test` thử lại từ **bên trong** máy IoT thật (máy 1 mỗi chip) |
| `inetsim.service` của gói Debian tự chạy trên Ubuntu | Có | `systemctl disable --now inetsim`: INetSim chỉ được chạy trong netns gateway lúc chạy mẫu với mạng giả |
| RAM, vCPU không đủ cho 4 máy | Ghi `MAX_PARALLEL` | In số cụ thể (cần / đang có, ghi rõ số nào đo thật, số nào ước lượng) theo `setup/ram_profile.conf`; `check --boot-test` đo lại và ghi đè |

## 7. Điều khiển và theo dõi

- **Một lệnh mỗi hệ điều hành:** `bash emu/sandbox/lab.sh <lệnh>` (Linux) hoặc
  `powershell -ExecutionPolicy Bypass -File .\emu\sandbox\lab.ps1 <lệnh>` (Windows). Không kèm gì: menu theo nhóm
  (Máy ảo / Mẫu / Theo dõi / Realtime / Cài & kiểm); `lab help`: đủ lệnh.
- `lab.sh` tự biết đang ở đâu: có `/etc/iot-sandbox.conf` trỏ đúng repo (tức đã `lab.sh install` trên máy này) thì
  làm tại chỗ, không thì coi là laptop và gửi qua SSH. Ép: `--here` / `--laptop`. Trong Ubuntu sau khi cài có sẵn lệnh
  `lab` (= `lab.sh`); `sandbox <lệnh>` vẫn dùng được (là phần bên trong).
- **Không cần nhớ cờ:** chọn bằng số. "Chạy mẫu" / "Chạy thử" hỏi lần lượt: chip nào (cả 4 / ARM / MIPS / MIPSEL /
  x86), mạng (im lặng + responder là mặc định / INetSim / cô lập), realtime (không / forwarder có sẵn trong máy IoT / đọc RAM từ ngoài); in
  tóm tắt rồi hỏi "Bắt đầu?". Mục 8 "Chạy hết 1 lượt" (`lab e2e`), 6 màn: chuẩn bị (bật máy ảo, SSH, Ubuntu chưa có
  sandbox thì chép repo bằng git bundle rồi cài, cài rồi thì `sandbox check -q`) → chọn bài chạy (mẫu thật chưa được
  phép thì dừng ở đây, chưa kéo Drive) → gửi mẫu (selftest thì bỏ; mẫu đã có trong Ubuntu thì trả lời y để
  bỏ, hoặc `.\lab.ps1 e2e -NoPush`, chỉ lab.ps1; `-Yes` không tự bỏ) → bật worker → chạy → kéo kết quả về.
  Màn nào hỏng thì hỏi: thử lại / sửa (chỉ hiện chỗ hỏng) / bỏ qua / dừng; cuối lượt có bảng kết quả. Mọi câu y/N do
  người dùng bấm (chỉ tự trả lời khi gõ `-Yes`). Lệnh tắt cho ai quen: `lab e2e`, `lab push`, `lab run`, `lab
  selftest`, `lab watch`, `lab console`, `lab realtime` (không kèm gì là hỏi). lab.sh và lab.ps1 cùng các màn trên.
- **Card NAT tự cắm / rút** (VMware `vmrun connectNamedDevice`, VirtualBox `setlinkstate`): lab cắm card NAT tạm khi cần
  Internet (cài gói, `sandbox check` lúc sửa, kéo Drive) và rút ngay sau, cùng trước khi bật worker / chạy mẫu, nên lúc
  chạy mẫu cả máy Ubuntu không ra Internet. Không phải vào VMware bỏ "Connected" bằng tay. SSH đi card Host-only nên
  không rớt.
- **Màn hình chia đôi.** Mở menu hoặc lệnh có chạy bước thì lab chia 2 bên (Windows: Windows Terminal; Linux: tmux):
  trái = menu / các bước (bàn phím ở bên này), phải = bảng theo dõi `lab_board.py` (Python + `rich`, thiếu thì lab hỏi
  cài), mỗi bước 1 màn riêng: Sảnh (logo, trạng thái) · Chuẩn bị (mục hỏng / lưu ý) · Chọn bài · Gửi mẫu (inbox, hàng
  đợi) · Bật worker · Chạy (máy IoT realtime, thanh tiến độ) · Kết quả; chờ Ubuntu thì có hoạt ảnh. Dữ liệu lấy bằng
  `sandbox status --json` qua SSH, chỉ đọc. Cỡ chữ 2 bên: `FONT_STEPS` / `FONT_BOARD` trong `lab.conf` (cửa sổ mới),
  hoặc Ctrl + lăn chuột (chỉ Windows). Không có Windows Terminal / tmux (lab hỏi cài) thì chạy như cũ, không có bảng.
- Mở thẳng cửa sổ VMware: đăng nhập ở tty1 thì tự mở `tmux` (`sandbox tmux`), 1 ô bảng trạng thái + 4 ô console 4
  máy IoT. Tự đăng nhập tty1 là tuỳ chọn lúc cài (mặc định không bật). Console chỉ xem `qemu.log` khi worker đang
  điều khiển máy IoT; `sandbox console arm` xem máy đang chạy của chip ARM (ô tmux mỗi chip 1 ô), `sandbox console
  arm-2` xem đúng máy đó; rảnh thì hỏi bật 1 máy (image mới) để thao tác tay.
- Bảng trạng thái mỗi dòng 1 máy: máy, worker, mạng (cô lập / giả), trạng thái (rảnh / khởi động / pha 1 đang chạy x/y s / pha 2 lấy log / chuyển đổi / lỗi),
  mẫu đang chạy, số gói pcap, cỡ `strace.log`, cỡ `sar.out` (số dòng sar chỉ biết sau khi `convert/` chạy `sadf`),
  số mẫu đang chờ mỗi chip. Dùng `rich`, có chế độ chữ thường (`--plain`, hoặc tự chuyển khi không có màn hình).

### 7.1 Realtime

**Không cài agent vào máy IoT.** Image CIC là OpenWrt 32-bit; agent trong máy
là thêm tiến trình, CPU, ghi đĩa (lệch `sar`/`strace`), thêm gói vào `network.pcap` và phải mở đường mạng ra ngoài (trái
mục 4). Thay vào đó **forwarder chạy trên Ubuntu** (`cli/realtime.py`), ngoài máy IoT:

| Nguồn | Đọc thế nào | Trễ |
|---|---|---|
| `strace.log` | Từ **RAM máy IoT** (bộ nhớ tiến trình QEMU, `/proc/<pid>/mem` — `cli/ram_read.py`). `strace` ghi vào page cache của kernel máy IoT ngay, nên dòng xuất hiện trong RAM trước khi xuống đĩa. Dòng vắt qua 2 trang 4 KB (~4–5%) bù từ file đĩa | **< 1 s** (ghi xuống đĩa mới 10–40 s). Cần root đọc `/proc/<pid>/mem`: setup cài luật sudoers hẹp; không có thì tự lùi về đọc đĩa |
| `sar.out` | Dựng lại file từ RAM (`cli/sar_ram.py`: ghim trang bằng header bản ghi), giải mã bằng `sadf` 12.7.9 chạy trên Ubuntu (`setup/build_sadf.sh`; file ARM 11.6.0 nâng định dạng `sadf -c` trước). Giá trị trùng khít `sadf` chạy trong máy IoT | **< 1 s** cho mips/mipsel/x86; ARM (bản ghi > 4 KB, có trang nối) phần đuôi chưa ghi đĩa theo trễ đĩa |
| `network.pcap` | tshark của worker ghi ở phía Ubuntu, đọc từng gói (bỏ block ghi dở) | ~1 lượt đọc (2 s) |

Đó là chế độ mặc định `--realtime ram`. Có thêm `--realtime agent` (đo so sánh, **không** dùng cho dữ liệu chuẩn):
máy IoT chạy busybox `tail -F | nc` có sẵn trong image, gửi strace/sar về cổng 8012/8013 của worker; luật netns cho 2
cổng này chỉ bật trong lượt đó, `run.json` ghi `rt_agent`. Đo (mips + x86): trễ strace p50 0,5–0,76 s, p99 1,0–1,35 s
(ram: p50 ~1 s, p99 3–4 s, ~2 % dòng chỉ có lúc cuối); chương trình nặng chậm 7–20 %; sar lệch (tcpsck +2, softnet,
net-dev, pgtbl +50–170 kB). Lượt agent đi vào tập riêng `features/_agent.../`; `convert/sar_agent.py` trừ phần forwarder
khỏi cột mạng sar theo gói thật trong pcap (CPU, ldavg, pgtbl, bộ nhớ không trừ được, ghi trong `run.json`).

**Luồng cho máy biên (pipeline sống của Tâm, `src/realtime/`)**: mỗi lượt có realtime ghi thêm
`live/<máy>/<sha>/edge.ndjson` theo định dạng NDJSON v1 (`cli/edge_ndjson.py`, mục 9 tài liệu kiến trúc của Tâm) và
gửi sống tới `RT_EDGE` (TCP `host:port` hoặc `unix:/đường/dẫn`) nếu đặt trong `sandbox.conf`. Sự kiện: `run_start`
(`t_exec_host` = giờ Ubuntu lúc worker gửi lệnh `strace ./exec`, mốc 0 của thời gian phát hiện), `strace` (dòng
nguyên văn), `sar` (1 bản ghi đã giải mã bằng sadf 12.7.9, tên cột như dataset), `pcap_window` (39 đặc trưng của 1
cửa sổ 10 gói, cùng code với `convert/`), `heartbeat`, `run_end`. Mọi sự kiện có `run_id`, `seq`, `t_host`. Đã kiểm:
bên nhận TCP nhận đủ; strace (qua bộ tách của Tâm), sar, pcap trong luồng khớp `convert/` chạy trên file pha 2. Khác
biệt đã biết: luồng sống có thêm dòng strace mà file pha 2 không có (worker CIC tắt QEMU khi chưa ghi hết xuống đĩa),
thiếu dòng cuối bị cắt khi `kill -9`. Đồng hồ máy IoT trôi vài giây khi nhiều QEMU chạy cùng lúc: tính thời gian bằng
`t_host`, không bằng giờ trên dòng strace. `run_start` có `read` (`ram` / `disk`): luồng sống gửi `run_start` sau khi có
`strace_started`, nên bám được RAM sau lúc mở vẫn ghi `ram` (`a08ce8a`; trước đó giữ nhãn `disk` đặt lúc QEMU chưa bật).

**Chạy sống theo lượt** (3/11): `experiments/responder_20261027/run_resp.sh RT=ram TAM_CONF="RT_EDGE=127.0.0.1:9900"`
(`sandbox run --realtime ram`, tập `+rt` riêng), đường hầm `ssh -R 9900` về laptop, laptop chạy `src/realtime/live.py
--listen 127.0.0.1:9900 --task mirai --model-dir outputs/models/shortcut/bo100_nosar`. Đợt mẫu và kết quả (khớp phát
lại 80/80, trễ thêm ~0,9 s): `experiments/live_nosar_20261103/`. `edge.ndjson` ~3,4 MB / lượt: nén gzip trước khi đưa vào git.

Đĩa dùng làm NỀN và BÙ: `data/<sha>/image/root.ext4` máy IoT đang dùng, chép thưa ra RAM (`/dev/shm`) + `e2fsck -E
journal_only` trên bản chép, không mount, không ghi vào image. Không đổi gì trong máy IoT (chuỗi lệnh đúng CIC); cuối
lượt đối chiếu với `strace.log` thật worker nhận ở pha 2 (`summary.verified` / `extra_strace`). Thí nghiệm đo:
`experiments/realtime_read/results_ram_2026-10-21.md`.

Mỗi sự kiện là 1 dòng JSON: `type` (`strace` / `pcap` / `sar` / `status`), `sandbox.{slot, chip, arch, sha256, run_kind,
fake_net, rt_read}` (`rt_read`: `ram` đọc từ RAM, `disk` lùi về đĩa); strace có `pid`, `syscall`, `ret`, `dur`, `raw`,
`lag_s`, `from` (`ram`/`backfill`/`upload`); sar có `second` và `sar` (dict `sadf` làm phẳng); pcap có IP/cổng/giao
thức/cờ TCP. Đích: luôn ghi `~/sandbox_var/live/events.jsonl` (mọi máy) và `live/<máy>/<sha>/events.jsonl`, cộng
luồng NDJSON cho máy biên ở trên.

| Lệnh | Làm gì |
|---|---|
| Chạy mẫu → "Theo dõi realtime: Có" | mỗi mẫu 1 forwarder; xong thì `runs/<chip>/<sha>/live/` (events.jsonl, sar.out lúc chạy, summary.json) và `run.json` có `realtime` (số dòng, gói, trễ, `verified`) |
| Theo dõi → "Xem realtime" (`lab realtime`) | theo dõi các mẫu đang chạy (không đọc trùng mẫu đã có forwarder) |

Cuối mỗi lượt, forwarder so phần strace đã gửi với `strace.log` thật worker nhận ở pha 2 (`summary.verified`), rồi ghi
nốt phần còn lại. Sự kiện realtime là để theo dõi / cảnh báo; dữ liệu chuẩn vẫn là `runs/<chip>/<sha>/strace.log`.

### 7.2 Demo: xem mã độc chạy và hồ sơ hành vi (15/12, spec 003)

- **Khu Hành vi** (dashboard, tab Tổng quan): chọn máy đang chạy → console `qemu.log` của máy IoT, danh sách hành vi
  gắn từ strace sống (`src/realtime/live.py`, cùng luật với trang hồ sơ: đổi tên tiến trình, watchdog, raw socket, quét
  cổng…), mốc báo động của mô hình. Bấm 1 hành vi thấy dòng strace gốc.
- **Tạo hồ sơ hành vi** (nút trên dashboard, `/api/report`): lượt đã xong gần nhất của mẫu → kéo `qemu.log`,
  `strace.log`, `network.pcap`, `run.json` về laptop, chạy `showcase/behavior_report.py`, mở trang HTML tự chứa (ở đâu /
  làm gì / mạng) trong `outputs/results/showcase/`.
- **`SHOW_PROOF=1`** trong `sandbox.conf` của Ubuntu (mặc định tắt, đọc mỗi lượt): cuối lượt, sau khi đã dừng strace / sar /
  bắt gói, worker gõ `ps w` + `netstat -antu` vào console máy IoT để người xem thấy mẫu còn sống. Không đổi dữ liệu thu.
- Đã chạy thử: Mirai ARM `003b259b` Phần II, nhãn hành vi tới laptop sau 30–70 ms, mô hình báo Mirai lúc 4,9 s.
  Kịch bản quay và cách xử lý khi hỏng: `experiments/demo_video/README.md`.

## 8. Thứ tự làm

| # | Việc | Thư mục | Xong khi |
|---|---|---|---|
| 1 | Cài môi trường Ubuntu + `sandbox check` | `setup/` | check đạt hết |
| 2 | Mạng riêng mỗi máy IoT, cô lập | `net/` | Máy IoT ARP được `.1`, không tới được gì ngoài cổng worker |
| 3 | Đưa worker CIC vào, chạy busybox của image | `worker/` | Đủ 4 file log |
| 4 | Lệnh `sandbox` + bảng trạng thái | `cli/` | Chạy hàng đợi 4 chip song song |
| 5 | `lab.ps1`, `lab.sh`, `lab doctor` | `emu/sandbox/` | Điều khiển được từ Windows và Linux |
| 6 | Hiệu chỉnh mục 4 | — | Các mốc ở mục 4 khớp |
| 7 | Bộ chuyển log → bảng | `convert/` | Mục 5 khớp |
| 8 | Máy biên | `edge/` | Chấm theo cửa sổ, kết luận theo hash |

Chạy mẫu mã độc thật chỉ khi lab/GVHD cho phép và luật cô lập ở bước 2 đã bật.

## 9. Còn thiếu / chưa rõ

- Mẫu lành tính của CIC (chưa công bố) và một phần mẫu mã độc (hash không có trên MalwareBazaar).
- Code log → parquet của CIC (chưa công bố).
- `ANALYSIS_DURATION` thật lúc ghi dataset; vì sao MIPS/MIPSEL thiếu ~22 dòng sar; vì sao strace ARM chỉ ~50
  syscall mỗi mẫu.
- CIC chạy mã độc (2025) và lành tính (01/2026) ở hai đợt khác nhau, có Internet; nhóm chạy cùng điều kiện, không
  Internet thật (im lặng + responder giả phần trả lời). Hai khác biệt này không tái hiện được hoàn toàn.
- Đã chốt (27–29/10): số máy / nhịp theo chip như CIC (ARM 2 / 60 s, MIPS / MIPSEL 3 / 25 s), riêng x86 1 máy; tập
  chính chạy **mạng im lặng + responder**, QEMU 6.2 / tshark 3.6 (D15), MIPS / MIPSEL thêm máy hàng xóm, DNS AAAA NODATA mọi chip (D17, D18),
  x86 tắt `sysntpd` (D20, 31/10). Đo theo \|Δlogit\| E9 kèm KS-D (D21).
  Còn lệch: gói nhận ~½ dataset, cờ RST / ACK / SYN theo chip (`docs/sandbox/05_compare_with_cic.md` mục 4c).
- Máy IoT chậm làm số đo lệch hơn mọi núm đã chỉnh (x86 31/10: sar 11 → 20). Nguyên nhân chính: Ubuntu chạy tiếp từ
  trạng thái tạm dừng của VMware, bật lại là hết. Chỉ boot cho biết, `host_during.busy_pct` không thấy. Chưa đo được nhiễu chạy lại lúc máy chủ rảnh; các lượt D18 chạy ở tốc độ khác nhau, chưa kiểm lại (`05` mục 4c, "Còn làm" 8–9).
- Lành tính: tự sinh bằng LLM (`benign/`) vì CIC chưa công bố bản gốc; đợt 29/10 cho thấy strace / sar lành tính lệch
  lớp Benign dataset do chương trình, không do môi trường → đo báo nhầm cần lành tính gần CIC hơn
  (`outputs/results/sandbox/20261029/`).
- `docs/200lab/system-design/spec.md` vẫn mô tả hướng cũ, cần cập nhật theo hướng này.

## 10. Dựng môi trường từ đầu (chỉ cần VMware + Ubuntu)

Viết cho người chưa biết gì: có sẵn **laptop** (Windows 10/11 hoặc Linux) đã cài **VMware Workstation Pro**, và file
cài **Ubuntu** (khuyên Ubuntu Server 24.04). Làm theo thứ tự, mỗi bước có "xong khi" để tự kiểm. Mọi script đều in
lệnh trước khi chạy, hỏi y/N trước khi sửa gì, chạy lại bao nhiêu lần cũng được. Gặp lỗi: 10.9.

### 10.1 Laptop cần gì

| | Tối thiểu | Nên có |
|---|---|---|
| CPU | 4 nhân, bật VT-x/AMD-V trong BIOS | 6–8 nhân |
| RAM | 8 GB (chỉ chạy 1–2 máy IoT cùng lúc) | 16 GB (chạy cả 4) |
| Ổ trống | 40 GB | 60 GB |

Windows: VMware chạy được cả khi Hyper-V/VBS bật (chậm hơn). Tắt là **tuỳ chọn** và có rủi ro: Windows Hello (PIN,
khuôn mặt, vân tay) có Enhanced Sign-in Security thì khoá nằm trong VBS, tắt VBS là không đăng nhập được bằng chúng.
Lab không tự tắt khi VBS đang chạy; xem mục 10.9. Tắt Hyper-V thì WSL2, Docker Desktop, Windows Sandbox ngừng chạy.

### 10.2 Lấy repo về laptop, kiểm laptop

- Có `git`: `git clone https://github.com/Mrgintamago/Squad_3_IOT.git`. Repo riêng tư: khi hỏi mật khẩu, dán
  **Personal Access Token** (GitHub → Settings → Developer settings → Personal access tokens → Fine-grained →
  chọn repo `Squad_3_IOT`, quyền Contents: Read), không phải mật khẩu GitHub.
- Không có `git`: trên trang GitHub của repo bấm **Code → Download ZIP**, giải nén.

Kiểm laptop (chưa có máy ảo nên phần SSH sẽ báo hỏng, bỏ qua):

```powershell
# Windows, mở PowerShell trong thư mục repo
powershell -ExecutionPolicy Bypass -File .\emu\sandbox\lab.ps1 doctor
```
```bash
# Linux
bash emu/sandbox/lab.sh doctor
```

Lần đầu, script tạo `emu/sandbox/lab.conf`. Nó kiểm: CPU/RAM, VT-x, Hyper-V (Windows), có `vmrun` không, có card
Host-only `VMnet1` không, có OpenSSH Client không. Mục nào sửa được thì hỏi y/N.

**Xong khi:** không còn HỎNG ở các mục "Ảo hoá phần cứng", "Phần mềm ảo hoá", "Mạng Host-only". Hyper-V bật chỉ là
LƯU Ý, không cần tắt để cài.

### 10.3 Tạo máy ảo Ubuntu trong VMware

VMware → **File → New Virtual Machine → Typical** → chọn file `.iso` Ubuntu → đặt tên (vd `sandbox-ubuntu`) → ổ
40 GB → **Customize Hardware**:

| Mục | Đặt |
|---|---|
| Memory | 8 GB (laptop 8 GB thì 4–6 GB và chỉ chạy 1–2 máy IoT) |
| Processors | 4 (tổng số nhân) |
| Network Adapter (có sẵn) | **NAT**: chỉ để tải gói lúc cài, cài xong ngắt (10.6) |
| Add → Network Adapter | **Host-only** (VMnet1): laptop nói chuyện với Ubuntu qua card này |

Cài Ubuntu bình thường. Đặt user tên `sandbox` cho khớp `lab.conf` (tên khác thì sửa `VM_USER`). Màn hình "SSH
Setup": tick **Install OpenSSH server** (không tick cũng được, script tự cài).

**Xong khi:** đăng nhập được vào Ubuntu ở cửa sổ VMware.

### 10.4 Cài môi trường trong Ubuntu (1 lệnh)

Trong cửa sổ VMware (Ubuntu):

```bash
sudo apt update && sudo apt install -y git          # Ubuntu Server thường có sẵn git
git clone https://github.com/Mrgintamago/Squad_3_IOT.git   # hỏi mật khẩu thì dán Personal Access Token
cd Squad_3_IOT
bash emu/sandbox/lab.sh install
```

Script tự làm hết, mất khoảng 5–15 phút tuỳ mạng. Nó chỉ hỏi:

| Câu hỏi | Trả lời |
|---|---|
| `[sudo] password` | Mật khẩu Ubuntu của bạn |
| `Card Host-only [ens37]` | Enter (script tự chọn card không có Internet) |
| `IP cố định cho Ubuntu [192.168.x.10/24]` | Enter, **nếu** `192.168.x` trùng với card VMnet1 trên laptop (Windows: `ipconfig`, dòng *VMware Network Adapter VMnet1*; Linux: `ip -br a show vmnet1`). Không trùng thì gõ IP cùng mạng, đuôi `.10/24` |

Muốn để dữ liệu (mẫu, log) ở chỗ khác `~/sandbox_var` (không đặt dưới `/tmp`: worker dùng `/tmp` riêng):
`SBX_VAR=/đường/dẫn bash emu/sandbox/lab.sh install`.

**Xong khi:** cuối màn hình có dòng `Laptop: điền vào emu/sandbox/lab.conf  VM_IP=...`. Ghi lại `VM_IP`. Từ đây trong
Ubuntu gõ `lab` (menu) hoặc `lab <lệnh>`.

### 10.5 Thử chạy busybox (selftest)

```bash
lab selftest
```

Chạy busybox lấy từ chính image trên cả 4 máy IoT qua quy trình của CIC, mất khoảng 3 phút.

**Xong khi:** 4 dòng `arm/mips/mipsel/x86: ĐẠT: strace.log ..., sar.out ..., network.pcap ..., qemu.log ...`.

### 10.6 Ngắt Internet của Ubuntu

VMware → chuột phải máy ảo → **Settings** → **Network Adapter** (cái NAT) → bỏ tick **Connected** và **Connect at
power on**. Rồi trong Ubuntu:

```bash
sandbox check
```

**Xong khi:** `Đạt hết` và có dòng `[ĐẠT] Ubuntu không ra Internet`. Muốn cài thêm gói về sau thì tick lại tạm thời.

### 10.7 Nối laptop với Ubuntu

Sửa `emu/sandbox/lab.conf` trên laptop:

| Dòng | Điền |
|---|---|
| `VM_IP` | không cần: lab tự dò (vmrun / VirtualBox, rồi quét cổng 22 trên mạng VMnet / vboxnet, chọn đúng máy theo MAC, card Host-only trước NAT) và ghi lại |
| `VM_USER` | không cần nếu Ubuntu đã cài bằng bản này: `setup/guestinfo.sh` ghi user / IP vào guestinfo của VMware mỗi lần khởi động, lab đọc bằng `vmrun readVariable` (không cần mật khẩu) rồi hỏi y/n trước khi ghi; không có thì lab doctor hỏi lúc chép khoá SSH (mặc định `sandbox`) |
| Cấu hình máy ảo | lab doctor / `lab vm` đề xuất theo laptop thật (máy đang dùng 8 vCPU / 12 GB; D13 cũ ghi 4 vCPU / 8 GB; trong sức laptop: chừa ≥ nửa số luồng và RAM cho Windows), hỏi y/n rồi tắt mềm máy, sửa `.vmx` (bản cũ `.vmx.bak`) / `VBoxManage modifyvm`, bật lại |
| Hyper-V / VBS | Không bắt buộc. VBS / Enhanced Sign-in Security đang chạy thì lab chỉ in các bước gỡ Windows Hello bằng tay; xong mới `doctor -ConfirmHelloRemoved`: sao lưu `hyperv_backup.json`, treo BitLocker 1 lần khởi động, tắt, hỏi y/n khởi động lại. Quay lại: `.\lab.ps1 hyperv-restore` |
| `VMX_PATH` / `VBOX_NAME` | không cần: lab tự tìm máy ảo Ubuntu (`vmrun list`, `%APPDATA%\VMware\inventory.vmls`, `Documents\Virtual Machines`; VirtualBox theo ostype), nhiều máy thì hỏi chọn |

Chạy lại `lab doctor` (lệnh ở 10.2). Ở mục SSH nó đề nghị **tạo khoá SSH và chép lên Ubuntu**: gõ `y`, rồi nhập
mật khẩu Ubuntu **một lần**. Từ đó về sau không phải nhập mật khẩu SSH nữa (lệnh cần `sudo` trong Ubuntu vẫn hỏi
mật khẩu sudo). Cuối cùng nó chạy `sandbox check` trong Ubuntu.

Làm tay nếu muốn: `ssh-keygen -t ed25519` rồi `ssh-copy-id <user>@<VM_IP>` (Linux), hoặc trên Windows
`type $env:USERPROFILE\.ssh\id_ed25519.pub | ssh <user>@<VM_IP> "mkdir -p ~/.ssh && cat >> ~/.ssh/authorized_keys"`.

**Xong khi:** `lab doctor: đạt` (hoặc chỉ còn mục không áp dụng cho máy bạn).

### 10.8 Dùng hằng ngày (từ laptop)

Windows thay `bash emu/sandbox/lab.sh` bằng `powershell -ExecutionPolicy Bypass -File .\emu\sandbox\lab.ps1`.
Trong Ubuntu: `lab` như nhau (trừ "Gửi mẫu", "Lấy kết quả" là việc của laptop). Gõ `lab` không kèm gì: menu.

| Việc | Lệnh |
|---|---|
| Bật Ubuntu + worker | `lab start` |
| Xem trạng thái / theo dõi liên tục | `lab status` / `lab watch` |
| Gửi mẫu | Bỏ file `.zip` có mật khẩu vào thư mục mẫu trên laptop, rồi `lab push` |
| Chạy hàng đợi | menu "Chạy" (`lab run`): mẫu thật hoặc selftest; rồi hỏi chip, số mẫu, realtime (Phần I: không). Mẫu thật chỉ chạy khi `SAMPLE_RUN_APPROVED="yes"`, xem dưới |
| Xem console 1 máy IoT | `lab console arm` (máy đang chạy của chip; hoặc mips, mipsel, x86), `lab console arm-2` (đúng máy) |
| Lấy kết quả về laptop | `lab pull` (thêm `--no-pcap` / `-NoPcap` nếu không muốn pcap) |
| Tắt | `lab stop` |
| Menu | `lab` (không kèm gì) |

**Đường dẫn và mật khẩu:**

| Ở đâu | Mặc định | Đổi ở |
|---|---|---|
| Thư mục mẫu trên laptop | `~/sandbox_samples` (Windows `%USERPROFILE%\sandbox_samples`); gửi xong file chuyển vào `sent/` | `SAMPLES_DIR` trong `lab.conf`. **Đặt ngoài repo** |
| Gửi 1 file / 1 thư mục khác | | `lab push <file hoặc thư mục>` |
| Lấy mẫu từ thư mục Google Drive (mặc định của `lab push`) | Ubuntu tự lấy hết zip trong thư mục bằng rclone (remote `gdrive`) vào inbox, không qua laptop; chạy lại chỉ đưa zip mới (bản sao ở `~/sandbox_var/samples/drive/`, đã đưa ghi ở `drive_sent.txt`). Không có link nào thì gửi `SAMPLES_DIR` như trên | `lab push [link] [--limit N]`; link mặc định `GDRIVE_FOLDER` trong `lab.conf` hoặc `.env` của repo. Ubuntu thiếu rclone / remote thì lab hỏi cài và chép cấu hình rclone của laptop sang |
| Thư mục nhận mẫu trong Ubuntu | `~/sandbox_var/samples/inbox/` | `SAMPLE_INBOX` trong `~/sandbox_var/sandbox.conf` |
| Toàn bộ dữ liệu trong Ubuntu | `~/sandbox_var/` | Lúc cài: `SBX_VAR=... bash emu/sandbox/setup/sandbox_env.sh` |
| Mật khẩu zip | `infected` | `SAMPLE_ZIP_PASSWORD` trong `~/sandbox_var/sandbox.conf`, nhiều mật khẩu cách nhau `\|` (vd `"infected\|virus"`); 1 lần: `sandbox queue --password <mk>` |
| Kết quả kéo về laptop | `emu/sandbox/sandbox_pull/` (git bỏ qua) | `PULL_DIR` trong `lab.conf` |

Mẫu được giải nén **trong Ubuntu** bằng 7z (đọc được zip AES của MalwareBazaar), không bao giờ trên laptop. Zip sai mật
khẩu nằm ở `~/sandbox_var/samples/rejected/` kèm file `.reason.txt` ghi lý do.

**Chạy mẫu thật** chỉ khi lab/GVHD đã cho phép: sửa `SAMPLE_RUN_APPROVED="yes"` trong `~/sandbox_var/sandbox.conf`.
Dù vậy, mỗi lần `run` vẫn kiểm thật luật cô lập trước và từ chối nếu không đạt.

**Trước lượt chạy để so với dataset, tắt hẳn Ubuntu rồi bật lại**, đừng để VMware chạy tiếp từ trạng thái tạm dừng
(laptop sleep / tắt thì VMware tự tạm dừng máy ảo). Sau khi chạy tiếp, máy IoT chậm hẳn (boot x86 không mẫu 23–29 s so
với 14–17 s) tới khi bật lại, và số đo lệch hơn mọi thay đổi cấu hình (D21). Trong lượt, không để laptop sleep, không chạy
việc nặng (game, render, build). Xong lượt, kiểm boot theo giờ:

```
ssh wang@<ip ubuntu> 'python3 - ~/sandbox_var x86 20261031' < emu/sandbox/experiments/ntp_x86_20261030/boot_time.py
```

So với lượt cùng chip, cùng số máy lúc rảnh (x86 1 máy 37–42 s, ARM 2 máy 22–24 s, MIPS / MIPSEL 3 máy 30–42 s).
Giờ nào chậm hơn rõ thì bỏ các lượt trong giờ đó.

### 10.9 Lỗi hay gặp

| Thấy | Làm |
|---|---|
| `REMOTE HOST IDENTIFICATION HAS CHANGED` | Thường do vừa cài lại Ubuntu. `lab doctor` hỏi có xoá key cũ không: chỉ đồng ý nếu đúng là vừa cài lại |
| `Không tới được <VM_IP>:22` | Ubuntu chưa bật; hoặc `VM_IP` khác mạng với card VMnet1 của laptop: sửa `HOSTONLY_IP` trong `~/sandbox_var/sandbox.conf` rồi `sandbox check` |
| `apt` lỗi lúc cài | Ubuntu chưa ra Internet: bật lại card NAT (10.6, tick Connected), chạy lại script |
| `[LƯU Ý] Hyper-V/VBS đang bật` (Windows) | Không cần làm gì để cài / chạy. Muốn tắt: làm các bước doctor in ra, rồi `.\lab.ps1 doctor -ConfirmHelloRemoved`. Muốn bật lại: `.\lab.ps1 hyperv-restore` |
| `Không thấy VT-x/AMD-V` | Bật trong BIOS/UEFI (Intel Virtualization Technology / SVM Mode) |
| `KIỂM THẬT cô lập: KHÔNG đạt` | `sandbox check`, đồng ý dựng lại mạng riêng. Vẫn hỏng thì gửi `~/sandbox_var/logs/` cho nhóm, **không chạy mẫu** |
| `worker KHÔNG chạy` | Xem `~/sandbox_var/logs/worker_<chip>.log`; thường do mạng riêng chưa dựng: `sandbox check` |
| `RAM ... đề nghị tối đa N máy` | Tăng RAM máy ảo (VMware Settings → Memory) hoặc chấp nhận chạy ít máy hơn (`MAX_PARALLEL` đã tự đặt) |
| Windows: `lab.ps1 cannot be loaded because running scripts is disabled` | Chạy bằng `powershell -ExecutionPolicy Bypass -File ...` như trên |

Mọi lần chạy đều ghi nhật ký: Ubuntu `~/sandbox_var/logs/`, laptop `emu/sandbox/lab.log`. Báo lỗi thì gửi kèm.

#### Không đăng nhập được sau khi tắt Hyper-V/VBS

Thường do Windows Hello có Enhanced Sign-in Security: khoá PIN / khuôn mặt / vân tay nằm trong VBS, tắt VBS là các cách
đăng nhập đó hỏng. Vào được Windows thì chỉ cần `.\lab.ps1 hyperv-restore` rồi khởi động lại. Không vào được thì làm
trong WinRE (giữ Shift khi bấm Restart, hoặc tắt nguồn giữa lúc khởi động 3 lần) → Troubleshoot → Advanced options →
Command Prompt. Gõ từng lệnh:

1. Tìm ổ Windows (trong WinRE thường không phải `C:`): xem cột Ltr, ổ có dung lượng lớn nhất, kiểm bằng `dir D:\Windows`.

   ```
   diskpart
   list volume
   exit
   ```

2. Ổ Windows bị BitLocker khoá (`dir` báo lỗi truy cập): lấy recovery key 48 số ở https://account.microsoft.com/devices/recoverykey
   (từ máy khác / điện thoại) rồi mở khoá (thay `D:` bằng ổ Windows):

   ```
   manage-bde -status
   manage-bde -unlock D: -RecoveryPassword 111111-222222-333333-444444-555555-666666-777777-888888
   ```

3. Bật lại hypervisor:

   ```
   bcdedit /set {default} hypervisorlaunchtype auto
   ```

   Nếu báo không tìm thấy kho BCD, gắn phân vùng EFI rồi sửa thẳng file BCD:

   ```
   mountvol S: /s
   bcdedit /store S:\EFI\Microsoft\Boot\BCD /set {default} hypervisorlaunchtype auto
   ```

4. Bật lại VBS, Memory integrity, Enhanced Sign-in trong registry offline (thay `D:` bằng ổ Windows; gõ đúng chính tả
   `HypervisorEnforcedCodeIntegrity`, gõ sai là tạo khoá mới vô dụng):

   ```
   reg load HKLM\X D:\Windows\System32\config\SYSTEM
   reg add HKLM\X\ControlSet001\Control\DeviceGuard /v EnableVirtualizationBasedSecurity /t REG_DWORD /d 1 /f
   reg add HKLM\X\ControlSet001\Control\DeviceGuard\Scenarios\HypervisorEnforcedCodeIntegrity /v Enabled /t REG_DWORD /d 1 /f
   reg add HKLM\X\ControlSet001\Control\DeviceGuard\Scenarios\SecureBiometrics /v Enabled /t REG_DWORD /d 1 /f
   reg unload HKLM\X
   ```

   `ControlSet001` thường là bộ đang dùng; kiểm bằng `reg query HKLM\X\Select /v Current` (trước `reg unload`):
   `0x2` thì dùng `ControlSet002`.

5. Thoát và khởi động vào Windows:

   ```
   exit
   ```

   rồi chọn **Continue**. Vào được Windows thì chạy `.\lab.ps1 hyperv-restore` để đặt lại phần còn lại (tính năng
   Windows theo `emu/sandbox/hyperv_backup.json`).

### 10.10 Ghi chú kỹ thuật

Chế độ theo phần mềm ảo hoá tìm thấy: có `vmrun` → `lab start/stop` tự bật/tắt máy; VMware Player cũ (không `vmrun`)
→ chỉ SSH, tự bật máy; VirtualBox → `VBoxManage`; không có gì → dừng, in link tải VMware Workstation Pro.

**Cô lập** (`net/sandbox_net.sh`, chi tiết ở `worker/CHANGES.md`): trong netns `sbx-<máy>`, gói vào `br0` chỉ được
tới TCP 8011 của worker (`SBX-VM`), gói đi qua bridge chỉ được ra `eth0` tới gateway (`SBX-BR`); gateway `sbxg-<máy>`
DROP mọi gói vào (`SBX-GW`), không tự mở kết nối (`SBX-GWO`), không forward; Ubuntu không có card nào trong các subnet
này. IPv6 tắt trong cả hai netns. `iot-sandbox-net.service` dựng lại sau mỗi lần khởi động; worker
(`iot-sandbox-worker@<máy>`) không chạy nếu cấu hình cô lập sai. `sandbox run` kiểm thật bằng máy dò trước mỗi lượt và từ chối nếu không đạt;
ngoài ra cần `SAMPLE_RUN_APPROVED="yes"` trong `~/sandbox_var/sandbox.conf` (chỉ đổi khi lab/GVHD cho phép).

### 10.11 Tái lập, và quan hệ với `src/`

| | Cách giữ |
|---|---|
| Image 4 chip | Cố định: SHA-256 kiểm lúc cài, ghi lại trong `run.json` mỗi mẫu |
| Code worker CIC | Cố định (chép nguyên commit `0ce8796`, sửa gì ghi `worker/CHANGES.md`); hash cả thư mục ghi trong `run.json` |
| Gói Python của worker | Ghim phiên bản (`worker/requirements.txt`, `rich==13.9.4`); `pip freeze` ghi trong `run.json` |
| QEMU, tshark | **Ghim** bản của Ubuntu 22.04 như worker CIC: QEMU `1:6.2+dfsg-2ubuntu6.31`, tshark `3.6.2-2` trong `/opt/jammy` (`setup/jammy_qemu.sh` + `setup/jammy_packages.txt`, kiểm sha256); ghi phiên bản trong `run.json` |
| Ubuntu, kernel | Không ghim (theo bản Ubuntu đang dùng). Ngắt card NAT (10.6) thì máy không tự cập nhật nữa |
| Bản code của lượt | `run.json` → `provenance.code_sync` (commit lab giữ ở `refs/sync/*` trên laptop) + `code_sha256` |
| Cấu hình, máy | `ANALYSIS_DURATION`, `POST_ANALYSIS_WAIT`, `MAX_PARALLEL`, số vCPU, RAM, chip nào đang chạy cùng lúc lúc bắt đầu mẫu: ghi trong `run.json` |
| Code repo | Commit đang dùng ghi trong `run.json`; `emu/sandbox` có sửa chưa commit thì `run` cảnh báo và ghi danh sách file vào `run.json` |
| Tốc độ CPU giả lập (TCG) | Không tái lập được tuyệt đối (mục 4, ghi chú đối chiếu CIC): so bằng số vCPU/RAM/số máy chạy cùng lúc đã ghi |

**`src/` hiện không dính gì tới sandbox**: script không đọc `src/`, không nạp mô hình nào. Sandbox chỉ sinh log thô
theo đúng định dạng CIC ở `runs/<chip>/<sha256>/` (`strace.log`, `sar.out`, `network.pcap`, `qemu.log`, `run.json`).
Đây là ranh giới cố định giữa hai bên: `src/` đổi thế nào thì log thô vẫn vậy, chạy lại mô hình mới trên log cũ được.
Phần nối với mô hình là `convert/` (log → bảng cửa sổ giống parquet) và `edge/` (chấm điểm), chưa làm. Khi làm, hai
phần này lấy danh sách cột / mô hình từ `src/` và phải ghi commit của `src/` + SHA-256 file mô hình vào kết quả của
chúng (`features/`), giống cách `run.json` đang làm.

### 10.12 Ghi chú IPv6

- **Làm gì:** tắt IPv6 trong netns máy `sbx-<máy>` và netns gateway `sbxg-<máy>` (`net.ipv6.conf.all/default.disable_ipv6=1`,
  đặt trước khi tạo card). Thêm `ip6tables` DROP trong netns máy cho chắc. Code: `net/sandbox_net.sh` (`ns_ipv6_off`);
  `verify` kiểm cả hai netns. (Bản cũ còn đầu `veth` `sbx-<chip>-h` phía Ubuntu; giờ không còn.)
- **Vì sao:** nếu để IPv6 bật, `br0` trong netns và card `gw0` của gateway tự gửi Router Solicitation, MLD,
  Neighbor Solicitation (DAD) ngay khi card bật. Các gói này đi qua bridge ra `tap0` và **lọt vào `network.pcap`** của
  mọi mẫu, không do máy IoT sinh ra, làm lệch đặc trưng pcap so với dataset. Container Docker (cách CIC chạy worker)
  mặc định cũng tắt IPv6 nếu không bật `--ipv6`, nên tắt là gần CIC nhất. **Chưa kiểm** CIC có bật IPv6 cho mạng
  `sandboxnet` hay không: `docker-compose.yml` của CIC không ghi `enable_ipv6`, nên giả định là tắt.
- **Không đụng tới máy IoT:** IPv6 bên trong image OpenWrt giữ nguyên (không sửa image). Máy IoT vẫn có thể tự gửi gói
  IPv6 (link-local, RS); các gói đó do máy IoT sinh ra nên được giữ trong pcap như CIC.
- **Chưa chạy thật đường này:** kernel của container dùng để thử không có IPv6 (`/proc/sys/net/ipv6` không tồn tại),
  nên script tự bỏ qua bước tắt IPv6 và `ip6tables` chỉ được thêm luật chứ chưa gặp gói IPv6 nào. Trên VMware Ubuntu
  (có IPv6) cần kiểm: `sandbox_net.sh verify` đạt mục "tắt IPv6", và pcap của `sandbox selftest` không có gói IPv6 nào
  do Ubuntu gửi (`tshark -r network.pcap -Y "ipv6 && !(eth.src == <MAC máy IoT>)"` phải rỗng).

### 10.13 Đã kiểm ở đâu (2026-10-21, thêm 2026-10-22)

| Phần | Đã chạy thật | Chưa kiểm |
|---|---|---|
| `sandbox_env.sh` cài từ gần sạch, chạy lại lần 2 | Ubuntu 24.04 (container Docker, 4 nhân, 16 GB, QEMU 8.2.2): lần 2 không đổi gì (so `iptables-save`, netns, file cấu hình) | VMware Ubuntu thật; `netplan apply`; systemd unit (container không có systemd nên mục "tự dựng lại sau khi khởi động lại" báo HỎNG ở đó) |
| Cô lập | Máy dò: mọi phép thử đạt ở cả 4 chip; đối chứng âm (gỡ luật) thì báo HỎNG đúng. Từ trong 4 máy IoT thật (`--boot-test`): tới được cổng worker, bị chặn tới Ubuntu (gateway, IP Host-only), máy IoT khác, Internet | Trên Ubuntu có Docker/ufw chạy cùng |
| `analysis.py` CIC | `sandbox selftest` 4 chip song song, `ANALYSIS_DURATION=30`: đủ `strace.log`, `sar.out`, `network.pcap` (10–38 gói), `qemu.log`, 95–141 s mỗi chip | Hiệu chỉnh `ANALYSIS_DURATION` (~120 s sar) |
| RAM | `--boot-test --all`: QEMU 465/627/658/626 MB (ARM/MIPS/MIPSEL/x86), tshark+dumpcap 151, analysis 43, server.py 50 MB mỗi chip | RAM Ubuntu nền trên VMware (`UBUNTU_BASE` vẫn là ước lượng) |
| Từ máy trắng (theo 10.1–10.8) | Gỡ hết gói/cấu hình, user mới `team` (sudo có mật khẩu), clone repo, 1 lệnh `sandbox_env.sh` → `sandbox selftest` 4 chip ĐẠT. Laptop mới (chưa có khoá SSH, host key cũ đã đổi): `lab doctor` xoá key cũ, tạo khoá, chép lên, chạy `sandbox check`; rồi `status`, `console`, `push` zip AES, `run` (từ chối đúng), `pull` | Như các dòng trên: VMware, systemd, Windows |
| `lab.sh` | `status`, `console`, `push`, `pull`, `doctor` (chế độ `VIRT=ssh`) qua SSH vào Ubuntu thử | `vmrun`, `VBoxManage`, `vmware-networks` |
| `lab.ps1` | Parse + PSScriptAnalyzer; `status`, `push`, `pull -NoPcap` bằng PowerShell 7 trên Linux | Toàn bộ phần chỉ có trên Windows: `doctor` (Hyper-V/VBS, OpenSSH, VMnet1/`vnetlib`), `vmrun`, Windows PowerShell 5.1 |
| Realtime + `lab` gộp (nhánh `feature/realtime`) | Container: đo 4 chip × keep/dirty × direct/replay; `realtime.py follow` đầu-cuối trên ARM + MIPS thật, máy nhận giả syslog + HEC: đủ dòng, khớp từng byte; `lab.sh help/menu/--here`; `lab.ps1` parse + help/menu trên PowerShell 7 | Wazuh/Splunk thật; `run --realtime` qua worker thật; `lab.ps1` trên Windows PowerShell 5.1; bật máy Wazuh/Splunk bằng `vmrun` |
| Nhiều máy mỗi chip + mạng giả (nhánh `feature/realtime`) | Container Ubuntu 24.04 (root): `sandbox_net.sh up/verify/probe` cho `arm`, `arm-2`, `mips` đạt; `sim-up`/`sim-down --save`, `sim-info`; `sandbox status` mỗi dòng 1 máy; logic `dispatch` (đợt từng chip, ≤ `min(SLOTS_PER_CHIP, MAX_PARALLEL)`, `--gap`, `--inetsim`, máy ghim, bật/tắt worker máy 2..) bằng bài thử giả lập worker | `sandbox run/selftest` với worker + QEMU thật qua đường mạng mới; VMware Ubuntu; systemd `iot-sandbox-worker@<chip>-k`; menu chọn mạng giả trên `lab.sh` / `lab.ps1` |
| Lành tính + `convert/` (2026-10-22, nhánh `feature/realtime`) | Container Ubuntu 24.04 (root, 4 nhân, không KVM), `SLOTS_PER_CHIP=3`, `MAX_PARALLEL=4`, `ANALYSIS_DURATION=30`: `run --benign --chips-parallel` 16/16, `--inetsim` 16/16, `--realtime agent` (mips + x86) 8/8, `selftest` 4 chip 4/4; `sandbox convert --all` đủ cột sar, 0 syscall lạ; `compare.py` PSI/KS; 15 test `convert/tests` | VMware Ubuntu; lành tính sinh bằng GPT-4.1-mini; `ANALYSIS_DURATION` ~120 s |
