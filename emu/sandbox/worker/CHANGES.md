# worker/ — code worker của CIC

Chép nguyên từ [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox), commit `0ce8796`,
thư mục `sandbox-worker/` (Apache-2.0, xem `LICENSE`). Không chép `Dockerfile` (thay bằng
`../setup/sandbox_env.sh`) và `*/image.zip` (dùng `emu/cic_images/`, cùng SHA-256).

## Các chỗ đã sửa so với CIC

Mọi chỗ sửa phải ghi vào bảng này (file, dòng, lý do, ảnh hưởng tới số đo hay không).

| File | Sửa gì | Lý do | Ảnh hưởng số đo? |
|---|---|---|---|
| `service/analysis.py`, `_run_analysis`, ngay trước dòng bật `sar` | Nếu biến môi trường `SBX_RT_DIRTY_CS` là số (từ `RT_DIRTY_CENTISECS` trong `sandbox.conf`, `cli/sandbox_worker.sh` truyền vào): gửi thêm 1 lệnh `echo N > /proc/sys/vm/dirty_expire_centisecs; echo N > /proc/sys/vm/dirty_writeback_centisecs` | Đọc realtime strace/sar từ `root.ext4`: trễ ~26 s → ~1–2 s (`docs/handoff_2026-10-21_realtime.md` mục 5, 8) | **Mặc định tắt: không** (biến rỗng, chuỗi lệnh đúng CIC). Bật: **có**, thêm 1 lệnh vào chuỗi lệnh (trái README mục 4 dòng 5), máy IoT ghi đĩa dày hơn → lệch `sar_disk_*` (đo ở handoff mục 8). `run.json` ghi `rt_dirty_cs`; mẫu chạy có/không bật không trộn |

## Chạy khác CIC ở đâu (không sửa code)

| Bên CIC | Ở đây | Ghi chú |
|---|---|---|
| Mỗi worker 1 container `privileged`, nhân bản `sandbox-worker-N` | Mỗi **máy** 1 network namespace `sbx-<máy>` (`arm`, `arm-2`, ...; `SLOTS_PER_CHIP` máy mỗi chip, `../net/sandbox_net.sh up`, systemd `iot-sandbox-net.service` dựng lại mỗi lần khởi động). Máy k dùng subnet `192.168.<60..63 + 4(k-1)>` | Trong namespace có đúng `lo`, `eth0`, `tap0`, `br0` như trạng thái sau `run.sh`. Theo đợt từng chip như dataset: `sandbox run` (mục "CIC chạy song song" của `cic_sandbox_doi_chieu.md`) |
| `run.sh` tạo `tap0` (`tunctl`), `br0` | `sandbox_net.sh up` làm sẵn, `tap0` tạo bằng `ip tuntap` (không cần `uml-utilities`), không chạy `run.sh` | `run.sh` giữ lại để đối chiếu |
| Gateway `.1` là bridge Docker, ra Internet thật qua NAT | Gateway `.1` là `gw0` trong netns riêng `sbxg-<máy>`, nối `br0` bằng `veth` (`eth0`). Ngõ cụt: không forward, Ubuntu không có card nào trong subnet. Mặc định DROP mọi gói vào (`SBX-GW`), gateway không tự mở kết nối (`SBX-GWO`) | Cô lập giống `ALLOW_VM_INTERNET=false`: máy IoT vẫn ARP được `.1` và gửi gói ra, không có trả lời |
| Internet thật (mặc định CIC) | Tuỳ chọn `sandbox run --inetsim`: trong `sbxg-<máy>` chạy INetSim (HTTP/HTTPS/SMTP/POP3/FTP/TFTP/IRC/NTP/..., còn lại vào dummy) + dnsmasq (mọi tên miền → `.1`), nat `REDIRECT` mọi gói máy IoT gửi ra vào dịch vụ giả, ICMP `DNAT` về `.1`. Chỉ bật lúc chạy mẫu, tắt khi lấy xong log; log về `runs/<chip>/<sha256>/inetsim/` | Pcap khác cả CIC (Internet thật) lẫn chế độ cô lập (không trả lời). `run.json` ghi `fake_net`; hai tập không trộn. DNS dùng dnsmasq vì DNS của INetSim 1.3.2 không bind được với Net::DNS 1.44 |
| `ALLOW_VM_INTERNET=false`: 2 luật `FORWARD -i tap0` | Trong netns máy: gói vào `br0` chỉ được tới TCP 8011 (`SBX-VM`); gói đi qua bridge chỉ được ra `eth0` tới gateway và gói trả lời từ đó về (`SBX-BR`, cần `br_netfilter`, luật `physdev` tự nạp module này) | Gói đi qua bridge chỉ qua `FORWARD` khi có `br_netfilter`, nên 2 luật của CIC không đủ chặn máy IoT tới gateway; ở đây gateway tự chặn. Bản cũ (chuỗi `SBX-ISO` trên Ubuntu) tự gỡ khi `up`/`down`. Kiểm thật: `sandbox_net.sh probe`, `sandbox_env.sh check --boot-test` |
| IPv6 trong container: Docker mặc định tắt | Tắt IPv6 trong netns máy và netns gateway | Để `br0`/`gw0` không gửi RS/MLD ra `tap0` (sẽ lọt vào pcap) |
| Worker chạy bằng root trong container | `../cli/sandbox_worker.sh`: `server.py`, `analysis.py`, QEMU, tshark chạy bằng user thường (`tap0` thuộc user, tshark qua nhóm `wireshark`) | Không ảnh hưởng số đo trong máy IoT |
| File khoá `/tmp/sandbox_worker.lock` riêng từng container | `/tmp` riêng mỗi máy bằng mount namespace (bind `~/sandbox_var/tmp/<máy>` vào `/tmp`) | Lệnh `sandbox` đọc khoá qua `/proc/locks`, không thử `flock` (thử khoá đúng lúc worker nhận mẫu sẽ làm worker báo bận) |
| `poller.py` lấy mẫu từ manager (worker rảnh nhận mẫu kế tiếp) | `sandbox run/selftest` gọi `POST /submit-task/<sha256>` của `server.py` (đường có sẵn trong code CIC) trên máy rảnh của chip đang chạy, rồi tự chép 4 log sang `runs/<chip>/<sha256>/` | `submit-task` không xoá file `/tmp/sandbox_stop_requested` như poller, nên `sandbox` xoá trước mỗi lần gửi |
| Không có (CIC chỉ lấy log sau pha 2) | Forwarder realtime `../cli/realtime.py` chạy **trên Ubuntu**, ngoài máy IoT: đọc `root.ext4` đang chạy (chỉ đọc; replay journal trên bản chép trong RAM) và `network.pcap`, gửi JSONL / syslog (Wazuh) / HEC (Splunk) | Không cài gì vào máy IoT, không ghi vào image, không thêm gói vào `tap0` (máy nhận là VM riêng, máy IoT không tới được). Tốn CPU/đĩa của Ubuntu (~0,1 s mỗi 2 s mỗi máy) |
| `ANALYSIS_DURATION=30` | Đặt trong `~/sandbox_var/sandbox.conf`, `sandbox_worker.sh` ghi vào `.env` của từng worker. Hiện vẫn để 30 | Phải hiệu chỉnh (~120 s sar), xem `../README.md` mục 4 |
