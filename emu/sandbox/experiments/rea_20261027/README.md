# Dịch ngược tĩnh bộ mẫu đại diện bằng REA (27/10)

Mục đích: trước khi làm responder "Internet trả lời" (đề xuất k, `dataset_compare_20261026/README.md`), biết mỗi họ mã độc
ra mạng thế nào: C2 là IP hay domain, DNS ghi cứng, quét cổng nào, có module tấn công nào.

## Cách làm (không chạy mẫu, không mất dữ liệu)

- Công cụ trong Ubuntu (`~/opt`, cài lúc cắm NAT tạm rồi rút, kiểm lại không ra Internet): REA `rea-agents@6.4.0`
  (bản ≥ 2 tuần, `--ignore-scripts`), Ghidra 12.1.4 + OpenJDK 21, Node 24.21.0 (đều kiểm sha256), `upx` 4.2.2.
- `pick_re.py` → `re_set.txt`: 33 mẫu, mỗi chip × họ dataset (bỏ Unknown / Benign) ≤ 2 mẫu, ưu tiên mẫu đã chạy.
- `run_re.sh` (tmux `sbxre`, 3 mẫu song song): chép bản sao quyền 400 vào `~/rea_work/tmp_*`, `upx -d` nếu có dấu
  UPX (chỉ giải nén dữ liệu), `rea search` lấy mọi chuỗi + tên hàm (JSON có evidence), xoá thư mục tạm sau mỗi mẫu.
  Mã băm kho mẫu trước / sau trùng nhau; không còn bản sao. ARM / x86: ~1 phút / mẫu.
- **MIPS / MIPSEL: REA 6.4.0 không nhận** (adapter Ghidra chỉ cho `EF_MIPS_ARCH_32R2`, mẫu IoT là `mips1`;
  `REA_GHIDRA_LANGUAGE_ID` không vượt được; `inspect-binary-layout` cần pwntools). 15 mẫu này lấy chuỗi bằng `strings`
  trên bản sao đã gỡ UPX, cùng bộ giải XOR. Không vá REA.
- `pcap_ports.tsv`: cổng đích trong pcap lượt chạy mới nhất của từng mẫu (tshark, chỉ đọc).
- `summarize.py` → `results.md`. JSON thô (1,7 MB) ở Ubuntu `~/rea_work/out/`.

Giới hạn của bảng: khoá XOR dò bằng điểm chuỗi dấu hiệu (đúng chắc với Mirai, họ khác có thể là nhiễu); "IP" dạng
`1.8.1.11` là số phiên bản thư viện; dấu hiệu hành vi là có chuỗi, chưa đọc code. 6 DarkNexus nén lạ (không UPX):
gần như không có chuỗi.

## Kết quả chính

- **C2 phần lớn là IP ghi cứng** (45.142.182.x, 103.82.26.177, 193.42.33.136, 103.195.7.15, 144.217.158.212,
  37.221.92.196, 85.217.144.207, 157.90.250.90, 23.254.230.120…); domain ít (`mychinahost.cn`, `stresser.pw`).
  → Mạng im lặng / cô lập: kết nối C2 bị bỏ không tiếng; ở CIC (Internet thật) C2 chết trả RST / ICMP unreachable
  hoặc C2 sống trả lời — khớp `net-etcp.atmptf`, `idstunr` của sar dataset.
- **DNS ghi cứng 8.8.8.8** ở Mirai / Gafgyt (MIPS, MIPSEL, x86). Gateway mình bắt mọi DNS và luôn trả lời (UDP nhận
  = gửi, 100 %); dataset chỉ ~20 % có trả lời.
- **Quét:** Telnet 23 / 2323 (Mirai, Gafgyt, Generic, Tsunami), 37215 (khai thác Huawei HG532), 80; có bảng mật khẩu
  Telnet. DarkNexus nối C2 cổng 6969 / 19283 / 1337. Ở CIC, một phần SYN quét này gặp máy thật trả SYN-ACK / RST.
- **Module tấn công** (tên hàm còn giữ ở mẫu ARM không strip): `attack_tcp_syn`, `attack_udp_*`, `attack_method_*`,
  HTTP flood `POST /cdn-cgi/`, `killer_kill_by_port`, `resolve_cnc_addr`. Chỉ chạy khi C2 ra lệnh → môi trường
  không có C2 sống thì không bao giờ thấy lưu lượng tấn công.

## Gợi ý cho responder (k)

Trả lời theo cổng / loại, tỉ lệ lấy từ sar dataset: SYN quét 23 / 2323 / 37215 / 80 → một phần SYN-ACK / RST; SYN tới
C2 (cổng lạ, IP ghi cứng) → RST hoặc ICMP unreachable; DNS → chỉ ~20 % có trả lời (NXDOMAIN / timeout phần còn lại).
Không giả C2 ra lệnh tấn công (không có cơ sở đo).
