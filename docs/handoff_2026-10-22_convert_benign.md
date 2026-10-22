# Handoff 2026-10-22: viết `convert/` và `benign/` (Quang)

Nhánh `feature/realtime`, sau commit `bf0d197`. Hai thư mục `emu/sandbox/convert/` và `emu/sandbox/benign/` đang trống.
Phần chạy mẫu (`sandbox run`, worker CIC, mạng, realtime đọc RAM) đã có, xem `docs/handoff_2026-10-21_realtime.md`.

## Prompt (dán vào phiên mới)

```text
Repo Squad_3_IOT, nhánh feature/realtime. Viết 2 phần còn trống của emu/sandbox:

A. emu/sandbox/convert/ — biến log 1 lần chạy (runs/<chip>/<sha256>/: strace.log, sar.out, network.pcap)
   thành bảng cửa sổ giống hệt dataset/<chip>/{strace,sar,pcap}.parquet, để src/ dùng lại không sửa.
B. emu/sandbox/benign/ — sinh, build và chạy thử chương trình lành tính cho 4 chip giống cách CIC làm.

Đọc trước (theo thứ tự):
1. docs/research_notes/Phát hiện mã độc IoT bằng C/cic_sandbox_doi_chieu.md mục 8 (bảng "bài báo nói gì / làm
   thế nào trong script") và mục 3 (các con số dataset để đối chiếu).
2. docs/research_notes/Phát hiện mã độc IoT bằng C/theory_background.md Q1, phần "Bài báo".
3. emu/sandbox/README.md mục 2, 3, 4 (những điều KHÔNG được đổi), 5 (đầu ra phải khớp dataset).
4. docs/handoff_2026-10-22_convert_benign.md (file này): các điểm đã biết và tiêu chí xong.

Yêu cầu A (convert/):
- strace: cửa sổ trượt 20 syscall, bước 1, 19 dòng đầu là tổng tích luỹ 1→19; mỗi dòng đếm số lần mỗi syscall;
  bỏ thời điểm, tham số, mã trả về, thời gian. Xử lý dòng <unfinished ...>/<... resumed>, tín hiệu, dòng cuối bị
  cụt (kill -9). Tên cột Call_<tên> đúng tập cột của chip trong dataset; syscall lạ ghi riêng để xem, không thêm cột.
- sar: dùng sadf ghim bản do setup/build_sadf.sh build (11.6.0 cho ARM, 12.7.5 cho 3 chip kia), `sadf -j sar.out -- -A`,
  làm phẳng tên cột như dataset (cpu-load[0].usr, network.net-dev[1].rxpck...). Xem cli/sar_ram.py đang gọi sadf
  thế nào và tái dùng. So tập cột với dataset từng chip (ARM 463, MIPS/MIPSEL 394, x86 411).
- pcap: bài báo dùng pcap2csv của CICIoT2023, cửa sổ 10 gói (cửa sổ cuối thiếu vẫn giữ). Bắt đầu từ code đó, đối
  chiếu từng cột trong 42 cột của dataset; công thức nào không khớp thì ghi lại, không đoán.
- Luật bỏ lần chạy hỏng của bài báo: thiếu 1 trong 3 file; hoặc 5 dòng đầu strace.log có errno 38 (ENOSYS),
  "-1 EFAULT", "-1 EINTR". Ghi lý do bỏ vào run.json, không xoá log.
- Cột nhãn Hash, MalwareFamily, Arch như dataset (họ lấy từ outputs/results/hash_list.csv, lành tính = Benign).
- Một lệnh: `sandbox convert <sha256|--all>` ghi ~/sandbox_var/features/<chip>/{strace,sar,pcap}.parquet.
- Kiểm: viết test so bộ chuyển với chính dataset. Không có log gốc của CIC, nên kiểm bằng (a) log tự thu từ
  `sandbox selftest` (tập cột, kiểu dữ liệu, số dòng hợp lý) và (b) tính lại từ một file strace/pcap nhỏ dựng tay
  mà biết trước kết quả. Đo PSI/KS giữa bảng tự thu (lành tính) và dataset (Benign) từng chip, ghi kết quả.

Yêu cầu B (benign/):
- Làm theo bài báo (tr. 8): chương trình C thuần chạy trên OpenWrt, dùng gói có sẵn trong image của từng chip,
  vừa có lưu lượng mạng (IP nội bộ 172.50.0.1, 172.50.0.2, 192.168.1.1 và tên miền www.google.com, www.bing.com,
  example.com) vừa có hoạt động đĩa/CPU, bắt chước tác vụ IoT. Prompt gốc nằm trong theory_background.md Q1.
- Bài báo dùng GPT-4.1-mini, >3000 chương trình mỗi chip. Nếu dùng mô hình khác thì ghi rõ đó là khác biệt.
  Lưu mã nguồn + prompt + tên mô hình vào benign/ để tái lập.
- Build cho 4 chip: MIPS/MIPSEL dùng toolchain OpenWrt 24.10.8 malta (iot_emulation_kiem_chung.md mục 2.5, có
  SHA-256), x86 và ARM xem mục đó. Kiểm trong dataset xem lành tính của CIC là file tĩnh hay động (cửa sổ đầu
  của Benign có mmap/open thư viện ld-musl không) rồi build theo đúng kiểu đó.
- Chạy thử trong sandbox thật bằng `sandbox queue` + `sandbox run` (cả chế độ cô lập và --inetsim), bỏ chương trình
  chạy hỏng theo đúng luật lọc ở A.

Ràng buộc:
- Không sửa gì trong README mục 4 (image, lệnh QEMU, chuỗi lệnh trong máy IoT, mạng). Sửa worker/ thì ghi vào
  worker/CHANGES.md.
- Code Python dùng chung với src/ thì import từ src/, không chép.
- Dữ liệu chạy nằm ở ~/sandbox_var/, không đưa mẫu hay log lên git. PDF bài báo không đưa lên git.
- Ghi chép tiếng Việt, ngắn, theo văn phong các file hiện có. WORKLOG/JOURNAL ghi tên người là Quang.
- Commit nhỏ theo từng phần, push lên feature/realtime.
```

## Các điểm đã biết (để phiên mới khỏi tìm lại)

| Điểm | Ở đâu |
|---|---|
| Dataset có sẵn trong repo để đối chiếu: `dataset/<chip>/{strace,sar,pcap}.parquet`, mô tả cột `description.xlsx` | Gốc repo |
| Số cột `Call_*`: ARM 131, MIPS 127, MIPSEL 129, x86 132 (hợp 4 chip: 181) | `emu/sandbox/README.md` mục 5 |
| sadf ghim bản build sẵn ở `~/sandbox_var/tools/sadf-<ver>/`, giá trị trùng khít sadf trong máy IoT | `setup/build_sadf.sh`, handoff realtime mục 13 |
| README mục 5 còn ghi "sadf trong máy ảo": đã có sadf ghim bản phía Ubuntu, dùng cái đó và sửa câu này | `emu/sandbox/README.md` mục 5 |
| Tên card trong sar theo thứ tự: ARM `lo, eth1, br-lan, eth0`; MIPS/MIPSEL `lo, eth0, hwsim0, br-lan`; x86 `lo, eth0, br-lan` | README mục 4 dòng 3 |
| Dataset: trung vị cửa sổ strace mỗi mẫu (mã độc / lành tính): ARM 34/16, MIPS 4.613/822, MIPSEL 4.320/806, x86 2.779/693; cửa sổ pcap 27/37/53/35 | `cic_sandbox_doi_chieu.md` mục 3 |
| `ANALYSIS_DURATION` vẫn để 30 s, chưa hiệu chỉnh về ~120 s: số cửa sổ tự thu sẽ ít hơn dataset cho tới khi chỉnh | `worker/CHANGES.md` |
| Lành tính và mã độc trong dataset chạy ở 2 đợt khác nhau (01/2026 và 2025) | `cic_sandbox_doi_chieu.md` mục 3 |
| Mạng giả (`--inetsim`) làm pcap khác cả CIC lẫn chế độ cô lập: tách tập, không trộn | handoff realtime mục 6 |

## Tiêu chí xong

1. `sandbox convert` chạy trên log `sandbox selftest` của cả 4 chip, ra 3 parquet mỗi chip, tập cột nằm trong tập
   cột dataset của chip đó; `src/` đọc được không sửa (thử `src/data_loader.py` trên thư mục features).
2. Test bộ chuyển với file dựng tay chạy được bằng 1 lệnh, kết quả đúng.
3. Có bảng PSI/KS lành tính tự thu so với Benign của dataset, từng chip, ghi vào `emu/sandbox/convert/` kèm cấu hình
   lúc chạy (`ANALYSIS_DURATION`, cô lập hay mạng giả).
4. `benign/`: mã nguồn + prompt + script build 4 chip; ít nhất vài chương trình mỗi chip chạy qua `sandbox run` không
   bị luật lọc loại.
5. README mục 2 và 5 cập nhật; WORKLOG 1 dòng; JOURNAL ghi các quyết định (ví dụ công thức pcap nào không khớp).
