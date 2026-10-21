# Hướng dẫn cài sandbox từ đầu (cho người chưa biết gì)

Chỉ cần có sẵn: **laptop** (Windows 10/11 hoặc Linux) đã cài **VMware Workstation Pro**, và file cài **Ubuntu**
(khuyên Ubuntu Server 24.04, file `.iso` tải ở ubuntu.com). Làm theo thứ tự, mỗi bước có "xong khi" để tự kiểm.
Mọi script đều in lệnh trước khi chạy, hỏi y/N trước khi sửa gì, chạy lại bao nhiêu lần cũng được.

Thiết kế và lý do: `README.md` (cùng thư mục). Gặp lỗi: mục 9 ở cuối file này.

## 1. Laptop cần gì

| | Tối thiểu | Nên có |
|---|---|---|
| CPU | 4 nhân, bật VT-x/AMD-V trong BIOS | 6–8 nhân |
| RAM | 8 GB (chỉ chạy 1–2 máy IoT cùng lúc) | 16 GB (chạy cả 4) |
| Ổ trống | 40 GB | 60 GB |

Windows: VMware chạy nhanh nhất khi **tắt Hyper-V/VBS**. Bước 2 có lệnh kiểm và tắt giúp. Tắt Hyper-V thì WSL2,
Docker Desktop, Windows Sandbox ngừng chạy cho tới khi bật lại.

## 2. Lấy repo về laptop, kiểm laptop

- Có `git`: `git clone https://github.com/Mrgintamago/Squad_3_IOT.git`. Repo riêng tư: khi hỏi mật khẩu, dán
  **Personal Access Token** (GitHub → Settings → Developer settings → Personal access tokens → Fine-grained →
  chọn repo `Squad_3_IOT`, quyền Contents: Read), không phải mật khẩu GitHub.
- Không có `git`: trên trang GitHub của repo bấm **Code → Download ZIP**, giải nén.

Kiểm laptop (chưa có máy ảo nên phần SSH sẽ báo hỏng, bỏ qua):

```powershell
# Windows, mở PowerShell trong thư mục repo
powershell -ExecutionPolicy Bypass -File .\emu\sandbox\host\lab.ps1 doctor
```
```bash
# Linux
bash emu/sandbox/host/lab.sh doctor
```

Lần đầu, script tạo `emu/sandbox/host/lab.conf`. Nó kiểm: CPU/RAM, VT-x, Hyper-V (Windows), có `vmrun` không, có card
Host-only `VMnet1` không, có OpenSSH Client không. Mục nào sửa được thì hỏi y/N.

**Xong khi:** không còn HỎNG ở các mục "Ảo hoá phần cứng", "Hyper-V", "Phần mềm ảo hoá", "Mạng Host-only". Nếu vừa
tắt Hyper-V thì khởi động lại Windows rồi chạy lại.

## 3. Tạo máy ảo Ubuntu trong VMware

VMware → **File → New Virtual Machine → Typical** → chọn file `.iso` Ubuntu → đặt tên (vd `sandbox-ubuntu`) → ổ
40 GB → **Customize Hardware**:

| Mục | Đặt |
|---|---|
| Memory | 8 GB (laptop 8 GB thì 4–6 GB và chỉ chạy 1–2 máy IoT) |
| Processors | 4 (tổng số nhân) |
| Network Adapter (có sẵn) | **NAT**: chỉ để tải gói lúc cài, cài xong ngắt (bước 6) |
| Add → Network Adapter | **Host-only** (VMnet1): laptop nói chuyện với Ubuntu qua card này |

Cài Ubuntu bình thường. Đặt user tên `sandbox` cho khớp `lab.conf` (tên khác thì sửa `VM_USER`). Màn hình "SSH
Setup": tick **Install OpenSSH server** (không tick cũng được, script tự cài).

**Xong khi:** đăng nhập được vào Ubuntu ở cửa sổ VMware.

## 4. Cài môi trường trong Ubuntu (1 lệnh)

Trong cửa sổ VMware (Ubuntu):

```bash
sudo apt update && sudo apt install -y git          # Ubuntu Server thường có sẵn git
git clone https://github.com/Mrgintamago/Squad_3_IOT.git   # hỏi mật khẩu thì dán Personal Access Token
cd Squad_3_IOT
bash emu/sandbox/setup/sandbox_env.sh
```

Script tự làm hết, mất khoảng 5–15 phút tuỳ mạng. Nó chỉ hỏi:

| Câu hỏi | Trả lời |
|---|---|
| `[sudo] password` | Mật khẩu Ubuntu của bạn |
| `Card Host-only [ens37]` | Enter (script tự chọn card không có Internet) |
| `IP cố định cho Ubuntu [192.168.x.10/24]` | Enter, **nếu** `192.168.x` trùng với card VMnet1 trên laptop (Windows: `ipconfig`, dòng *VMware Network Adapter VMnet1*; Linux: `ip -br a show vmnet1`). Không trùng thì gõ IP cùng mạng, đuôi `.10/24` |

Muốn để dữ liệu (mẫu, log) ở chỗ khác `~/sandbox_var`: `SBX_VAR=/đường/dẫn bash emu/sandbox/setup/sandbox_env.sh`.

**Xong khi:** cuối màn hình có dòng `Laptop: điền vào emu/sandbox/host/lab.conf  VM_IP=...`. Ghi lại `VM_IP`.

## 5. Thử chạy 1 chương trình lành tính

```bash
sandbox selftest
```

Chạy busybox lấy từ chính image (lành tính) trên cả 4 máy IoT qua quy trình của CIC, mất khoảng 3 phút.

**Xong khi:** 4 dòng `arm/mips/mipsel/x86: ĐẠT: strace.log ..., sar.out ..., network.pcap ..., qemu.log ...`.

## 6. Ngắt Internet của Ubuntu

VMware → chuột phải máy ảo → **Settings** → **Network Adapter** (cái NAT) → bỏ tick **Connected** và **Connect at
power on**. Rồi trong Ubuntu:

```bash
sandbox check
```

**Xong khi:** `Đạt hết` và có dòng `[ĐẠT] Ubuntu không ra Internet`. Muốn cài thêm gói về sau thì tick lại tạm thời.

## 7. Nối laptop với Ubuntu

Sửa `emu/sandbox/host/lab.conf` trên laptop:

| Dòng | Điền |
|---|---|
| `VM_IP` | IP ở cuối bước 4 (không có `/24`) |
| `VM_USER` | user Ubuntu |
| `VMX_PATH` | file `.vmx` của máy ảo. Windows thường ở `Documents\Virtual Machines\<tên>\<tên>.vmx` |

Chạy lại `lab doctor` (lệnh ở bước 2). Ở mục SSH nó đề nghị **tạo khoá SSH và chép lên Ubuntu**: gõ `y`, rồi nhập
mật khẩu Ubuntu **một lần**. Từ đó về sau không phải nhập mật khẩu SSH nữa (lệnh cần `sudo` trong Ubuntu vẫn hỏi
mật khẩu sudo). Cuối cùng nó chạy `sandbox check` trong Ubuntu.

Làm tay nếu muốn: `ssh-keygen -t ed25519` rồi `ssh-copy-id <user>@<VM_IP>` (Linux), hoặc trên Windows
`type $env:USERPROFILE\.ssh\id_ed25519.pub | ssh <user>@<VM_IP> "mkdir -p ~/.ssh && cat >> ~/.ssh/authorized_keys"`.

**Xong khi:** `lab doctor: đạt` (hoặc chỉ còn mục không áp dụng cho máy bạn).

## 8. Dùng hằng ngày (từ laptop)

Windows thay `bash emu/sandbox/host/lab.sh` bằng `powershell -ExecutionPolicy Bypass -File .\emu\sandbox\host\lab.ps1`.

| Việc | Lệnh |
|---|---|
| Bật Ubuntu + worker | `lab start` |
| Xem trạng thái / theo dõi liên tục | `lab status` / `lab watch` |
| Gửi mẫu | Bỏ file `.zip` có mật khẩu vào thư mục mẫu trên laptop, rồi `lab push` |
| Chạy hàng đợi | `lab run` (chỉ chạy khi `SAMPLE_RUN_APPROVED="yes"`, xem dưới) |
| Xem console 1 máy IoT | `lab console arm` (hoặc mips, mipsel, x86) |
| Lấy kết quả về laptop | `lab pull` (thêm `--no-pcap` / `-NoPcap` nếu không muốn pcap) |
| Tắt | `lab stop` |
| Menu | `lab` (không kèm gì) |

**Đường dẫn và mật khẩu:**

| Ở đâu | Mặc định | Đổi ở |
|---|---|---|
| Thư mục mẫu trên laptop | `~/sandbox_samples` (Windows `%USERPROFILE%\sandbox_samples`); gửi xong file chuyển vào `sent/` | `SAMPLES_DIR` trong `lab.conf`. **Đặt ngoài repo** |
| Gửi 1 file / 1 thư mục khác | | `lab push <file hoặc thư mục>` |
| Thư mục nhận mẫu trong Ubuntu | `~/sandbox_var/samples/inbox/` | `SAMPLE_INBOX` trong `~/sandbox_var/sandbox.conf` |
| Toàn bộ dữ liệu trong Ubuntu | `~/sandbox_var/` | Lúc cài: `SBX_VAR=... bash emu/sandbox/setup/sandbox_env.sh` |
| Mật khẩu zip | `infected` | `SAMPLE_ZIP_PASSWORD` trong `~/sandbox_var/sandbox.conf`, nhiều mật khẩu cách nhau `\|` (vd `"infected\|virus"`); 1 lần: `sandbox queue --password <mk>` |
| Kết quả kéo về laptop | `emu/sandbox/host/sandbox_pull/` (git bỏ qua) | `PULL_DIR` trong `lab.conf` |

Mẫu được giải nén **trong Ubuntu** bằng 7z (đọc được zip AES của MalwareBazaar), không bao giờ trên laptop. Zip sai mật
khẩu nằm ở `~/sandbox_var/samples/rejected/` kèm file `.reason.txt` ghi lý do.

**Chạy mẫu thật** chỉ khi lab/GVHD đã cho phép: sửa `SAMPLE_RUN_APPROVED="yes"` trong `~/sandbox_var/sandbox.conf`.
Dù vậy, mỗi lần `run` vẫn kiểm thật luật cô lập trước và từ chối nếu không đạt.

## 9. Lỗi hay gặp

| Thấy | Làm |
|---|---|
| `REMOTE HOST IDENTIFICATION HAS CHANGED` | Thường do vừa cài lại Ubuntu. `lab doctor` hỏi có xoá key cũ không: chỉ đồng ý nếu đúng là vừa cài lại |
| `Không tới được <VM_IP>:22` | Ubuntu chưa bật; hoặc `VM_IP` khác mạng với card VMnet1 của laptop: sửa `HOSTONLY_IP` trong `~/sandbox_var/sandbox.conf` rồi `sandbox check` |
| `apt` lỗi lúc cài | Ubuntu chưa ra Internet: bật lại card NAT (bước 6, tick Connected), chạy lại script |
| `[HỎNG] Hyper-V/VBS đang bật` (Windows) | Đồng ý tắt trong `lab doctor`, khởi động lại Windows |
| `Không thấy VT-x/AMD-V` | Bật trong BIOS/UEFI (Intel Virtualization Technology / SVM Mode) |
| `KIỂM THẬT cô lập: KHÔNG đạt` | `sandbox check`, đồng ý dựng lại mạng riêng. Vẫn hỏng thì gửi `~/sandbox_var/logs/` cho nhóm, **không chạy mẫu** |
| `worker KHÔNG chạy` | Xem `~/sandbox_var/logs/worker_<chip>.log`; thường do mạng riêng chưa dựng: `sandbox check` |
| `RAM ... đề nghị tối đa N máy` | Tăng RAM máy ảo (VMware Settings → Memory) hoặc chấp nhận chạy ít máy hơn (`MAX_PARALLEL` đã tự đặt) |
| Windows: `lab.ps1 cannot be loaded because running scripts is disabled` | Chạy bằng `powershell -ExecutionPolicy Bypass -File ...` như trên |

Mọi lần chạy đều ghi nhật ký: Ubuntu `~/sandbox_var/logs/`, laptop `emu/sandbox/host/lab.log`. Báo lỗi thì gửi kèm.
