# emu/ — Máy ảo OpenWrt giả lập (máy biên / thiết bị IoT)

## Ngữ cảnh

Dataset CIC-YNU-IoTMal 2026 được tạo bằng cách chạy từng mẫu trong máy ảo QEMU cài OpenWrt (hệ điều hành
của router), mỗi loại chip một máy ảo: ARM, MIPS, MIPSEL, x86 (ứng với `dataset/arm, mips, mipsel, x86`),
và ghi hành vi bằng `strace`, `sar`, `tshark`.

Thư mục này dựng lại **đúng các máy ảo đó** (image gốc của CIC, cùng lệnh QEMU, cùng cách nối mạng), để
nhóm chạy thử chương trình trên chip ARM/MIPS và ghi hành vi giống cách CIC đã ghi.

## Máy ảo đóng vai gì

Theo kiến trúc 3 tầng của Tâm (`docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md`) và
`docs/200lab/system-design/spec.md`, cùng một image OpenWrt (hệ điều hành của router) dùng cho 2 vai:

| Vai | Khi nào | Chạy gì trong máy ảo |
|---|---|---|
| **Máy biên (router/gateway)**, vai chính của đồ án | Demo T7: `replay_feeder.py` trên laptop đóng vai thiết bị IoT, gửi cửa sổ đặc trưng qua TCP | `detectord` (C) chấm điểm bằng mô hình rút gọn |
| Thiết bị IoT (giống CIC) | Chỉ khi cần thu thêm dữ liệu hoặc kiểm tra đặc trưng | Chương trình lành tính, ghi bằng `strace`, `sar`, `tshark` |

Máy biên thụ động không tự thu được `strace`/`sar` của thiết bị khác, nên mô hình dùng 2 nguồn này được ghi là
có thiết bị hỗ trợ (host-assisted); mô hình chỉ dùng `pcap` là phần máy biên tự quan sát được. Spec dùng ARM và
MIPSEL làm máy biên; x86 để thử nhanh, MIPS (big-endian) là tuỳ chọn.

## Có gì

```
emu/
├── setup_env.sh        # cài trên Linux / WSL2
├── setup_windows.ps1   # Windows: cài WSL2 + Ubuntu 24.04 rồi chạy setup_env.sh trong đó
├── run_vm.sh           # bật 1 máy ảo trên bản sao ổ đĩa: bash emu/run_vm.sh <ARCH> <prepare|tap|dump>
└── cic_images/         # image máy ảo gốc của CIC (4 kiến trúc, Apache-2.0), không sửa
```

Sau khi cài, script sinh thêm (không lên git): `vm/` (image đã giải nén), `toolchains/` (trình biên dịch
cho MIPS/MIPSEL), `run/` (dữ liệu các lần chạy), `env.sh`, `setup_env.log` và **`setup_summary.md`**.

## Cần làm

| Máy | Làm gì |
|---|---|
| Linux (Ubuntu) | `bash emu/setup_env.sh`, chọn **1** |
| Windows đã có WSL2 + Ubuntu | Mở Ubuntu, clone repo vào `~` (không để ở `/mnt/c`), `bash emu/setup_env.sh`, chọn **2** |
| Windows chưa có WSL2 | PowerShell: `powershell -ExecutionPolicy Bypass -File emu\setup_windows.ps1`, chọn **1** (kiểm tra máy), **2** (cài WSL2 + Ubuntu), **3** (cài môi trường trong Ubuntu) |

- Script hỏi trước mỗi lựa chọn và báo việc nào cần `sudo` / Administrator rồi mới xin quyền.
- Cần khoảng 2,5 GB trống và mạng để tải gói.
- Repo đang riêng tư: trên Windows chưa có repo thì tải `emu/setup_windows.ps1` từ trang GitHub (nút
  **Download raw file**); khi `git clone` trong Ubuntu, dùng Personal Access Token thay mật khẩu.

**Cài xong đọc `emu/setup_summary.md`**: cách biên dịch, bật từng máy ảo, ghi strace/sar/gói tin và cách
đọc các kết quả đó, viết riêng cho máy vừa cài.

## Cần biết

- **MIPS, MIPSEL** phải biên dịch bằng `$CC_MIPS`, `$CC_MIPSEL` (toolchain OpenWrt trong `emu/toolchains/`).
  Chip của 2 máy ảo này không có bộ tính số thực; gcc thường của Ubuntu sinh file báo `Illegal instruction`.
- Máy ảo ghi vào ổ đĩa khi chạy: luôn chạy trên bản sao trong `emu/run/` (`run_vm.sh` tự làm), bản gốc trong
  `emu/vm/` để chỉ đọc.
- Vai máy biên: firewall OpenWrt chặn cổng 9000 của `detectord`, phải mở riêng cổng này trong máy ảo
  (`setup_summary.md` mục 3.5). Đã thử trên ARM và MIPSEL.
- Thời gian đo trong QEMU **không phải** thời gian trên thiết bị thật; chỉ dùng để so sánh trên cùng máy.
- Máy ảo ra được Internet giống CIC. Chỉ chạy chương trình lành tính; ai chạy mẫu mã độc thật thì phải
  ngắt mạng máy ảo (bỏ bước NAT).

## Việc còn lại

| Việc | Ai / khi nào |
|---|---|
| Chạy `setup_windows.ps1` và `setup_env.sh` trên Windows + WSL2 thật lần đầu, báo lại lỗi nếu có | Người có máy Windows. Đã chạy thử trên Linux; Windows mới kiểm tra cú pháp |
| Thử Docker Desktop trên Windows (nếu nhóm dùng) | Chưa thử; Docker Engine trong WSL2 / Linux đã chạy được |
| Code chuyển `strace.log`, `sar.out`, pcap thành đặc trưng giống file parquet | Chỉ cần nếu muốn thu dữ liệu mới; CIC không công bố code này |

## Chi tiết kỹ thuật

Image và lệnh QEMU chính xác của CIC, quy trình thu dữ liệu 2 pha, kết quả chạy thử, so sánh các cách bắt gói,
rà soát 6 câu hỏi giả lập (vì sao không dùng Firmadyne/FirmAE...):
`docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md`.
