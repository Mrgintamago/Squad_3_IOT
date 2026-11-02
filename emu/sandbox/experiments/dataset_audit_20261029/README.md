# Điều tra dataset và từng chip trước khi chỉnh tiếp (29/10)

Câu hỏi: sau 3 đợt chạy, lệch nào còn lại **quan trọng với mô hình**, do đâu, sandbox có tái tạo được không. Chỉ dùng
dữ liệu đã có (dataset hash train + val, các lượt 27–29/10, mô hình E9 của Tâm) và đọc tĩnh; không chạy mẫu mới, không
hash test (D16).

## Kết luận chính

1. **Thước đo cũ đo sai chỗ.** E9 chỉ nhìn **phần đầu** lần chạy (strace 1000 dòng, sar 120 s, pcap 50 cửa sổ đầu) và
   dựa vào cột mà `dist.py` không đo (`set_tid_address`, sar đĩa, `DHCP`…). KS-D TB cả lần chạy và thước theo mô hình
   cho **kết luận ngược nhau** ở hàng xóm ARM / x86. Từ nay chỉnh theo `e9_contrib.py` + `shift_report.py` (|Δlogit|
   của E9, cùng hash), so với nhiễu chạy lại.
2. **Báo nhầm lành tính phần lớn KHÔNG do sandbox:** lành tính CIC trong 50 cửa sổ pcap đầu **không có TCP** (UDP / DHCP
   gần hết), in ra console (`serial xmtin` 10–13 / s); chương trình LLM của mình có TCP 0,3–0,5, không in. Và hai **lối
   tắt theo đợt thu** trong chính dataset: `disk await` Benign 4,5–5,7 ms vs mã độc 1,0 (Benign ghi ít hơn mà chờ lâu
   gấp 5 → máy chủ khác lúc thu), x86 `cpu-frequency` Benign 3 406 vs mã độc 2 918 MHz. E9 `mirai` dựa ~37 % gain sar vào
   `disk avgqu-sz` + `await`.
3. **Lỗi sandbox sửa được: DNS AAAA bị REFUSED.** dnsmasq (`--no-resolv`, chỉ địa chỉ IPv4) trả REFUSED cho AAAA → musl
   coi cả lần phân giải thất bại → `sysntpd` của OpenWrt hỏi lại `*.openwrt.pool.ntp.org` 40–73 lần / lượt (MIPS,
   MIPSEL, x86, cả lành tính), không gửi gói NTP nào. Đây là "DNS x86 0,165 vs 0,002". Sửa: `--local=/#/` (A vẫn trả,
   AAAA → NODATA), đã thử trên loopback.
4. **Hàng xóm theo thước mô hình:** MIPS / MIPSEL tốt lên rõ (pcap |Δlogit| 5,47 → 3,23 và 4,44 → 2,32, sar cũng
   giảm) → D17 đúng; **ARM xấu đi** (pcap 2,78 → 3,88: `Telnet` 50 cửa sổ đầu 0,45 vs dataset 0,015, sar `eth1` không
   nhận gì); **x86 tốt lên** (3 máy → 3 máy + hàng xóm: pcap 6,42 → 2,96, `mirai` gọi Mirai 76 → 95 %) — ngược KS-D.
5. **Hàng xóm thiếu gói quảng bá:** máy IoT tự phát ~40 DHCP broadcast + ICMPv6 / DHCPv6 multicast mỗi lượt; ở CIC chung
   lớp 2 nên máy khác cũng nhận; `neighbors.py` chỉ chép unicast IPv4 ra ngoài. Khớp `DHCP` pcap sandbox chỉ ½–¼ dataset
   và sar `rxmcst` 0 vs 3,2 / s (giả thuyết, chưa thử).
6. **Không phải vấn đề:** tốc độ giả lập đúng cấu hình 0,85–1,00 dataset (x86 3 máy 0,38–0,51); strace gần như không làm
   mô hình đổi kết quả (|Δlogit| `mirai` ≈ 0); syscall khởi động là kiểu build (95 % mã độc tĩnh, lành tính động musl như
   CIC), môi trường không đụng tới.

## A. Thước đo

- **A1** `feature_importance.py` → `feature_importance.md`: gain của E9. `mirai`: strace `set_tid_address` 74 %, sar
  đĩa / filesystem ~60 %, pcap `Telnet` 44 % + `TCP` 19 % + `DHCP` 11 %. `malfam`: strace `mmap` 36 %, sar `tcpsck` /
  bộ nhớ, pcap `IAT` / `Header_Length` / `Rate`.
- **A2** `e9_contrib.py`: tính đặc trưng cộng dồn ở từng tầm bằng chính `stream_features` của Tâm (như `score_e9.py`),
  đóng góp TreeSHAP (`pred_contrib`) từng cột cho sandbox và dataset cùng hash (lành tính: 150 hash Benign / chip).
  `materialize.py` ghép lượt chưa xuất thành bố cục dataset. 60 nhóm, ~25 s / 2 nhóm.
- **A3** nhiễu chạy lại (`shift_report.md` mục 2): |Δlogit| giữa 3 lần chạy y nguyên — sar `mirai` 1,4–3,7, pcap
  0,8–1,9, strace ≤ 0,2. Lệch nhỏ hơn mức này không phân biệt được với 7–10 hash.

## B. Lệch ở đâu (`shift_report.md`, `same_hash.md`)

| Nguồn | Mã độc, sandbox vs dataset cùng hash (\|Δlogit\| `mirai`) | So nhiễu | Lành tính: `mirai` gọi Mirai (sb / Benign ds) |
|---|---|---|---|
| strace | ≈ 0 mọi chip | dưới nhiễu | 10–12 % / 10–18 % |
| sar | ARM 1,7–2,8; MIPS 7–10; MIPSEL 7–9; x86 10–19 | MIPS / MIPSEL / x86 gấp 3–5 | 35–72 % / 0 % |
| pcap | 2–6 (hàng xóm MIPS / MIPSEL / x86 kéo về 2–3) | gấp 1,5–3 | 25–81 % / 0–9 % |

x86 sar: `mirai` chỉ gọi Mirai 56–85 % lần chấm (dataset 100 %) — chỗ mô hình bỏ sót mã độc nhiều nhất.

Cột gây lệch (mã độc): sar `softnet_1_total` (gói nhận xử lý, sb 3 vs ds 20), `net_dev_3_rxmcst` (0 vs 3,2), x86
`cpu-frequency` (3 190 vs 2 918), `memory_dirty`, `cswch`; pcap `Telnet`, `IAT`, `DHCP`, `TCP`. Lành tính: pcap `TCP`,
`syn`, `DNS`, `TTL`; sar `disk avgqu-sz` / `await`, `serial xmtin`, `cswch`, x86 `cpu-frequency`; strace `ioctl`.

## C. Vì sao

| # | Phát hiện | Bằng chứng | File |
|---|---|---|---|
| C1 | Syscall khởi động = kiểu build | 4 221 / 4 432 mẫu tĩnh; 1 242 / 1 242 lành tính động musl; strace \|Δlogit\| ≈ 0 | `elf_kind.py`, `elf_kind.tsv` |
| C2 | Đĩa / CPU: lối tắt đợt thu của dataset | Benign vs mã độc ds: `await` 4,5–5,7 vs 1,0 ms (wkB 11 vs 35), x86 MHz 3 406 vs 2 918; sandbox 1 giá trị cho cả hai | `sar_env.md`, mục này |
| C2 | Lành tính CIC in ra console | `serial xmtin` Benign ds 10–13 / s, mã độc 0,9, lành sb ~0 | — |
| C3 | Tốc độ ổn ở cấu hình đúng | syscall / s sb / ds: MIPS 0,90, MIPSEL 0,85, x86 1 máy 0,86, ARM 1,00; x86 3 máy 0,38–0,51; pcap cửa sổ 0,34–0,39 (hàng xóm 0,65) | `speed.md` |
| C4 | Lành tính CIC không TCP đầu lần chạy | 50 cửa sổ đầu: TCP 0, UDP 0,84–0,96, DHCP 0,64–0,96; sb TCP 0,24–0,70, HTTP 0,16–0,47 | `pcap_mix.md` |
| C4 | Hàng xóm ARM vượt dataset | `Telnet` 0,45 vs 0,015, `DHCP` 0,08 vs 0,81; sar `eth1` rxpck 0 (ds 2) cả khi có hàng xóm | `pcap_mix.md` |
| C4 | Thiếu quảng bá của máy khác | máy IoT tự phát ~40 DHCP + multicast / lượt; `DHCP` sb ½–¼ ds; `rxmcst` 0 vs 3,2 | — |
| C5 | DNS x86 = NTP của OpenWrt, do AAAA REFUSED | pcap `0361a1a7`: 45 hỏi / 45 trả, toàn `*.openwrt.pool.ntp.org`, AAAA rcode 5, 0 gói NTP; 4 chip × 4 lượt: 40–73 / lượt (ARM không có `sysntpd`); dnsmasq log "config error is REFUSED"; `--local=/#/` → AAAA NODATA | — |
| C5 | REA không cần cho Telnet | 50 cửa sổ đầu `ack` ds ~0,03 → phiên dò mật khẩu hiếm; mẫu x86 bị strip, đọc tay tốn nhiều giờ, bằng chứng pcap đủ | — |
| C6 | Đặc thù chip | ~2 % lượt (30 / 1 450, cả 4 chip) sadf không đọc được `sar.out`; dataset MIPS / MIPSEL chỉ ~87 dòng sar / 120 s (sandbox 117–119); ARM `eth1` không đếm khung MAC lạ | — |

## D. Đề xuất (chờ chốt)

**Sandbox — mỗi lượt đổi 1 thứ, đo bằng thước A2, ≥ 30 hash / chip:**

| Lượt | Đổi | Lý do | Dự kiến |
|---|---|---|---|
| 1 | dnsmasq `--local=/#/` (AAAA → NODATA) | Lỗi sandbox, mọi chip, cả lành tính | DNS pcap về gần dataset; chương trình phân giải được tên (lành tính có thể nhiều TCP hơn) |
| 2 | Hàng xóm chép thêm broadcast / multicast (p = 1) cho máy cùng chip; x86 chạy 3 máy + hàng xóm như CIC | CIC chung lớp 2 | `DHCP` pcap, `rxmcst` / `softnet` sar gần hơn; x86 so với 3 dòng bảng dưới (cùng 20 hash) → chốt D17 phần x86 |
| 3 | ARM: tắt chép unicast (giữ quảng bá nếu lượt 2 tốt) | pcap ARM xấu đi, sar không lợi | pcap ARM về ≤ bộ 160 |

Kết quả: lượt 1 (`../dns_aaaa_20261029/`) — sar `mirai` MIPS 7,35 → 3,31, MIPSEL 6,88 → 4,48, x86 13,03 → 10,14 (thêm tới 44 hash thì không khác, `../x86_more_20261030/`), ARM không đổi; lành tính x86 / MIPSEL bị gọi Mirai nhiều hơn (lối tắt NTP của dataset Benign) → giữ DNS6. Lượt 2: `../broadcast_20261029/` — quảng bá làm mã độc xấu đi (sar MIPS 3,31 → 13,38, MIPSEL 4,48 → 12,20) → bỏ; lượt 3 ARM mất lý do (ARM không hàng xóm đã có ở bộ 160), thay bằng x86 3 máy + hàng xóm + DNS6 (`../x86_nb_20261030/`): sar 17,80 / pcap 5,16, kém 1 máy + DNS6 (10,14 / 4,89) vì máy chậm đưa NTP vào cửa sổ đo. Chốt D18: DNS6 mọi chip; hàng xóm chỉ MIPS / MIPSEL; ARM không hàng xóm (pcap 2,78 vs 3,70–4,15 ở 4 lượt có hàng xóm); x86 1 máy không hàng xóm.

x86 đã có đủ số, không chạy lại riêng (20 hash chung, |Δlogit| `mirai`, % gọi Mirai):

| x86, 20 hash | sar | Mirai % sar | pcap | Mirai % pcap |
|---|---|---|---|---|
| 1 máy (bộ 160, 28/10) | 13,03 | 77 | 5,22 | 73 |
| 3 máy (29/10) | 18,89 | 56 | 6,65 | 72 |
| 3 máy + hàng xóm (29/10) | 14,48 | 65 | 3,16 | 92 |

3 máy không hàng xóm thua cả hai. 1 máy vs 3 máy + hàng xóm: sar chênh trong nhiễu (nhưng −12 điểm Mirai), pcap hơn
nhiễu ít (+19 điểm), khác ngày chạy → chưa phân thắng thua; 3 máy + hàng xóm gần CIC hơn (D14: x86 3 máy).

**Cho Tâm (phía mô hình, sandbox không nên giả):** `disk[0].*` (await, avgqu-sz) và `power-management.*` là lối tắt
đợt thu (D5); `set_tid_address` / `set_thread_area` mã hoá tĩnh / động. Thêm (lượt 1): Benign dataset mang dấu NTP hỏng (pcap `DNS` 2–3×, x86 `kernel_file_nr` 256 vs 224). Bỏ khỏi E9 hoặc ghi rõ khi đọc báo nhầm.

**Lành tính:** muốn đo báo nhầm sạch thì sinh lại theo hành vi đo được của lành tính CIC (in trạng thái ra console,
UDP / DHCP là chính, ít TCP đầu lần chạy).

## E. Kiểm chéo thước E9 bằng thước phân phối (31/10, `ks_check.py` → `ks_check.md`)

Luật so sandbox / dataset đòi KS-D / Wasserstein từng đặc trưng; D18 / D20 chỉ chốt theo |Δlogit| E9. Kiểm lại 14
quyết định mã độc + 6 lành tính bằng KS-D trên đúng phần E9 nhìn (sar 120 s, pcap 50 cửa sổ đầu), 15 cột gốc E9
`mirai` dựa nhiều nhất mỗi nguồn, TB theo % gain; nền = dataset vs dataset 2 bộ hash khác nhau.

- **Cùng chiều:** sar 10 / 14 quyết định mã độc. Gồm DNS6 ở cả 4 chip, bỏ chép quảng bá, ARM bỏ hàng xóm, x86 3 máy.
  pcap chỉ 6 / 14.
- **Ngược chiều:**
  - pcap DNS6 MIPS / MIPSEL / x86: `DNS` khớp hẳn (KS 0,50 → 0,04), nhưng `TCP`, `syn_flag_number`, `Header_Length`
    xa thêm (bớt gói DNS thì tỉ lệ TCP trong cửa sổ tăng). E9 thấy tốt hơn, KS-D TB thấy xấu hơn (0,22 → 0,32).
  - **D20 (`ntpoff`):**
    - sar KS 0,153 → 0,178: `softnet` 0,60 → 0,74, `memory_dirty` 0,06 → 0,18, `ldavg`.
    - pcap KS 0,305 → 0,334: `IAT`, `Rate` 0,18 → 0,28.
    - Theo thước phân phối, D20 hơi xấu đi.
    - Chạy lại DNS6 / off cùng phiên (`../ntp_x86_20261030/` mục 4): lặp lại đúng kiểu này. E9 sar +1,99 (CI95 +0,82 …
      +3,15), pcap +6,16; KS sar +0,013 (dưới nền 0,036), pcap +0,049 (`Rate`, `IAT`).
- **Mức lệch:**
  - ARM sar 0,02, dưới nền 0,03, coi như khớp.
  - sar MIPS / MIPSEL / x86 0,11–0,18, gấp 2–4 nền.
  - pcap mọi chip 0,21–0,43, gấp 3–4 nền.
  - W/σ sar x86 rất lớn (17–130) do cột dataset gần hằng (tần số CPU), nên chỉ đọc KS.
- **Tỉ lệ họ** (bộ hash so cặp, train + val): ARM 31, MIPS 35, MIPSEL 30, x86 44 hash. Mirai 93–97 %, còn lại là
  DarkNexus / Gafgyt / Generic. TVD với dataset 0,02–0,03, 0 hash test. Lành tính: 1 chương trình / tác vụ / chip
  (10 tác vụ), chưa so được với loại chương trình của Benign dataset.

Vì sao 2 thước khác nhau:
- KS-D gộp mọi dòng, mọi cột như nhau theo gain.
- E9 nhìn đặc trưng cộng dồn theo tầm, và chỉ nhạy ở ngưỡng cây chia. Lệch ở vùng cây không chia thì E9 không thấy.
- Các lượt so cũng khác ngày chạy và khác tốc độ máy chủ (vd `memory_dirty`, `ldavg`). Lần đo nhiễu chạy lại 31/10
  trúng lúc máy IoT chậm (Ubuntu chạy tiếp từ tạm dừng): cùng cấu hình mà sar E9 11,00 → 20,35, KS sar 0,153 → 0,213. Lần 3 (1/11, máy chủ cũng chậm): nhiễu
  giữa 2 phiên chậm KS sar 0,004, pcap 0,051, E9 sar 0,2–1,0; KS đổi vì D20 ngang mức này, E9 vượt. Chưa có nhiễu lúc
  máy chủ rảnh (`docs/sandbox/05_compare_with_cic.md` mục 4c, bảng boot theo lượt).

## Tái lập

```
python -I -X utf8 feature_importance.py > feature_importance.md
python -I -X utf8 materialize.py <kéo về> <groups> "nb2_mips=<subset>@<từ>@<đến>" …     # lượt chưa xuất
python -I -X utf8 e9_contrib.py <contrib.parquet> <nhóm>=<thư mục>[:benign] …          # 60 nhóm, xem worklog 29/10
python -I -X utf8 shift_report.py <contrib.parquet> > shift_report.md
python -I -X utf8 same_hash.py <contrib.parquet> > same_hash.md
python -I -X utf8 round_compare.py <contrib.parquet> <chip>:<mốc>,<mới>[:benign] … > <lượt>/compare.md
ssh <ubuntu> 'python3 - ~/sandbox_var/samples ~/sandbox_var/benign/build' < elf_kind.py > elf_kind.tsv
python -I -X utf8 sar_env.py <20261029/runs> <20261029/runs> > sar_env.md
python -I -X utf8 speed.py <nhóm>=<thư mục> … > speed.md
python -I -X utf8 pcap_mix.py <nhóm>=<thư mục>[:benign] … > pcap_mix.md
python -I -X utf8 ks_check.py <contrib_out.parquet> <nhóm>=<thư mục>[+<thư mục>] … -- <chip>:<mốc>,<mới>[:benign] … > ks_check.md
```

`contrib.parquet` (50 MB) không lên git, tính lại được từ các thư mục xuất. Giới hạn: lành tính so với mẫu 150 hash
Benign / chip; nhóm 10 hash dưới nhiễu thì không kết luận; giả thuyết quảng bá (C4) chưa thử.
