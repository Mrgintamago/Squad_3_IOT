# Sandbox IoT: cài và chạy

> File này chỉ có **việc cần làm**. Script làm gì bên trong, vì sao: [`04_how_it_works.md`](04_how_it_works.md).
> Giống CIC tới đâu: [`05_compare_with_cic.md`](05_compare_with_cic.md). Lỗi hiếm: `emu/sandbox/README.md` mục 10.

Chỉ có **1 script**, chạy không kèm gì, mọi việc chọn trong menu (↑ / ↓ rồi Enter):

| Windows (PowerShell, trong thư mục repo) | Linux (bash, trong thư mục repo) |
|---|---|
| `.\emu\sandbox\lab.ps1` | `bash emu/sandbox/lab.sh` |

Menu tự đặt con trỏ ở việc nên làm tiếp: chưa cài thì **1 Chuẩn bị**, cài rồi thì **8 Chạy hết 1 lượt** — thường chỉ cần
bấm Enter. Mọi việc sửa đều hỏi y/N trước; chạy lại bao nhiêu lần cũng được.

## 1. Cần gì

| | Tối thiểu | Máy đang dùng |
|---|---|---|
| Laptop | Windows 10/11 hoặc Linux, 4 nhân, VT-x / AMD-V bật, 16 GB RAM, **80 GB trống** | 8 nhân / 16 luồng, 28 GB RAM |
| Phần mềm | VMware Workstation Pro (miễn phí cá nhân), OpenSSH Client, Python 3, git | + Windows Terminal |
| Máy ảo | Ubuntu 24.04 (Server hoặc Desktop), **4 vCPU / 8 GB RAM**, **ổ ≥ 60 GB**; 2 card mạng: NAT (chỉ lúc cài) + Host-only (VMnet1) | 8 vCPU / 12 GB, ổ 50 GB (còn 8 GB, cần dọn) |
| Dung lượng chạy | Lượt Phần I ~3 MB; cả hàng đợi (~3.000 mẫu) ≈ 9 GB; QEMU 6.2 / tshark 3.6 thêm 1,8 GB | — |

Windows đang dùng Windows Hello (PIN / khuôn mặt): **đừng tắt Hyper-V / VBS** — tắt là không đăng nhập được (README 10.9).

## 2. Lần đầu — 3 việc

1. **Clone repo về laptop:** `git clone …/Squad_3_IOT.git` (repo riêng: dán Personal Access Token khi được hỏi).
2. **Tạo máy ảo trong VMware:** New VM → ISO Ubuntu 24.04 → Customize Hardware → **thêm Network Adapter Host-only
   (VMnet1)**, giữ NAT → cài Ubuntu, tick **OpenSSH server**.
3. **Chạy script** (bảng trên) → Enter ở **1 Chuẩn bị** → trả lời các câu hỏi (y/N, mật khẩu Ubuntu 1 lần). Xong khi in
   `lab doctor: đạt`. Bước này tự: tìm máy ảo và IP Ubuntu, tạo khoá SSH, **cài sandbox vào Ubuntu** (không cần vào Ubuntu
   gõ gì; 5–15 phút), đề xuất vCPU / RAM, kiểm và sửa phía Ubuntu (gồm dựng QEMU 6.2 / tshark 3.6 như CIC, ~1,8 GB),
   cắm card NAT lúc cần tải rồi rút. Chưa đạt thì chọn lại 1.

Windows báo "running scripts is disabled": chạy 1 lần `Set-ExecutionPolicy -Scope CurrentUser RemoteSigned` rồi chạy lại.

Chạy mẫu thật chỉ khi GVHD cho phép: đặt `SAMPLE_RUN_APPROVED="yes"` trong `~/sandbox_var/sandbox.conf` của Ubuntu.

## 3. Mỗi lần chạy

Chạy script → Enter ở **8 Chạy hết 1 lượt**: bật Ubuntu, rút NAT, đồng bộ code, gửi mẫu mới, bật worker rồi **mở dashboard**
(http://127.0.0.1:8765) → tab **Chạy mẫu**: chọn chip, mẫu (N mẫu hoặc bộ hash cố định), bấm **Chạy**. Mặc định đã đúng
chuẩn Phần I. Lượt chạy nằm trong Ubuntu: đóng trình duyệt / laptop ngủ không dừng.

Các mục khác của menu, khi cần làm riêng từng việc:

| Mục | Làm gì |
|---|---|
| 1 Chuẩn bị | Kiểm + sửa laptop, máy ảo, SSH, phía Ubuntu |
| 2 Bật sandbox | Bật Ubuntu, đồng bộ code laptop → Ubuntu, bật worker |
| 3 Gửi mẫu | Ubuntu lấy zip mẫu mới (tải bằng `python src/download_samples.py …`, **không giải nén trên laptop**) |
| 4 Chạy | Chạy ngay ở terminal (cùng lựa chọn như dashboard) |
| 5 Theo dõi | Bảng trạng thái, console 1 máy IoT |
| 6 Lấy kết quả | Kéo về `emu/sandbox/sandbox_pull/<giờ>/` |
| 7 Tắt sandbox | Dừng worker, tắt máy Ubuntu |

Code sửa trên laptop sang Ubuntu **chỉ qua script này** (tự đồng bộ khi bật / chạy); file mới phải `git add` mới được gửi.

## 4. Khi hỏng

| Thấy | Làm |
|---|---|
| Hỏng bất cứ gì phía laptop / máy ảo / SSH | Chạy script → **1 Chuẩn bị** |
| Hỏng phía Ubuntu | Dashboard tab **Sửa lỗi** → Sửa mục hỏng (hoặc menu 1) |
| Dashboard báo Ubuntu ra được Internet | Menu **2 Bật sandbox** (tự rút card NAT); hoặc VMware → Network Adapter NAT → bỏ Connected |
| QEMU / tshark như CIC HỎNG sau khi đã dựng | Trong Ubuntu: `sudo /opt/jammy-qemu/switch.sh on` |
| `set: pipefail: invalid option name` | Có file chép tay bằng scp (CRLF) → menu **2 Bật sandbox** để đồng bộ lại |
| Laptop thiếu RAM | Đóng bớt ứng dụng nặng, hoặc giảm RAM máy ảo (menu 1 đề xuất mức vừa) |
| Ổ máy ảo sắp đầy (`df -h /` trong Ubuntu) | Tắt máy ảo → VMware Settings → Hard Disk → Expand, rồi trong Ubuntu nới phân vùng (`sudo growpart /dev/sda 2 && sudo resize2fs /dev/sda2`); hoặc kéo kết quả về (menu 6) rồi xoá lượt cũ không dùng |

Nhật ký: laptop `emu/sandbox/lab.log`, Ubuntu `~/sandbox_var/logs/`.
