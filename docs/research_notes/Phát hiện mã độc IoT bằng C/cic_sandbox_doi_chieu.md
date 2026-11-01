# Đối chiếu sandbox CIC với môi trường của nhóm (hướng 4 thiết bị IoT + 1 máy biên)

Mục tiêu: dựng môi trường chạy tiến trình lành tính và mã độc trên 4 máy ảo IoT (ARM, MIPS, MIPSEL, x86), một máy
biên quan sát, sao cho số đo ra **giống dataset CIC-YNU-IoTMal 2026 nhất**. Ưu tiên VMware + QEMU, Docker là
phương án dự phòng.

Nguồn: bài báo CIC ([DOI 10.1016/j.is.2026.102722](https://doi.org/10.1016/j.is.2026.102722), đọc 2026-10-22, xem mục 8), repo [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox) commit `0ce8796`
(đọc toàn bộ 42 file), 4 image trong `emu/cic_images/`, và parquet trong `dataset/`. Ngày: 2026-10-21.
Ký hiệu như `iot_emulation_kiem_chung.md`: **[đọc từ file]**, **[đọc từ parquet]**, **[đã chạy thử]**, **[chưa kiểm chứng]**.

> **27/10:** cột "Repo nhóm hiện tại" (mục 4) và "Việc cần làm" (mục 7) là trạng thái 21/10, đã làm gần hết. Trạng thái
> hiện tại (QEMU 6.2 / tshark 3.6, mạng im lặng + responder, số máy theo chip, độ giống dataset):
> `docs/sandbox/05_compare_with_cic.md`. Mục 2–3 (CIC gồm gì, đọc từ dataset) vẫn đúng.

## 1. Kết luận ngắn

- Phần **sinh ra dữ liệu** của CIC chỉ nằm trong worker (`sandbox-worker/service/analysis.py` + `run.sh`).
  Manager + MongoDB chỉ là hàng đợi và kho kết quả, không ảnh hưởng số đo.
- Repo nhóm đã có: **đúng image** (SHA-256 khớp cả 4 file), **đúng lệnh QEMU**, **đúng lệnh strace/sar/tshark**.
  Còn thiếu: quy trình tự động 2 pha giống hệt worker, mạng bridge đúng kiểu CIC, thời lượng chạy đúng, bộ chuyển
  log → parquet, và các phép đo để hiệu chỉnh hiệu năng.
- **Giống 100% về kỹ thuật được** (cùng image, cùng lệnh, cùng phiên bản phần mềm máy chủ, cùng quy trình, cùng
  tham số). **Giống 100% về hiệu năng thì không bảo đảm được**: QEMU giả lập CPU bằng phần mềm (TCG), tốc độ phụ
  thuộc CPU máy chủ, mà CIC không công bố máy chủ. Cách làm đúng là **hiệu chỉnh** cho tới khi các chỉ số đo được
  ở mục 3 khớp với dataset, rồi kiểm phân bố (PSI/KS, `emu/sandbox/convert/compare.py`).
- Hai điều làm khác dataset mà không tránh được nếu giữ yêu cầu của lab: **mạng cô lập** (CIC mặc định có Internet)
  và **strace/sar theo thời gian thực** (CIC chỉ lấy log sau khi chạy xong). Chi tiết ở mục 5.

## 2. Sandbox CIC gồm gì **[đọc từ file]**

| Thành phần | Vai trò | Ảnh hưởng số đo? |
|---|---|---|
| `sandbox-manager` (FastAPI + MongoDB, `python:3.12-slim`) | Hàng đợi mẫu, phát mẫu cho worker, lưu zip kết quả | Không |
| `sandbox-worker` (`ubuntu:22.04`, `privileged`) | Tạo `tap0` + `br0`, chạy QEMU, điều khiển console bằng `pexpect`, chạy tshark | **Có, toàn bộ** |
| `server.py` trong worker | Máy ảo `curl` tải mẫu về và gửi `strace.log`, `sar.out` lên | Có (lưu lượng tải mẫu đi qua `tap0`) |
| `docker-compose.yml` | Mạng `sandboxnet` 192.168.60.0/24, gateway .1, worker-1 = .2 | Có (địa chỉ IP, cách nối mạng) |

Quy trình mỗi mẫu (worker, `analysis.py`):

1. Giải nén **image mới** từ `image.zip` cho từng mẫu (máy ảo luôn sạch). Không chạy `e2fsck`.
2. Pha 1: boot, chờ `Please press Enter...` rồi chờ dòng mạng sẵn sàng (`entered forwarding state`, ARM là
   `br-lan: link becomes ready`). Đặt IP = IP worker + 1, gateway `.1`, DNS `8.8.8.8`.
3. `cd /` (trừ ARM), `cp /usr/bin/curl /tmp/c`, `ifconfig`, tải mẫu về `./exec` bằng curl từ worker, `chmod +x`.
4. Bật `tshark -i tap0 -w network.pcap` trên worker, `sar -o sar.out 1` trong máy ảo, rồi
   `strace -f -tt -T -y -yy -s 2048 -o /strace.log ./exec`.
5. Chờ `ANALYSIS_DURATION` (mặc định 30 s), dừng tshark, `kill -9` strace rồi sar, chờ `POST_ANALYSIS_WAIT` (30 s),
   **ngắt QEMU bằng SIGINT** (không poweroff).
6. Pha 2: boot lại cùng ổ đĩa, đặt mạng, chờ thêm `exfiltrate_wait` (MIPS/MIPSEL/x86: 10 s), `curl` gửi log lên.
7. Mỗi worker chỉ chạy 1 mẫu một lúc (file khoá). Muốn song song thì thêm container worker.

Mạng (`run.sh`): `tunctl -t tap0`, tạo `br0` gồm `tap0` và card `eth0` của container, chuyển IP của container sang
`br0`. Máy ảo nằm **cùng lớp mạng** với container (bridge, không NAT riêng); ra Internet qua NAT của Docker.
`ALLOW_VM_INTERNET=false` thì thêm 2 luật `iptables FORWARD`: chỉ cho `tap0` nói chuyện với IP worker.

Lưu ý: README CIC ghi subnet `192.168.40.0/24`, còn `docker-compose.yml` dùng `192.168.60.0/24`. Code công bố là
commit "Added the latest codebase" ngày **2026-03-23**, sau khi CIC đã chạy xong mọi mẫu (mục 3), nên có thể khác
bản đã dùng lúc ghi dataset.

## 3. Những gì đọc được từ dataset về cách CIC đã chạy **[đọc từ parquet]**

Tính từ cột `timestamp` của `sar.parquet` (mỗi hash: thời điểm đầu, cuối, số dòng), cả 4 chip, 19.586 hash.

**Thời lượng chạy ~120 s, không phải 30 s.** Khoảng thời gian sar ghi được (trung vị):

| Chip | Số dòng sar | Khoảng thời gian (s) | Số giây thiếu dòng |
|---|---|---|---|
| ARM | 119 | 119 | 0 |
| MIPS | 95 | 121 | 24 |
| MIPSEL | 98 | 120 | 21 |
| x86 | 120 | 120 | 0 |

Với code công bố, sar chạy từ trước strace tới sau khi tắt tshark, nên khoảng thời gian sar ≈ `ANALYSIS_DURATION`
+ vài giây. Khoảng 120 s nghĩa là lúc ghi dataset **`ANALYSIS_DURATION` khoảng 110–115 s** (cần chạy thử để chốt).
MIPS/MIPSEL thiếu ~22 dòng trong 120 s, chưa rõ nguyên nhân (máy ảo chậm làm sar trễ nhịp, hoặc dòng bị bỏ khi xử
lý). Đây là một "dấu vân tay" hiệu năng dùng để hiệu chỉnh.

**Lành tính và mã độc chạy ở hai đợt khác nhau, cách nhau nhiều tháng.**

| Chip | Mã độc | Lành tính |
|---|---|---|
| ARM | 04/2025, 06/2025 (và 3 mẫu 12/2025) | 01/2026 |
| MIPS | 06/2025 | 01/2026 |
| MIPSEL | 06/2025, 09/2025 (đợt 09 gần như toàn `Unknown`) | 01/2026 |
| x86 | 06/2025 | 01/2026 |

Nghĩa là mọi khác biệt về điều kiện chạy giữa 2 đợt (phiên bản code, tải máy chủ, mạng) đều trùng với nhãn
lành tính / mã độc. Mô hình train trên dataset có thể đã học một phần sự khác biệt này. Khi nhóm tự chạy cả hai loại
trong cùng điều kiện, số đo có thể lệch dataset ở đúng những đặc trưng đó. Kiểm tra sơ bộ: RAM lúc bắt đầu
(`memory.memfree`, `memused`, `cached`) gần như trùng nhau giữa 2 đợt ở cả 4 chip, nên trạng thái máy ảo không đổi.
Số tiến trình mới mỗi giây (`proc`) ở giây đầu thì khác (x86: lành tính 44, mã độc 12), có thể do chính chương trình.

**CIC chạy song song nhiều máy ảo, mỗi đợt một chip.** Tính số mẫu chạy chồng thời gian (trọng số theo thời gian):

| Chip | Song song (trung vị) | Tối đa | Khoảng cách giữa 2 lần bắt đầu (trung vị) |
|---|---|---|---|
| ARM | 2 | 7 | 60 s |
| MIPS | 3 | 10 | 24 s |
| MIPSEL | 3 | 10 | 25 s |
| x86 | 3 | 10 | 27 s |

Chỉ 2 trên 23 ngày chạy có hơn 1 chip. Vậy lúc ghi dataset, máy chủ thường gánh khoảng 3 máy ảo QEMU cùng chip.

**Các chỉ số khác để hiệu chỉnh** (trung vị mỗi hash):

| Chip | Cửa sổ strace, mã độc | Cửa sổ strace, lành tính | Cửa sổ pcap | `IAT` |
|---|---|---|---|---|
| ARM | 34 | 16 | 27 | 0,0244 |
| MIPS | 4.613 | 822 | 37 | 0,0192 |
| MIPSEL | 4.320 | 806 | 53 | 0,0179 |
| x86 | 2.779 | 693 | 35 | 0,0539 |

ARM chỉ có vài chục cửa sổ strace mỗi mẫu (khoảng 50 syscall), ít hơn các chip khác cả trăm lần. Có thể do image ARM
khác hẳn (OpenWrt 18.06, strace 4.22) hoặc do quy trình trên ARM (không `cd /`). Phải tái hiện được con số này thì
mới gọi là giống. Đây cũng có thể là lý do mô hình test trên ARM chỉ đạt F1 0,28.

## 4. Đối chiếu từng mục: repo nhóm và CIC

| Mục | CIC | Repo nhóm hiện tại | Trạng thái |
|---|---|---|---|
| Image 4 chip | `sandbox-worker/<ARCH>/image.zip` | `emu/cic_images/`, SHA-256 trùng cả 4 **[đã kiểm]** | Giống |
| Lệnh QEMU | `ARCH_CONFIGS` | `run_vm.sh tap --print` in đúng lệnh | Giống |
| Hệ điều hành máy chủ | Ubuntu 22.04: QEMU 6.2, tshark 3.6, sysstat 12.5.2 | `setup_env.sh` nhắm Ubuntu 24.04: QEMU 8.2.2 | **Khác**, dùng Ubuntu 22.04 trong VMware |
| Gói máy chủ | `qemu-system-*`, `tshark`, `sysstat`, `uml-utilities`, `iptables`, `file`, `pexpect` | Thiếu `sysstat`, `uml-utilities`, `pexpect` | Thiếu |
| Image mới cho mỗi mẫu | Giải nén zip mỗi lần | `prepare` tạo bản sao mới | Giống, nhưng bỏ `e2fsck` ở chế độ thu dữ liệu (CIC không chạy) |
| Mạng | `br0` = `tap0` + `eth0`, máy ảo cùng subnet, gateway `.1`, DNS `8.8.8.8` | `tap0` có IP riêng + NAT (định tuyến, không bridge) | **Khác**: thêm 1 bước định tuyến, ảnh hưởng `Time_To_Live` và ARP |
| Tải mẫu vào máy ảo | `curl` từ `server.py` qua `tap0` | Chưa có | Thiếu |
| strace / sar / tshark | Lệnh ở mục 2 | `setup_summary.md` mục 4: đúng lệnh | Giống (chạy tay) |
| Thời lượng | ~120 s theo dataset (code ghi 30) | Chưa đặt | Thiếu, phải hiệu chỉnh |
| Kết thúc pha 1 | `kill -9` strace/sar, chờ 30 s, SIGINT QEMU | Tắt bằng `poweroff` | **Khác** |
| Lấy log ra | Pha 2: boot lại, `curl` lên worker | `debugfs dump` sau khi tắt | Khác cách, nội dung file như nhau nếu pha 1 giống |
| Tự động hoá | `poller.py` + `pexpect`, 1 mẫu/worker | `run_vm.sh` chạy tay | Thiếu |
| Song song | Nhiều worker, mỗi worker 1 `tap0` riêng | 1 máy ảo mỗi lúc | Thiếu |
| `sar.out` → bảng | Có lẽ `sadf -j`, làm phẳng tên cột (`cpu-load[0].usr`) | Chưa có | Thiếu. sysstat trong máy ảo: ARM **11.6.0**, 3 chip kia **12.7.5** **[đọc từ file]**, `sadf` phải đọc được đúng định dạng của từng bản |
| Log → parquet (cửa sổ 20 syscall, 10 gói) | Code không công bố; bài báo mô tả cách làm (mục 8) | Chưa có | Thiếu |
| Mẫu lành tính | Do GPT-4.1-mini sinh, chưa công bố code; prompt có trong bài (mục 8) | Chưa có | Thiếu |

Thông tin thêm trong image **[đọc từ file]**: cả 4 image bật sẵn NTP client (`sysntpd`), nên mỗi lần boot máy ảo tự
hỏi DNS và NTP. Lưu lượng này nằm trong pcap của mọi mẫu, lành tính lẫn mã độc. Mạng cô lập vẫn có các gói hỏi đi,
chỉ thiếu gói trả lời.

## 5. Giống 100% được gì, không được gì

| Khía cạnh | Giống 100% được? | Cách làm |
|---|---|---|
| Image, kernel, phần mềm trong máy ảo | Được | Dùng nguyên image CIC, không sửa |
| Lệnh QEMU, thiết bị ảo, RAM | Được | Dùng nguyên `ARCH_CONFIGS` |
| Phần mềm máy chủ | Được | Ubuntu 22.04 + đúng danh sách gói trong Dockerfile worker |
| Quy trình 2 pha, lệnh trong máy ảo, thứ tự dừng | Được | Dùng lại `analysis.py` của CIC (Apache-2.0), chỉ thay phần lấy mẫu từ manager |
| Kiểu mạng, IP, gateway, DNS | Được | Dựng lại `br0` như `run.sh` trong network namespace (mục 6) |
| Thời lượng | Gần đúng | Hiệu chỉnh `ANALYSIS_DURATION` tới khi sar ra ~120 s |
| Tốc độ CPU giả lập (ảnh hưởng `IAT`, `Rate`, % CPU, ngắt, số syscall trong 120 s) | **Không bảo đảm** | Hiệu chỉnh: số máy ảo chạy song song, số vCPU của VMware, so các chỉ số ở mục 3 |
| Phản hồi từ Internet (C2, DNS, NTP) | **Không**, nếu lab bắt cô lập | Chấp nhận lệch, hoặc dựng dịch vụ giả (DNS/HTTP giả) nhưng cách này cũng lệch theo kiểu khác |
| strace/sar theo thời gian thực | **Không**, nếu muốn giống hệt | CIC chỉ đọc log sau pha 2. Gửi log ra trong lúc chạy làm thêm tiến trình (và có thể thêm gói tin) trong máy ảo |
| Điều kiện 2 đợt (lành tính 01/2026, mã độc 2025) | Không biết đủ để tái hiện | Chạy cả hai trong cùng điều kiện và ghi rõ đây là khác biệt so với dataset |

Đề xuất cho máy biên: **pcap theo thời gian thực** (đọc gói trên `tap` của từng máy ảo, không đổi gì trong máy ảo).
**strace/sar chấm ngay khi mỗi mẫu chạy xong** (chậm khoảng 3 phút sau khi mẫu bắt đầu), để giữ nguyên quy trình CIC.
Nếu GVHD bắt buộc strace/sar real-time thì làm thêm chế độ thứ hai và đo độ lệch giữa hai chế độ trên cùng mẫu lành tính.

## 6. Kiến trúc đề xuất

**Ưu tiên: VMware + QEMU, không Docker.** Một máy ảo VMware Ubuntu 22.04 làm máy chủ và máy biên.

```
VMware Ubuntu 22.04 (Host-only / LAN Segment, không NAT ra ngoài)
├── netns w-arm    : tap0 + br0 (192.168.60.2) ── QEMU ARM    (192.168.60.3)  ← strace, sar trong máy ảo
├── netns w-mips   : tap0 + br0 (192.168.61.2) ── QEMU MIPS   (192.168.61.3)
├── netns w-mipsel : tap0 + br0 (192.168.62.2) ── QEMU MIPSEL (192.168.62.3)
├── netns w-x86    : tap0 + br0 (192.168.63.2) ── QEMU x86    (192.168.63.3)
│      mỗi netns chạy: server.py + analysis.py của CIC + tshark -i tap0
└── máy biên: đọc pcap từng netns theo thời gian thực, nhận strace.log / sar.out sau pha 2,
              trích xuất đặc trưng → mô hình → nhãn + cờ lệch phân bố
```

- **Network namespace thay cho container.** Code CIC luôn dùng tên `tap0` và cần IP worker cố định. Mỗi namespace
  có `tap0`, `br0` riêng y như một container, nên chạy được 4 worker cùng lúc mà không sửa code CIC. Các máy ảo
  không thấy nhau, khác với CIC (máy ảo trên `sandboxnet` thấy được nhau), nhưng giống trường hợp mỗi mẫu chạy một
  mình trên `tap0` như trong dataset.
- Gateway `.1` trong mỗi namespace là đầu bên kia của một cặp `veth`, nối về máy chủ. Muốn cô lập thì đặt đúng 2
  luật `iptables` của `ALLOW_VM_INTERNET=false`.
- Phân công: chạy song song 4 chip (mỗi chip 1 máy ảo) cho tải máy chủ ~4 QEMU, gần mức ~3 của CIC. Nếu chỉ số hiệu
  năng lệch thì đổi sang chạy theo đợt từng chip như CIC.
- VMware: bật đủ vCPU (khuyến nghị ≥ 4) và RAM ≥ 8 GB. Không cần nested virtualization vì QEMU dùng TCG.

**Dự phòng: Docker trong VMware.** Chạy nguyên `docker compose` của CIC với 4 worker và `ALLOW_VM_INTERNET=false`.
Giống CIC nhất về mặt code, nhưng phải sửa Dockerfile: Ubuntu 24.04 cài `--no-install-recommends` bị thiếu ROM của
QEMU (đã gặp, `iot_emulation_kiem_chung.md` Q5). Image `ubuntu:22.04` như CIC thì cần thử lại.

## 7. Việc cần làm (theo thứ tự)

| # | Việc | Kết quả mong muốn |
|---|---|---|
| 1 | Dựng VMware Ubuntu 22.04, cài đúng gói của Dockerfile worker | QEMU 6.2, tshark 3.6, sysstat 12.5.2 |
| 2 | Script tạo 4 network namespace theo `run.sh` | Mỗi namespace có `tap0`/`br0`, máy ảo ping được `.1`, không ra ngoài |
| 3 | Chạy `analysis.py` của CIC trong namespace với 1 chương trình lành tính | Ra đủ `strace.log`, `sar.out`, `network.pcap`, `qemu.log` |
| 4 | Hiệu chỉnh `ANALYSIS_DURATION` và số máy ảo song song | sar ~120 s; MIPS/MIPSEL thiếu ~20 dòng; ARM/x86 không thiếu |
| 5 | Tìm vì sao strace ARM chỉ ~50 syscall | Tái hiện được, hoặc hiểu được nguyên nhân |
| 6 | Bộ chuyển `sar.out` → bảng (sadf cho sysstat 11.6.0 và 12.7.5) | Tên cột trùng `sar.parquet` |
| 7 | Bộ chuyển strace/pcap → cửa sổ (20 syscall, 10 gói) | Chạy trên dữ liệu tự thu, kiểm phân bố bằng PSI/KS |
| 8 | Máy biên: pcap real-time, strace/sar sau pha 2 | Chấm theo cửa sổ, kết luận theo hash |

## 8. Bài báo CIC: những gì dùng được khi viết script **[đọc từ bài báo]**

Dadkhah và cộng sự, *Information Systems* 140 (2026) 102722. PDF không đưa lên git (bản quyền Elsevier); số trang theo PDF.
Tóm tắt đầy đủ: `theory_background.md` Q1.

| Việc | Bài báo nói | Code CIC / dataset | Làm thế nào trong script |
|---|---|---|---|
| Tải mẫu vào máy IoT | `wget` (tr. 7) | `curl` | Theo code (`analysis.py`), bài viết chưa khớp |
| Bắt gói | `tcpdump` (Algorithm 1, tr. 10), nhưng `Tshark` ở tr. 7 | `tshark -i tap0` | Theo code |
| Bỏ lần chạy hỏng (tr. 8, mục 3.4.1) | Thiếu 1 trong 3 file thì bỏ. 5 dòng đầu `strace.log` có errno 38 (ENOSYS), `-1 EFAULT` hoặc `-1 EINTR` thì bỏ | — | `convert/` áp dụng đúng luật này để tập tự thu bị lọc giống dataset; ghi lý do bỏ vào `run.json` |
| Cửa sổ strace (tr. 9) | Trượt 20 syscall, đếm số lần mỗi syscall trong 20 lần gọi gần nhất; bỏ thời điểm, tham số, mã trả về, thời gian | Cột `Call_*`, 19 dòng đầu tổng 1→19 | Chỉ cần tên syscall mỗi dòng; `-T`/`-tt` không đi vào đặc trưng |
| Cửa sổ pcap (tr. 9) | Công cụ `pcap2csv` của CICIoT2023 (Neto và cộng sự, *Sensors* 2023), cửa sổ 10 gói, thêm 36 đặc trưng | 42 cột giống nhau ở 4 chip | Bắt đầu từ code `pcap2csv` của CICIoT2023, rồi đối chiếu từng cột với dataset |
| Nhãn (tr. 9) | Họ tra trên MalwareBazaar; lành tính gán `Benign` | `MalwareFamily` | Như `outputs/results/hash_list.csv` |
| Mẫu lành tính (tr. 8) | GPT-4.1-mini, C thuần, toolchain OpenWrt từng chip, >3.000 chương trình mỗi chip. Prompt: gửi lưu lượng tới IP nội bộ (172.50.0.1, 172.50.0.2, 192.168.1.1) và tên miền ngoài (www.google.com, www.bing.com, example.com), có hoạt động đĩa, chỉ dùng gói có sẵn trong firmware | Không công bố | `benign/` theo đúng prompt này. Các IP nội bộ nằm ngoài subnet sandbox nên gói đi ra gateway `.1`: có trả lời khi `--inetsim`, không có khi cô lập |
| Lọc chip (tr. 5) | `file` + `elftools` đọc header ELF, chỉ giữ ARM, MIPS, MIPSEL, x86-32 | — | `sandbox queue` đã nhận chip bằng `file` |

Bài **không** ghi: thời lượng chạy (dataset cho thấy ~120 s, mục 3), cấu hình máy chủ, số máy ảo song song, lý do ARM
dùng OpenWrt 18.06. Bài cũng không chạy thử trên thiết bị thật, nên không có số đo độ lệch giữa giả lập và phần cứng.
