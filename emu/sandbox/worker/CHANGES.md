# worker/ — code worker của CIC

Chép nguyên từ [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox), commit `0ce8796`,
thư mục `sandbox-worker/` (Apache-2.0, xem `LICENSE`). Không chép `Dockerfile` (thay bằng
`../setup/sandbox_env.sh`) và `*/image.zip` (dùng `emu/cic_images/`, cùng SHA-256).

## Các chỗ đã sửa so với CIC

Chưa sửa dòng nào. Mọi chỗ sửa về sau phải ghi vào bảng này (file, dòng, lý do, ảnh hưởng tới số đo hay không).

| File | Sửa gì | Lý do | Ảnh hưởng số đo? |
|---|---|---|---|

## Chạy khác CIC ở đâu (không sửa code)

| Bên CIC | Ở đây | Ghi chú |
|---|---|---|
| Mỗi worker 1 container `privileged` | Mỗi chip 1 network namespace `sbx-<chip>` (`../net/sandbox_net.sh up`, systemd `iot-sandbox-net.service` dựng lại mỗi lần khởi động) | Trong namespace có đúng `lo`, `eth0`, `tap0`, `br0` như trạng thái sau `run.sh` |
| `run.sh` tạo `tap0` (`tunctl`), `br0` | `sandbox_net.sh up` làm sẵn, `tap0` tạo bằng `ip tuntap` (không cần `uml-utilities`), không chạy `run.sh` | `run.sh` giữ lại để đối chiếu |
| Gateway `.1` là bridge Docker, ra Internet qua NAT | Gateway `.1` là đầu `veth` phía Ubuntu, **không** chuyển tiếp đi đâu | Giống `ALLOW_VM_INTERNET=false`: máy IoT vẫn ARP được `.1` và gửi gói ra, không có trả lời |
| `ALLOW_VM_INTERNET=false`: 2 luật `FORWARD -i tap0` | Trong netns: gói vào `br0` chỉ được tới TCP 8011 (`SBX-VM`); phía Ubuntu: mọi gói vào/ra `sbx-*` bị DROP ở `INPUT`/`FORWARD`, IPv4 và IPv6 (`SBX-ISO`, đứng đầu chuỗi) | Gói đi qua bridge chỉ qua `FORWARD` khi có `br_netfilter`, nên 2 luật của CIC không đủ chặn máy IoT tới gateway. Kiểm thật: `sandbox_net.sh probe`, `sandbox_env.sh check --boot-test` |
| IPv6 trong container: Docker mặc định tắt | Tắt IPv6 trong netns và trên `sbx-<chip>-h` | Để `br0` không gửi RS/MLD ra `tap0` (sẽ lọt vào pcap) |
| Worker chạy bằng root trong container | `../cli/sandbox_worker.sh`: `server.py`, `analysis.py`, QEMU, tshark chạy bằng user thường (`tap0` thuộc user, tshark qua nhóm `wireshark`) | Không ảnh hưởng số đo trong máy IoT |
| File khoá `/tmp/sandbox_worker.lock` riêng từng container | `/tmp` riêng mỗi chip bằng mount namespace (bind `~/sandbox_var/tmp/<chip>` vào `/tmp`) | Lệnh `sandbox` đọc khoá qua `/proc/locks`, không thử `flock` (thử khoá đúng lúc worker nhận mẫu sẽ làm worker báo bận) |
| `poller.py` lấy mẫu từ manager | `sandbox run/selftest` gọi `POST /submit-task/<sha256>` của `server.py` (đường có sẵn trong code CIC), rồi tự chép 4 log sang `runs/<chip>/<sha256>/` | `submit-task` không xoá file `/tmp/sandbox_stop_requested` như poller, nên `sandbox` xoá trước mỗi lần gửi |
| `ANALYSIS_DURATION=30` | Đặt trong `~/sandbox_var/sandbox.conf`, `sandbox_worker.sh` ghi vào `.env` của từng worker. Hiện vẫn để 30 | Phải hiệu chỉnh (~120 s sar), xem `../README.md` mục 4 |
