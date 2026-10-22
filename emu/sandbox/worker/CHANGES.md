# worker/ — code worker của CIC

Chép nguyên từ [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox), commit `0ce8796`,
thư mục `sandbox-worker/` (Apache-2.0, xem `LICENSE`). Không chép `Dockerfile` (thay bằng
`../setup/sandbox_env.sh`) và `*/image.zip` (dùng `emu/cic_images/`, cùng SHA-256).

## Các chỗ đã sửa so với CIC

Mọi chỗ sửa phải ghi vào bảng này (file, dòng, lý do, ảnh hưởng tới số đo hay không).

**Chuỗi lệnh đo (sar, strace, mẫu, tải log) đúng y như CIC.** Chỉ chờ lâu hơn khi máy boot chậm, và thêm 1 lệnh chờ mạng
ở x86 (bảng dưới), chạy trước mọi lệnh của CIC. Đọc realtime
(strace/sar < 1 s) làm hoàn toàn từ phía Ubuntu bằng cách đọc RAM máy IoT (bộ nhớ tiến trình QEMU), không đổi gì trong
máy — xem `cli/ram_read.py`, `cli/sar_ram.py`, `experiments/realtime_read/ket_qua_ram_2026-10-21.md`.

| File | Sửa gì | Lý do | Ảnh hưởng số đo? |
|---|---|---|---|
| _(đã gỡ)_ `service/analysis.py` móc `SBX_RT_DIRTY_CS` | Trước đây tuỳ chọn hạ `dirty_expire/dirty_writeback` để file sớm xuống đĩa. Đã bỏ vì đọc realtime nay lấy từ RAM, không cần đụng đĩa | **Không**: chuỗi lệnh trở lại đúng CIC |
| `service/analysis.py`, `_start_qemu`, `_configure_network` + hàm `_expect_boot()` | Chờ prompt "Please press Enter..." và prompt mạng sẵn sàng (chip bắt buộc có prompt: ARM, MIPS, MIPSEL) như CIC; hết `qemu_timeout` thì chờ thêm tối đa 120 s cùng prompt đó rồi mới bỏ lượt | Selftest 4 chip cùng lúc 2026-10-22: MIPS, MIPSEL bỏ lượt sau 44 s ("timed out waiting for network-ready prompt", `qemu_timeout=30`) vì 4 QEMU không KVM boot chậm hơn 30 s; lần trước là ARM | **Không**: không gửi thêm lệnh vào máy, chỉ chờ lâu hơn; lượt CIC bỏ thì ở đây chạy tiếp |
| `service/analysis.py`, `_configure_network` + hàm `_wait_iface()` | Chỉ khi hết `qemu_timeout` mà chưa thấy prompt mạng sẵn sàng (chỉ x86 cho phép, `network_ready_prompt_optional`): gửi `until grep -qx 3 /sys/class/net/br-lan/brif/*/state ...; do sleep 1; done` (tối đa 120 s) rồi mới gán IP. Cả pha 1 và pha 2 | x86 không in prompt đó; CIC chờ 20 s rồi gán IP. 3–4 máy x86 boot song song (không KVM) thì sau 20 s máy còn `root@(none)`, chưa có `br-lan` → `ip addr` hỏng, curl không tải được mẫu → không có `strace.log` (pha 1), không tải được log lên (pha 2: thiếu cả `sar.out`). Lượt lành tính 2026-10-22: 3/4 x86 hỏng vì vậy | **Không**: chạy trước khi bật sar/strace, chỉ đọc sysfs; mẫu bắt đầu muộn hơn vài giây sau boot (máy đã boot xong, như máy chạy 1 mình) |
| `service/analysis.py`, `_run_analysis` ngay trước dòng bật `sar`; hàm `_rt_agent_ports()` | Chỉ khi có file `$SBX_VAR/worker/<máy>/rt_agent` (lệnh `sandbox run/selftest --realtime agent` ghi trước khi gửi mẫu, xoá khi lấy xong log): gửi thêm 2 lệnh busybox có sẵn trong image, `tail -n +1 -F /strace.log \| nc <IP worker> 8012 &` và `tail -c +1 -F /sar.out \| nc <IP worker> 8013 &` | Forwarder realtime có sẵn trong máy (đem sang thiết bị thật được), nhận ở `cli/rt_collect.py` | **Mặc định không** (không có file = đúng CIC). Bật: **có**, thêm 4 tiến trình và 2 kết nối TCP trong máy IoT → lệch cột mạng sar (~30 cột), `proc`/`cswch` lúc bật, `sock.tcpsck`; gói của forwarder có trong `network.pcap` (convert/realtime lọc theo cổng). `run.json` ghi `rt_agent`; lượt có/không bật **không trộn** |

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
| Không có (CIC chỉ lấy log sau pha 2) | Forwarder realtime `../cli/realtime.py` chạy **trên Ubuntu**, ngoài máy IoT: đọc **strace/sar từ RAM máy IoT** (bộ nhớ tiến trình QEMU, `/proc/<pid>/mem`, cần root — luật sudoers hẹp do setup cài) nên trễ < 1 s; dòng vắt trang + sar đuôi ARM bù từ file đĩa; `network.pcap` của tshark. Gửi JSONL / syslog (Wazuh) / HEC (Splunk) | Không cài gì vào máy IoT, không ghi vào image, không thêm gói vào `tap0`, **chuỗi lệnh máy IoT giữ nguyên CIC** (máy nhận là VM riêng, máy IoT không tới được). Tốn CPU của Ubuntu khi quét RAM (~0,1–0,4 s mỗi 2 s mỗi máy) |
| `ANALYSIS_DURATION=30` | Đặt trong `~/sandbox_var/sandbox.conf`, `sandbox_worker.sh` ghi vào `.env` của từng worker. Hiện vẫn để 30 | Phải hiệu chỉnh (~120 s sar), xem `../README.md` mục 4 |
