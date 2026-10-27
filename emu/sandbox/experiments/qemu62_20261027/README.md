# QEMU 6.2 (gói của Ubuntu 22.04, như worker CIC) vs QEMU 8.2 (gói của Ubuntu 24.04) — A/B 27/10

Chốt (grilling 27/10): đưa phần mềm máy chủ về bản của CIC là ưu tiên 1, đo A/B trước khi sửa script.

## Cách dựng (không sửa repo)

- Máy chủ Ubuntu **không đổi** (24.04, kernel lúc đó 6.8, nay 7.0.0-28 HWE; mạng / netns / iptables giữ nguyên). Chỉ thay **bản QEMU**: CIC chạy
  QEMU trong container `ubuntu:22.04`, nên lấy đúng gói QEMU 6.2 của 22.04 kèm thư viện nó cần, đặt riêng ở
  `/opt/jammy` (debootstrap làm chỗ cài gói, 1,8 GB sau khi thêm tshark; cắm NAT tạm rồi rút), cài `qemu-system-{arm,mips,x86}` + `qemu-system-data ipxe-qemu seabios`:
  QEMU `1:6.2+dfsg-2ubuntu6.31`, glibc 2.35.
- QEMU / tshark chạy bằng user thường (không `chroot` được) → chép `qemu-system-*` sang `/opt/jammy-qemu/bin`,
  `patchelf` trình nạp + RPATH vào `/opt/jammy` (kiểm: 0 thư viện ngoài jammy). Lệnh bọc `/opt/jammy-qemu/wrap/*`
  thêm `-L` ROM 22.04 + `QEMU_MODULE_DIR`; `sudo /opt/jammy-qemu/switch.sh on|off` đặt / gỡ liên kết trong
  `/usr/local/bin` (đứng trước `/usr/bin` trong PATH của worker). Tên tiến trình vẫn `qemu-system-*`.
- Lỗi gặp: `/opt/jammy/lib64/ld-linux-x86-64.so.2` là liên kết tuyệt đối → trỏ về `ld.so` của 24.04 (glibc 2.39)
  → segfault / stack smashing; phải trỏ thẳng `/opt/jammy/usr/lib/x86_64-linux-gnu/ld-linux-x86-64.so.2`.
- Kiểm: `sandbox check` đạt hết ("QEMU 6.2.0, đủ ROM card mạng"); selftest 4 chip đạt; `run.json` `provenance.qemu`
  ghi 6.2.0. tshark giữ 4.2.2 (đổi 1 thứ mỗi lượt).

## A/B (`run_ab.sh`, cùng 20 hash `hashes10.txt`, cùng cấu hình R1 / R3, chỉ đổi QEMU)

A1 = R1 (ARM 2 máy / 60 s + MIPS 3 máy, im lặng), A3 = R3 (MIPS 1 máy). 40/40 lượt đạt. Số đầy đủ: `report_ab.md`
(chỉ số cũ), `dist_ab.md` (KS-D / Wasserstein từng đặc trưng, nhiễu nền dataset cố định theo chip, 10 lần).

| Chip / máy | QEMU | strace cửa sổ sb/ds | trong 0,8–1,25 | KS-D TB strace / sar / pcap | đặc trưng ✅ (≤ nền) strace / sar / pcap |
|---|---|---|---|---|---|
| ARM 2 máy | 8.2 | 1,00 | 90 % | 0,017 / 0,145 / 0,295 | 13/15 · 8/12 · 5/18 |
| ARM 2 máy | 6.2 | 1,00 | 90 % | 0,024 / 0,144 / 0,315 | 13/15 · 9/12 · 3/18 |
| MIPS 3 máy | 8.2 | 0,83 | 40 % | 0,062 / 0,345 / 0,262 | 13/15 · 3/13 · 2/18 |
| MIPS 3 máy | 6.2 | 0,85 | 50 % | 0,046 / 0,299 / 0,264 | 14/15 · 4/13 · 2/18 |
| MIPS 1 máy | 8.2 | 1,00 | 80 % | 0,025 / 0,276 / 0,277 | 15/15 · 4/13 · 1/18 |
| MIPS 1 máy | 6.2 | 1,02 | 60 % | 0,026 / 0,236 / 0,284 | 15/15 · 5/13 · 1/18 |

## Kết luận

- **Bản QEMU ảnh hưởng nhỏ.** strace / pcap gần như không đổi; sar MIPS gần dataset hơn ~13–15 % với 6.2
  (KS-D 0,345 → 0,299; 0,276 → 0,236); strace ARM nhích xa hơn chút (0,017 → 0,024, vẫn dưới nền). → Giữ 6.2 cho giống
  CIC (không tốn hiệu năng), nhưng không phải nguồn lệch chính.
- **strace đã khớp** (mọi chip / cấu hình: syscall nằm trong mức nhiễu nền, trừ vài cái ⚠️).
- **Còn lệch:** pcap gần hết đặc trưng (cờ RST / ACK, TTL, DNS, ICMP, IAT, Rate) và sar mạng (`net-dev` rx / tx) —
  đúng phần "Internet trả lời" (responder k). sar MIPS còn `proc` / `cswch` / `paging.fault` lệch — chưa rõ (tải máy
  CIC? lưu lượng nhận gây ngắt?), xem lại sau (k).
- Giới hạn: 10 hash / chip; nền dùng hash khác (rộng hơn nền "cùng hash chạy lại").

## Trạng thái

QEMU 6.2 đang BẬT trên Ubuntu (`switch.sh on`). Tập convert gộp (`features/_silent+hw8x2`…) chưa tách theo bản QEMU:
A1 nằm chung tập với R1 (features từng lượt vẫn riêng). Sửa vĩnh viễn khi chốt sửa script.

## tshark 3.6 (27/10 12:00)

Cài `tshark` 3.6.2-2 của Ubuntu 22.04 vào `/opt/jammy` (NAT tạm rồi rút); `tshark` + `dumpcap` chép cùng thư mục
`/opt/jammy-qemu/bin` (tshark tìm dumpcap cạnh nó), patchelf như QEMU, `dumpcap` nhóm `wireshark` + `cap_net_admin,
cap_net_raw=eip` như bản máy chủ; `switch.sh on|off` bật / tắt cả QEMU lẫn tshark. Selftest 4 chip đạt, `run.json`
ghi tshark 3.6.2. Số gói selftest: ARM 48 (trước 46), MIPS 144 (144), MIPSEL 146 (142), x86 39 (140) — x86 khác vì
máy IoT không phát DNS / ARP nền lần này (strace selftest giống hệt, DHCP bắt đủ 39 / 40), không phải tshark bắt thiếu.
Chưa A/B riêng tshark trên mẫu thật (tshark chỉ ghi gói; gộp vào lượt kiểm sau responder).

## Tái lập (27/10 chiều)

- `setup/jammy_qemu.sh` (trước là `dung_jammy.sh` ở đây; chạy trong Ubuntu bằng sudo, cắm NAT tạm): dựng lại `/opt/jammy` + `/opt/jammy-qemu` đúng các bước đã
  làm tay, lấy gói từ `snapshot.ubuntu.com` (thời điểm 27/10 10:00 UTC) và ghim đúng phiên bản của cả 396 gói Debian trong `/opt/jammy` (`jammy_packages.txt`: QEMU, tshark, thư viện của chúng, nền tối thiểu của Ubuntu 22.04 — gói phần mềm, không phải mẫu)
  (QEMU `1:6.2+dfsg-2ubuntu6.31`, tshark `3.6.2-2`, libc6 `2.35-0ubuntu3`), cuối cùng đối chiếu phiên bản gói và
  `jammy_qemu_sha256.txt` (patchelf 0.18.0). Phần đối chiếu đã chạy trên bản hiện có: khớp hết. Phần cài chưa chạy lại
  (cần Internet).
- `index_ab.jsonl`: đúng 60 lượt đã dùng cho `dist_ab.md` → `INDEX=… bash ../responder_20261027/phan_tich.sh <tmp>`.
