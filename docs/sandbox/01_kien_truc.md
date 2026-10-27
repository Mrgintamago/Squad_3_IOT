# Sandbox IoT: kiến trúc và lý do thiết kế

> Đọc cho cả nhóm. Cài đặt: [`02_cai_dat.md`](02_cai_dat.md). Dữ liệu cho pipeline mô hình: [`03_du_lieu_cho_Tam.md`](03_du_lieu_cho_Tam.md).
> Tra cứu lệnh chi tiết: [`emu/sandbox/README.md`](../../emu/sandbox/README.md). Quyết định chung: [`docs/DECISIONS.md`](../DECISIONS.md).

## 0. Mục tiêu, chia 2 phần

| Phần | Mục tiêu | Trạng thái |
|---|---|---|
| **I. Tái tạo dataset** (ưu tiên; từ 26/10 **chỉ chạy mẫu thật**) | Chạy mẫu mã độc IoT trong sandbox **giống quy trình của CIC-YNU-IoTMal** để ra 3 bảng strace / sar / pcap **cùng định dạng, cùng cách chia cửa sổ** với dataset gốc. Dữ liệu Phần I **chưa đưa vào mô hình** | Đang chạy: 180 mẫu thật bộ cố định, rồi cả hàng đợi (INetSim, không realtime) |
| **II. Realtime** | Đọc log **trong lúc** mẫu đang chạy, gửi về laptop, mô hình E9 của Tâm chấm theo thời gian | Đã chạy được; E9 chưa hiệu chỉnh cho dữ liệu sandbox, cần huấn luyện lại; làm tiếp sau Phần I |

Hai phần dùng chung máy ảo và quy trình chạy mẫu; Phần II chỉ **thêm** bộ đọc realtime chạy bên ngoài máy IoT. Bộ đọc này
ăn 40–75 % một vCPU mỗi máy IoT, nên Phần I chạy **không realtime** để máy chủ nhẹ, máy IoT chạy đúng tốc độ.

## 1. Sơ đồ tổng

```
Laptop Windows
│  lab.ps1 (cài, kiểm, sửa trong terminal)  ──xong bước 1──►  dashboard web 127.0.0.1:8765 (chọn chạy, giám sát, dừng)
│  src/realtime/live.py (Phần II: nhận luồng, E9 chấm)  ◄── đường hầm ssh -R 9900, tự nối lại
│        │ SSH qua card Host-only (VMnet1)
▼
VMware: Ubuntu 24.04 (8 vCPU / 12 GB, KHÔNG ra Internet: card NAT rút trừ lúc cài gói)
├── lệnh `sandbox`: hàng đợi mẫu theo chip, chạy theo đợt từng chip, kiểm cô lập, convert, status
├── 4 chip × 4 máy IoT (SLOTS_PER_CHIP) — mỗi máy:
│     netns sbx-<máy>: br0 + tap0 ── QEMU (image CIC, chuỗi lệnh CIC) ── tshark -i tap0
│     worker CIC (server.py + analysis.py, commit 0ce8796, chép nguyên)
│     gateway netns sbxg-<máy> (.1): ngõ cụt; cô lập = DROP hết; INetSim = dịch vụ giả trả lời tại chỗ
├── (Phần II) cli/realtime.py: đọc strace / sar từ RAM QEMU + pcap → luồng NDJSON v1 → 127.0.0.1:9900
└── ~/sandbox_var/: samples/ (hàng đợi), runs/<chip>/<sha>/ (log thô + run.json), features/ (bảng giống dataset)
```

## 2. Luồng Phần I (từ mẫu tới bảng giống dataset)

1. **Mẫu vào**: `src/download_samples.py` tải theo `hash_list.csv` (MalwareBazaar, MalShare, URLhaus, YARAify, VirusShare,
   Hybrid Analysis, Triage), nén lại zip AES ngay trong RAM → Google Drive → Ubuntu tự kéo (`lab push`), giải nén **chỉ
   trong Ubuntu**, xếp hàng theo chip (nhận chip bằng lệnh `file`, như CIC).
2. **Chạy**: `sandbox run` lấy mẫu theo **đợt từng chip** (hết chip này mới sang chip khác, như CIC), mỗi đợt tối đa 4 máy,
   2 lần bắt đầu cách nhau ≥ `RUN_GAP` 25 s. Trước mỗi lượt chạy **kiểm thật luật cô lập** trên mọi máy, không đạt thì từ chối.
3. **Trong máy IoT** (worker CIC, không sửa): boot image mới giải nén, `ifconfig`, tải mẫu từ worker, `tshark`, `sar -o
   sar.out 1`, `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec`, chạy `ANALYSIS_DURATION` = 120 s.
4. **Lấy log**: `sync` chờ dấu `SBX_SYNCED`, tắt máy, đọc `strace.log` / `sar.out` thẳng từ ổ đĩa ảo (`EXFILTRATE=disk`,
   debugfs) → `runs/<chip>/<sha>/` + `network.pcap` + `run.json` (cấu hình, phần cứng, tải máy chủ, phiên bản).
5. **Convert**: `sandbox convert` → `features/_<tập>/<chip>/{strace,sar,pcap}.parquet`, cùng cột / cùng cửa sổ dataset
   (strace 20 syscall trượt 1; sar 1 dòng / giây giải mã bằng sadf 12.7.9; pcap 10 gói, 39 đặc trưng CICIoT2023).
6. **Về laptop**: `lab pull` → `emu/sandbox/sandbox_pull/<giờ>/`.

## 3. Luồng Phần II (realtime)

`cli/realtime.py` (mỗi máy 1 bộ đọc, `nice 19`) đọc `strace.log` và `sar.out` **trong RAM của QEMU** (`process_vm_readv`,
chỉ trang vừa bị ghi), pcap từ tshark → mỗi `RT_INTERVAL` = 0,5 s gửi bản tin NDJSON v1 (`cli/edge_ndjson.py`: run_start /
strace / sar / pcap_window / heartbeat / run_end) tới `RT_EDGE` = 127.0.0.1:9900 của Ubuntu → đường hầm `ssh -R` về
laptop → `src/realtime/live.py` dùng `replay.Scorer` / `Pipeline` của Tâm (E9) chấm theo tầm thời gian → dashboard.

## 4. Vì sao có từng chức năng

| Chức năng | Vì sao |
|---|---|
| Giữ nguyên image, lệnh QEMU (RAM, không `-smp`, card mạng), chuỗi lệnh trong máy, worker CIC | Mọi thứ đó sinh ra chính các cột dataset (số card mạng = số cột sar, 1 CPU = 2 cột cpu-load…). Đổi là lệch cột / lệch phân phối |
| 1 netns cho mỗi máy IoT, gateway là netns ngõ cụt | Code CIC cố định tên `tap0`; mỗi pcap chỉ chứa gói của 1 máy; máy IoT **không có đường tới Ubuntu / laptop / Internet** (kiểm bằng `sandbox_net.sh verify` + kiểm thật trước mỗi lượt) |
| Không cho Internet thật; chuẩn Phần I (từ 27/10) là **mạng im lặng + responder** | CIC cho máy IoT ra Internet thật; nhóm không có phòng lab và người chịu trách nhiệm cho việc đó. Gateway trả DNS / HTTP, và responder giả phần Internet trả lời (RST / SYN-ACK / ICMP unreachable cho một phần đích, tỉ lệ đo từ dataset), gói khác không ai trả lời — như Internet thật nơi đa số đích quét im lặng. INetSim (trả lời mọi thứ) làm lệch strace → chỉ còn để đối chiếu, cùng tập cô lập. Chi tiết: [`05_so_voi_cic.md`](05_so_voi_cic.md) |
| `ANALYSIS_DURATION` 120 s | Dataset: sar ~119–120 dòng / mẫu |
| Lấy log từ ổ đĩa ảo (`EXFILTRATE=disk`) thay vì boot lại pha 2 | Mẫu phá máy IoT thì pha 2 của CIC không gửi được log; đọc đĩa vẫn lấy được. Chờ `SBX_SYNCED` để `sync` xong mới tắt (trước đó 6/180 lượt mất đuôi strace) |
| Theo đợt từng chip, số máy / nhịp theo chip (`SLOTS_<CHIP>` / `RUN_GAP_<CHIP>`: ARM 2 / 60 s, chip khác 3 / 25 s) | CIC: ARM trung vị 2 máy cách 60 s, chip khác 3 máy cách 24–27 s (tối đa 7–10). Nhiều máy hơn thì máy chủ nặng, MIPS ít syscall hơn dataset |
| QEMU 6.2 / tshark 3.6 của Ubuntu 22.04 (`/opt/jammy`, `setup/jammy_qemu.sh`) | Worker CIC là container `ubuntu:22.04`; A/B với QEMU 8.2: sar MIPS gần dataset hơn ~13–15 %. Máy chủ 24.04 không đổi |
| Không realtime ở Phần I | Bộ đọc realtime ăn 40–75 % một vCPU / máy → máy chủ quá tải → máy IoT chậm → ít syscall / lệch sar trong 120 s |
| Tách tập dữ liệu theo điều kiện (D7) | Mạng (cô lập / INetSim / im lặng, `+resp-<mã>` cho mỗi bộ tỉ lệ responder), QEMU (`+q62`), forwarder, realtime (`+rt`), **nhóm phần cứng** (`hw<vCPU>x<số máy>`) đều đổi phân phối; trộn thì không biết lệch từ đâu |
| `--only <file>`: chạy đúng 1 bộ hash | So 2 điều kiện / 2 cấu hình phải cùng mẫu; hàng đợi mặc định luôn lấy mẫu mới |
| Convert vẫn ra strace / pcap khi sar hỏng | Một số mẫu làm hỏng trang cuối `sar.out`; dataset gốc cũng có hash thiếu nguồn (`in_sar = 0`) |
| Bỏ mẫu họ Unknown (D12) | Khớp `DROP_LABELS` của pipeline offline |
| Realtime đọc RAM, không cài gì vào máy IoT (D9) | Forwarder trong máy làm chương trình chậm 7–20 %, lệch ~30 cột mạng sar |
| Đường hầm `ssh -R` tự nối lại, không mở cổng trên laptop | Gửi thẳng tới IP laptop phải mở tường lửa (laptop có Tailscale / VPN) → bỏ; bên gửi có hàng đợi 20.000 bản tin + thử lại 2 s nên đứt vài giây không mất bản tin |
| Lượt chạy nằm trong tmux `sbxrun` | Rớt ssh (Ubuntu tải nặng) từng làm `sandbox run` chết giữa đợt; tmux giữ lượt chạy, đóng lab / trình duyệt không dừng |
| Mọi thông số tính động | vCPU / RAM đề xuất, số máy IoT, IP, card mạng, dải mạng đều dò lúc chạy; hằng số chỉ là **số đo** có ngày trong `setup/ram_profile.conf` |
| Dashboard chỉ nghe 127.0.0.1, token + kiểm Origin / Host, chuỗi sandbox hiện dạng chữ thuần | Có nút chạy mẫu thật: chặn trang web lạ gọi lén; chuỗi strace do mã độc tạo không được chạy như HTML |
| `run.json` ghi provenance + `host_at_start` | Tái lập / audit: bản code đã chạy (`code_sync`: commit lab giữ ở `refs/sync/*` trên laptop + sha256 thư mục code), image, QEMU, tshark, thông số mạng / responder, vCPU, RAM, số máy cùng lúc, tải máy chủ |

## 5. Cấu hình hiện tại và số đo đằng sau

| | Giá trị | Từ đâu |
|---|---|---|
| Máy ảo | 8 vCPU / 12 GB (laptop Ryzen 7 5800H 16 luồng, 28 GB) | `lab vm`: vCPU ≤ nửa số luồng laptop; RAM chừa phần laptop đang dùng + 2 GB |
| Máy IoT cùng lúc | ARM 2 (cách 60 s), MIPS / MIPSEL / x86 3 (cách 25 s), như CIC | Tối đa 4 / chip theo CPU / RAM: mỗi máy ARM ~141 %, MIPS ~145 %, MIPSEL ~154 %, x86 ~163 % một vCPU (có realtime). Số máy MIPS đang so lại (1 lượt / cấu hình chưa đủ, nhiễu lặp lại lớn) |
| Mạng | Im lặng + responder (`net/responder.conf`) | Hiệu chỉnh theo `recvfrom` + cờ pcap của dataset, `experiments/responder_20261027/` |
| QEMU / tshark | 6.2 / 3.6 (gói Ubuntu 22.04) | `experiments/qemu62_20261027/` |
| Đã gỡ / tắt trên Ubuntu | Wazuh, filebeat (gỡ), suricata, gdm (tắt), snap tự cập nhật (hold) | Chiếm CPU / RAM của máy IoT |
| Realtime (Phần II) | quét 0,5 s | 1 s chỉ bớt 16 % CPU bộ đọc mà chậm thêm 0,4–0,7 s |

Chi tiết đo: `emu/sandbox/experiments/do_may_20261026/`, `dot_inetsim_20261025/`, audit: `audit_20261026/`.

## 6. Khác CIC (phải ghi trong báo cáo)

| Điểm | CIC | Nhóm |
|---|---|---|
| Mạng | Internet thật | Im lặng + responder giả Internet trả lời (chuẩn), INetSim / cô lập để đối chiếu |
| Lấy log | Boot lại pha 2, `curl` gửi | Đọc ổ đĩa ảo (cùng file) |
| Máy chủ | Docker trên máy chủ CIC (cấu hình không công bố) | VMware Ubuntu 8 vCPU trên laptop; tốc độ CPU giả lập (TCG) không tái lập tuyệt đối |
| C2 | Còn sống ở một phần mẫu → họ hiếm (Gafgyt…) nhận lệnh rồi quét | Không có C2 → họ hiếm (~4 % dataset) gần như im lặng |
| Lành tính | Chương trình lành tính của CIC, thu đợt khác | Không chạy lành tính; chỉ mẫu thật |
| QEMU / tshark | 6.2 / 3.6 (ubuntu:22.04) | 6.2 / 3.6 (gói 22.04 trong `/opt/jammy`), cùng lệnh |
