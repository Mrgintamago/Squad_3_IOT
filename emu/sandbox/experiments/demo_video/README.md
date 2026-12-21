# Kịch bản quay video demo (~6 phút)

Mục tiêu: người xem thấy **mã độc chạy thật, chạy bên trong máy IoT ảo, bị bắt quả tang ngay lúc chạy**.

Mỗi lần quay chỉ chạy 1 mẫu, chọn sẵn trong dashboard:

| Bộ cố định | Mẫu | Đã chạy thử 15/12 |
|---|---|---|
| `demo_video/hashes_mirai.txt` | Mirai ARM `003b259b` | E9 báo Mirai lúc 4,9 s, quét cổng 23/2323 lúc 5,0 s |
| `demo_video/hashes_gafgyt.txt` | Gafgyt ARM `bf5cd6cd` | in "Infected", gọi C2 `78.142.18.95:6666`, quét. **Mô hình vẫn gán nhãn Mirai**: chỉ quay nếu định giải thích |

## 0. Chuẩn bị (không quay)

1. `.\lab.ps1 e2e 3`: bật Ubuntu, rút card NAT, đồng bộ code (cả 2 file hash ở đây), bật worker, mở dashboard.
2. Tab **Sửa lỗi**: mọi ô xanh, có dòng "Mạng cô lập: ĐẠT". Nếu chưa đạt, bấm **Kiểm lại**.
3. Trong `sandbox.conf` của Ubuntu phải có `SHOW_PROOF="1"` (hiện đang bật). Kiểm bằng `.\lab.ps1 conf get SHOW_PROOF`.
4. Đóng bớt cửa sổ, tắt thông báo Windows. Phóng trình duyệt toàn màn hình, zoom 110–125%.
5. Quay bằng OBS hoặc Win+Alt+R, 1080p.

## 1. Môi trường cô lập · 30 s · tab Tổng quan

- Chỉ vào "Mạng cô lập: ĐẠT" và "Ubuntu không có route ra Internet".
- Chỉ vào ô **Dàn máy IoT**: các máy QEMU OpenWrt theo chip.
- Lời: "Mã độc chạy trong máy IoT ảo QEMU, nằm trong Ubuntu, không ra được Internet. Mọi kết nối của nó đều bị chặn hoặc trả lời giả."

## 2. Tạo lượt chạy · 30 s · tab Chạy mẫu

Chọn lần lượt:
- Mẫu thật
- Chip **arm**
- Bộ cố định `demo_video/hashes_mirai.txt`
- **Phần II · realtime**
- Mạng **im lặng**

Bấm **Bắt đầu**.

Dashboard tự bật bộ nhận E9 trên laptop và đường hầm 9900. Nếu báo lỗi, xem mục "Nếu hỏng" bên dưới.

## 3. Bắt quả tang lúc chạy · ~2 phút · tab Tổng quan, ô **Hành vi · máy IoT**

1. Chọn máy `arm` ở ô chọn máy. Console của máy IoT hiện ra: OpenWrt boot, mẫu được chép vào rồi chạy.
2. Từ giây 3–5, danh sách sự kiện lần lượt hiện:
   - đổi tên tiến trình thành `a`
   - mở watchdog
   - mở raw socket
   - **Quét cổng 23 / 2323** (N IP khác nhau)
3. Khoảng giây 5, ô **Cảnh báo E9** đỏ lên với nhãn **Mirai**.
   Lời: "mô hình trên laptop chấm luồng syscall gửi về realtime, báo động sau 5 giây".
4. Bấm 1 sự kiện: dòng strace gốc hiện ở dưới. Lời: "mỗi nhãn đều có bằng chứng syscall thật".

## 4. Bằng chứng trong máy IoT · 30 s · cuối lượt (~120 s)

Khi hết thời gian phân tích, console in khối SHOW_PROOF, chạy ngay trong máy IoT:
- `ps`: tiến trình lạ tên ngẫu nhiên, đây là mã độc đang sống.
- `netstat`: cổng 23 LISTEN, hàng loạt kết nối tới cổng 23.
- Dòng tổng: số kết nối ESTABLISHED/SYN_SENT.

Lời: "đây là lệnh gõ bên trong máy IoT, không phải trên Ubuntu".

## 5. Hồ sơ hành vi · 1 phút

1. Chờ lượt xong. Thanh tmux báo `[lượt chạy xong, mã 0]`.
2. Bấm **Tạo hồ sơ hành vi**. Khoảng 2 s sau, trang HTML tự mở.
3. Cuộn qua 3 phần:
   - **Ở đâu**: QEMU, chip ARM, IP máy IoT
   - **Làm gì**: dòng thời gian syscall
   - **Mạng**: pcap, quét cổng

File được lưu ở `outputs/results/showcase/`.

## 6. Kết · 10 s

Lời: "Toàn bộ log thô (qemu.log, strace.log, network.pcap, run.json) được giữ lại để kiểm chứng."

Tắt sau khi quay: `.\lab.ps1 stop -Yes`.

## Nếu hỏng giữa lúc quay

| Triệu chứng | Làm gì |
|---|---|
| Bắt đầu báo "đang có lượt khác" | Bấm **Dừng lượt đang chạy**, chờ 10 s |
| Không có sự kiện hành vi | Bộ nhận chưa chạy: `.\lab.ps1 live` ở terminal khác rồi chạy lại |
| Không thấy bộ `demo_video` trong danh sách | File chưa `git add` nên chưa sang Ubuntu. Add xong chạy lại `.\lab.ps1 e2e 3` |
| Tạo hồ sơ báo 404 | Lượt chưa xong. Chờ dòng "lượt chạy xong" |

Quay lại mẫu cũ vẫn được: `--only` đưa mẫu đã chạy về lại hàng đợi.
