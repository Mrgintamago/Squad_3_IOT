# emu/edge_openwrt/ — Thiết bị biên giả lập (OpenWrt trên QEMU), demo phát lại đặc trưng

> Hướng mới (4 thiết bị IoT giả lập + 1 máy biên, làm giống sandbox CIC): xem `emu/sandbox/README.md`.
> File này mô tả hướng cũ.

## Tổng quan setup môi trường

**Thiết bị biên.** Mô hình ML chạy trên máy ảo (yêu cầu GVHD), máy ảo đóng vai thiết bị biên (đề xuất của Tâm,
`docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md`): một máy ảo OpenWrt (hệ điều hành router) trên QEMU. Máy ảo dùng đúng image mà CIC đã dùng để tạo dataset CIC-YNU-IoTMal 2026 (`cic_images/`, mỗi chip một
image: ARM, MIPS, MIPSEL, x86; thiết bị biên chính là ARM). Laptop đóng vai thiết bị IoT và máy chủ: `replay_feeder.py` phát lại các cửa sổ
đặc trưng từ `dataset/*.parquet` qua TCP cổng 9000, thiết bị biên chấm điểm và trả kết quả về. Thiết bị biên thụ
động không tự thu được `strace`/`sar` của thiết bị khác, nên mô hình dùng 2 nguồn này được ghi là có thiết bị hỗ
trợ (host-assisted). Thiết kế chi tiết: `docs/200lab/system-design/spec.md`.

**Dùng Python.** Đề tài chỉ dùng Python, không dùng C/C++/C# (yêu cầu GVHD). Trong máy ảo, mô hình chạy bằng Python của OpenWrt (ARM: 3.6; MIPS,
MIPSEL, x86: 3.11). Python này chỉ có thư viện chuẩn, không có numpy hay lightgbm, nên mô hình LightGBM được xuất
sang mã Python thuần (ví dụ `m2cgen.export_to_python`). Đã chạy thử trên ARM và MIPSEL với mô hình 100 cây, 50 đặc
trưng: kết quả khớp với laptop, khoảng 1 ms mỗi cửa sổ, dưới 20 MB RAM. MIPS và x86 chưa chạy thử Python.

**Giống dataset.** Image OpenWrt là file gốc của CIC (kiểm tra SHA-256), lệnh QEMU trùng với lệnh CIC, và dữ liệu
đưa vào thiết bị biên lấy trực tiếp từ parquet của dataset. Phần thu dữ liệu theo cách CIC (mục "Thu dữ liệu giống
CIC" bên dưới) dùng thêm mạng tap như sandbox CIC và đúng các lệnh `strace`, `sar`, `tshark` của CIC.

Thời gian đo trong QEMU **không phải** thời gian trên thiết bị thật; chỉ dùng để so sánh trên cùng laptop.

## Có gì

```
emu/
├── cic_images/         # image máy ảo gốc của CIC (4 chip, Apache-2.0), không sửa; dùng chung với emu/sandbox/
└── edge_openwrt/
    ├── setup_env.sh    # cài trên Linux (hoặc WSL2 có sẵn)
    └── run_vm.sh       # tạo bản sao ổ đĩa và bật 1 máy ảo
```

`setup_windows.ps1` (cài WSL2 + Ubuntu trên Windows) đã bỏ ngày 2026-10-21 vì nhóm chốt không dùng WSL. Trên Windows,
chạy 2 script này trong máy ảo VMware Ubuntu (cùng máy với `emu/sandbox/`). Bản cũ còn trong lịch sử git
(`git show 08ffada:emu/setup_windows.ps1`).

Sau khi cài, script sinh thêm trong `emu/edge_openwrt/` (không lên git): `vm/` (image đã giải nén), `pkgs/` (gói Python của OpenWrt cho
máy ảo), `run/` (bản sao ổ đĩa của các lần chạy), `setup_env.log` và **`setup_summary.md`**.

## Cài đặt

| Máy | Làm gì |
|---|---|
| Linux (Ubuntu) | `bash emu/edge_openwrt/setup_env.sh`, chọn **1** |
| Windows đã có WSL2 + Ubuntu | Mở Ubuntu, clone repo vào `~` (không để ở `/mnt/c`), `bash emu/edge_openwrt/setup_env.sh`, chọn **2** |
| Windows chưa có WSL2 | Dùng máy ảo VMware Ubuntu của `emu/sandbox/` (README mục 10), rồi chạy như dòng Linux |

- Script hỏi cài máy ảo nào. ARM là thiết bị biên chính (mặc định có); MIPSEL, MIPS, x86 là mở rộng để so sánh
  nhiều chip (mặc định không). Bỏ qua câu hỏi hoặc cài thêm sau: `bash emu/edge_openwrt/setup_env.sh --archs MIPSEL`.
- Script hỏi trước mỗi lựa chọn và báo việc nào cần `sudo` / Administrator rồi mới xin quyền.
- Cần khoảng 0,6 GB trống cho ARM (mỗi máy ảo mở rộng thêm khoảng 0,15 GB), và mạng để tải gói.
- Repo đang riêng tư: khi `git clone` trong Ubuntu, dùng Personal Access Token thay mật khẩu.

**Cài xong đọc `emu/edge_openwrt/setup_summary.md`**: các lệnh viết riêng cho máy vừa cài.

## Chạy mô hình trên thiết bị biên

```bash
bash emu/edge_openwrt/run_vm.sh ARM prepare-edge                          # 1 lần: bản sao ổ đĩa làm thiết bị biên
bash emu/edge_openwrt/run_vm.sh ARM up                                    # bật chạy nền, chờ sẵn sàng (~45 giây)
bash emu/edge_openwrt/run_vm.sh ARM push edge/detector.py edge/model.py   # chép code vào máy ảo, không cần tắt máy
bash emu/edge_openwrt/run_vm.sh ARM restart                               # chạy lại detector.py, chờ cổng 9000 mở
bash emu/edge_openwrt/run_vm.sh ARM down                                  # tắt máy ảo
```

Vòng thử ý tưởng: sửa code → `push` → `restart` → chạy feeder. Laptop kết nối tới `127.0.0.1:9000`.

- `prepare-edge` thêm gói Python, mở cổng 22 và 9000 trên firewall OpenWrt, và cho máy ảo khi bật tự cài Python
  (lần đầu) và tự chạy `/root/edge/detector.py` nếu đã có. Không còn phải gõ lệnh trong máy ảo.
- Console máy ảo ghi vào `emu/edge_openwrt/run/<ARCH>/console.log`. Vào máy ảo: `bash emu/edge_openwrt/run_vm.sh ARM ssh`.
- Trên laptop chỉ mở `127.0.0.1:9000` và `127.0.0.1:2222` (SSH, root không mật khẩu), nên mỗi lúc 1 máy ảo.
- `run_vm.sh` luôn chạy máy ảo trên bản sao ổ đĩa trong `emu/edge_openwrt/run/`; bản gốc trong `emu/edge_openwrt/vm/` để chỉ đọc.
- Đã chạy thử trọn vòng trên ARM và MIPSEL. Windows: chạy y hệt trong Ubuntu của WSL2.

## Thu dữ liệu giống CIC (dùng nếu muốn thu thêm dữ liệu)

Đề tài không bắt buộc phần này. Phần này dựng lại đúng cách CIC đã ghi dataset: chạy một chương trình trong máy
ảo, ghi hành vi bằng `strace`, `sar`, `tshark`. Để dữ liệu đối chiếu được với dataset, dùng bản sao từ `prepare`
(nguyên trạng image CIC, không có Python) và mạng tap (card `tap0` + NAT trên laptop như sandbox CIC, cần sudo):

```bash
bash emu/edge_openwrt/run_vm.sh ARM prepare           # bản sao ổ đĩa nguyên trạng image CIC
bash emu/edge_openwrt/run_vm.sh ARM tap               # bật máy ảo với mạng tap (tạo tap0 trước)
bash emu/edge_openwrt/run_vm.sh ARM tap --print       # in lệnh QEMU đầy đủ, trùng với lệnh CIC
```

Cách tạo `tap0`, các lệnh ghi và cách đọc `strace.log`, `sar.out`, gói tin: `setup_summary.md` mục 4.

Máy ảo ra được Internet giống CIC. Chỉ chạy chương trình lành tính; ai chạy mẫu mã độc thật thì phải ngắt mạng
máy ảo (bỏ bước NAT).

## Việc còn lại

| Việc | Ai / khi nào |
|---|---|
| Viết `detector.py`, `replay_feeder.py` và bước xuất mô hình sang Python thuần | Theo spec |
| Chạy `setup_env.sh` trong máy ảo VMware Ubuntu (đường dẫn mới `emu/edge_openwrt/`), báo lại lỗi nếu có | Người có máy Windows. Đã chạy thử trên Linux |
| Thử Docker Desktop trên Windows (nếu nhóm dùng) | Chưa thử; Docker Engine trong WSL2 / Linux đã chạy được |
| Chạy thử Python trên MIPS và x86 | Khi cần dùng 2 máy ảo này |
| Code chuyển `strace.log`, `sar.out`, pcap thành đặc trưng giống file parquet | Chỉ cần nếu muốn thu dữ liệu mới; CIC không công bố code này |

## Chi tiết kỹ thuật

Image và lệnh QEMU chính xác của CIC, quy trình thu dữ liệu 2 pha, kết quả chạy thử, so sánh các cách bắt gói,
rà soát 6 câu hỏi giả lập (vì sao không dùng Firmadyne/FirmAE...):
`docs/research_notes/Phát hiện mã độc IoT bằng C/iot_emulation_kiem_chung.md`.
