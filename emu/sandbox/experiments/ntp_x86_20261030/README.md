# x86: sysntpd trong cửa sổ đo (30–31/10)

`x86_more_20261030` thấy x86 lệch dataset chủ yếu do lượt có NTP (sar 12,6–14,9 so với 6 ở lượt không NTP), DNS6 không
đổi được. Ở đây tìm vì sao ntpd lúc ồn lúc im, rồi thử 2 cách, mỗi lượt đổi 1 thứ so với `x86_dns6_44` (1 máy, DNS6).

**Kết luận:** cả 2 cách đều bỏ được DNS của ntpd ra mạng, nên pcap mã độc gần dataset hơn hẳn (4,90 → 2,9, chắc
chắn). Ở sar thì 2 cách kéo ngược nhau:

- **off:** mã độc tốt hơn một chút (9,05).
- **late:** lành tính tốt hơn rõ (sar gọi Mirai 94 → 61 %) nhưng có 43 % lượt kẹt vòng chờ.

Lành tính vẫn còn rất xa dataset (0 %), do môi trường lệch chỗ khác (`benign_env.md`).

**Chốt off (D19, 31/10):** ưu tiên mẫu thật trước, chưa cần cải thiện lành tính. Chạy lại cùng phiên (mục 4): off vẫn
tốt hơn DNS6 theo E9, sar giờ chắc chắn. KS-D vẫn ngược như lần đầu. Lần 3 (đêm 31/10 → 1/11, mục 5) lặp lại lần nữa và
đo được nhiễu chạy lại cùng điều kiện máy chủ: E9 sar ±1,2, nhỏ hơn mức D19 đổi; KS ngược nằm trong nhiễu chạy lại.

## 1. Vì sao ntpd lúc ồn lúc im (`ntp_probe.py`, boot không mẫu)

- Lệnh của CIC ghi `nameserver 8.8.8.8` vào `/etc/resolv.conf` (→ `/tmp/resolv.conf`) lúc ~35 s; netifd ghi lại
  `nameserver 127.0.0.1` ~5 s sau. sysntpd (S98) bật ntpd lúc ~36–40 s.
- ntpd hỏi `*.openwrt.pool.ntp.org` trong 5 s đó → gói ra mạng, INetSim trả lời → DNS + NTP trong cửa sổ đo (**ồn**:
  `file-nr` 256, pcap `DNS` cao). Hỏi sau đó → chỉ hỏi dnsmasq qua loopback, dnsmasq không upstream nên hỏng, ntpd hỏi
  lại → ~1 gói UDP/s trong máy, không ra mạng (**im**: `file-nr` 224, sar `idgm` ~1/s).
- Dataset mã độc ở trạng thái im: `file-nr` 224, `idgm` 1,36 /s, pcap `DNS` 0,02. (Dataset Benign lại ở trạng thái ồn:
  `file-nr` 256, `DNS` 0,18, xem `../dataset_audit_20261029/benign_env.md`.)
- Probe 7 / 7 lần ồn; lượt đo thật 57–64 % ồn. Log trên Ubuntu: `~/sandbox_var/tmp/ntp_probe_*_2026103{0,1}.log`.

## 2. Lượt off: tắt hẳn sysntpd (`NTP_OFF=x86`, tập `+ntpoff`)

`run_round.sh off`, 31/10 00:07–02:50: 10 lành tính + 44 mã độc, 54 / 54 đạt, 0 hash test.

| Nhóm (44 hash) | sar mirai | pcap mirai | Mirai % sar / pcap |
|---|---|---|---|
| Mốc `x86_base44` | 10,23 | 4,31 | 86 / 83 |
| DNS6 `x86_dns6_44` | 11,00 | 4,90 | 81 / 80 |
| DNS6 + off | 9,05 | 2,86 | 89 / 96 |

So cặp với DNS6: pcap giảm 2,37, CI95 +1,18 … +3,56 (**gần dataset hơn**); sar giảm 1,95, CI95 −0,46 … +4,36 (chưa
chắc). Hết DNS của ntpd, nhưng tắt hẳn làm mất luồng UDP loopback dataset có: sar `idgm` 0 (ds 1,36), thành cột lệch
nhất (+12,7), `file-nr` 192–224. Còn 9 lượt `file-nr` 256–288 không DNS, sar 13,5–20 (6 lượt liền 00:54–01:10, chưa rõ).

## 3. Lượt late: hoãn sysntpd (`NTP_LATE=x86`, tập `+ntplate`)

Vào shell thì tắt sysntpd, chạy nền chờ resolv.conf qua 8.8.8.8 rồi về 127.0.0.1 mới bật lại (`NTP_LATE_CMD`,
`worker/service/analysis.py`). Probe 4 / 4: ntpd bật lúc 41–51 s, 0 gói DNS / NTP ra mạng.

`run_round.sh late`, 31/10 03:36–06:14: 10 lành tính + 44 mã độc, 54 / 54 đạt, 0 hash test. Số đủ ở `compare.md`.

| Nhóm (44 hash mã độc) | sar mirai | pcap mirai | Mirai % sar / pcap |
|---|---|---|---|
| DNS6 `x86_dns6_44` | 11,00 | 4,90 | 81 / 80 |
| DNS6 + off | 9,05 | 2,86 | 89 / 96 |
| DNS6 + late | 10,62 | 2,94 | 89 / 95 |

| Nhóm (10 hash lành tính) | Mirai % sar / pcap | logit Mirai sar |
|---|---|---|
| DNS6 | 100 / 80 | +8,77 |
| DNS6 + off | 94 / 75 | +6,68 |
| DNS6 + late | 61 / 76 | +0,28 |
| Dataset Benign (150 hash) | 0 / 1 | −17,88 |

So cặp, cùng hash (dương = late gần dataset hơn):

- Mã độc, late vs DNS6: pcap +2,28, CI95 +1,11 … +3,45 (**tốt hơn**, ngang off); sar +0,42, CI95 −1,31 … +2,14 (không đổi).
- Mã độc, late vs off: sar −1,52, CI95 −3,15 … +0,11 (late hơi xa hơn, chưa chắc); pcap −0,09 (như nhau).
- Lành tính, logit Mirai sar thấp hơn: late vs off 6,4 ± 2,7, late vs DNS6 8,5 ± 1,8 (**tốt hơn rõ**).

Vòng chờ kẹt ở 23 / 54 lượt (43 %): `qemu.log` không có dòng `[1]+ Done`. Ở các lượt này resolv.conf không về
127.0.0.1 trong cả lượt, nên ntpd không bật lại (sar `idgm` 0) và vòng `sleep 1` + `grep` sinh thêm ~2 tiến trình/s
(`proc` 7,5 so với 5,8 ở off). Tách theo ntpd có bật lại không (sar mirai, cùng hash):

| ntpd | hash mã độc | DNS6 | off | late | logit Mirai sar lành tính (late) |
|---|---|---|---|---|---|
| bật lại (`idgm` ≈ 1,0) | 25 | 10,46 | 9,07 | 11,57 | −4,1 … +0,4 (6 hash) |
| kẹt (`idgm` 0) | 18 | 11,84 | 9,15 | 9,32 | +3,3 … +4,5 (4 hash) |

Có ntpd hỏi DNS qua loopback (như dataset) thì lành tính gần dataset hơn, mã độc lại xa hơn.
`idgm` vẫn là 1,0 /s, dataset là 1,93 /s, nên chưa giống hẳn trạng thái im của dataset.

## 4. Chạy lại cùng phiên: DNS6 rồi DNS6 + off (`run_round.sh rerun`, 31/10)

Mục đích: (a) nhiễu chạy lại (cùng hash, cùng cấu hình, khác giờ); (b) so DNS6 / off trong cùng 1 phiên để biết D19 là thật
hay nhiễu. 44 hash mã độc ở mục 2, 12:00–16:50, 88 / 88 đạt, cấu hình đã trả lại (`SLOTS_X86="3"`, 0 dòng `NTP_` / `DNS_AAAA`).

**Máy chủ bận cả phiên.** Laptop chạy game (`vmware-vmx` tranh CPU, tải 65 %). Máy khách x86 boot 54–74 s, mọi lượt 1 máy
trước đó 38–41 s (`boot_time.md`). Lượt dài hơn ~30 s, gói pcap còn ~1 / 3, `ldavg` gấp đôi. Vì thế (a) không đo được nhiễu
chạy lại, chỉ đo được ảnh hưởng của máy chủ bận:

| Cùng cấu hình, đêm → phiên bận | sar mirai | pcap mirai | Mirai % sar / pcap | KS-D sar / pcap |
|---|---|---|---|---|
| DNS6 | 11,00 → 20,35 | 4,90 → 10,09 | 81 / 80 → 44 / 53 | 0,153 → 0,213 / 0,305 → 0,196 |
| DNS6 + off | 9,05 → 18,42 | 2,86 → 4,13 | 89 / 96 → 51 / 88 | 0,178 → 0,226 / 0,334 → 0,245 |

sar xa thêm ~9,4 (CI95 −11,1 … −7,7), gấp 5 lần mức D19 đổi. Cột đổi nhiều nhất: `ldavg_5` / `ldavg_15`, `memory_dirty`,
`tcpsck`, `softnet`. KS nền sar 0,036, pcap 0,097.

(b) So cặp cùng phiên, 44 hash (dương = off gần dataset hơn):

| Thước | sar | pcap |
|---|---|---|
| E9 \|Δlogit\| | 20,35 → 18,42, +1,99, CI95 +0,82 … +3,15 (**chắc**) | 10,09 → 4,13, +6,16, CI95 +5,03 … +7,28 (**chắc**) |
| KS-D 15 cột | 0,213 → 0,226 (+0,013, dưới nền 0,036) | 0,196 → 0,245 (`Rate`, `IAT`, `syn`; `DNS` 0,14 → 0,04) |

Lần đầu (2 đêm, máy chủ rảnh): E9 sar +1,95, CI95 −0,46 … +4,36; pcap +2,37; KS sar +0,025, pcap +0,029. Phiên này lặp
lại đúng chiều của cả 2 thước. E9 nói off tốt hơn, sar giờ chắc. KS sar đổi dưới nền, KS pcap xấu đi ở nhịp gói (`Rate`,
`IAT`): bỏ gói DNS / NTP của ntpd thì khoảng cách giữa các gói còn lại khác dataset hơn. **Giữ D19.**

Bài học: so lượt chỉ hợp lệ khi máy chủ rảnh. Trước khi so một lượt mới, chạy `boot_time.py` và bỏ các giờ boot x86
1 máy > 45 s. Nhiễu chạy lại thật vẫn chưa đo, cần 1 phiên đêm với máy chủ rảnh.

## 5. Chạy lại lần 3: đêm 31/10 → 1/11 (23:07–03:33)

Cùng `run_round.sh rerun`, 88 / 88 đạt. Laptop mở trình duyệt để làm việc (CPU 20–45 %, cắm sạc, chế độ hiệu năng).
Boot x86 1 máy 46–61 s (trung vị theo giờ 49–54 s), vẫn chậm hơn các lượt 29–31/10 (37–41 s) dù laptop không chạy game. QEMU
6.2 và lần khởi động máy ảo Ubuntu không đổi giữa các phiên. Cột `host_during.busy_pct` ghi 12,7–13,0 % ở cả phiên rảnh
lẫn phiên bận (đo trong Ubuntu, không thấy laptop bận), nên chỉ boot là dấu hiệu tin được.

So cặp E9 \|Δlogit\| `mirai`, 44 hash (dương = cái sau gần dataset hơn):

| Cặp | sar | pcap | Ý nghĩa |
|---|---|---|---|
| DNS6 → off, lần 3 | +2,80, CI95 +1,95 … +3,66 | +5,52, CI95 +4,18 … +6,86 | D19 lần 3, cùng chiều |
| DNS6 lần 2 → lần 3 | +0,20, CI95 −1,02 … +1,43 | +1,50, CI95 +0,10 … +2,90 | nhiễu chạy lại (cả 2 phiên máy chủ chậm) |
| off lần 2 → lần 3 | +1,02, CI95 +0,19 … +1,84 | +0,87, CI95 +0,14 … +1,59 | nhiễu chạy lại |
| DNS6 29–30/10 (boot 37–41 s) → lần 3 | −9,21, CI95 −10,96 … −7,46 | −3,57 | đêm rảnh → phiên chậm |
| off đêm 30/10 → 31/10 (boot 39–41 s) → lần 3 | −8,36, CI95 −9,89 … −6,83 | −0,42 | đêm rảnh → phiên chậm |

KS-D 15 cột (`ks_rerun3.md`): DNS6 → off sar 0,209 → 0,217, pcap 0,247 → 0,302; DNS6 lần 2 → lần 3 (nhiễu) sar 0,213 →
0,209, pcap 0,196 → 0,247. Mức KS đổi vì D19 (sar +0,008, pcap +0,055) ngang nhiễu chạy lại (0,004 / 0,051). E9 đổi
vì D19 (+2,8 / +5,5) lớn hơn nhiễu (0,2–1,0 / 0,9–1,5).

Kết luận:

- **D19 giữ:** 3 phiên cùng chiều theo E9, vượt nhiễu chạy lại. KS không thấy khác, không phải thấy ngược.
- **Tốc độ máy IoT:** boot ~50 s đã làm sar xa thêm ~9, gần bằng phiên chiều 31/10 (54–74 s, ~9,4). Nguyên nhân ở
  mục 6. Ngưỡng 45 s ở D20 giữ nguyên.
- Nhiễu chạy lại lúc máy chủ rảnh vẫn chưa đo; nhiễu đo ở đây là 2 phiên cùng chậm.

## 6. Vì sao máy IoT chậm: Ubuntu chạy tiếp từ trạng thái tạm dừng (1/11)

Mục 4–5 tưởng do laptop bận, nhưng 29–31/10 laptop cũng mở trình duyệt. Log VMware (`D:\A\vmware*.log`) chia đúng theo
lúc máy ảo được bật:

| Phiên VMware (giờ VN) | Bật thế nào | Boot x86 có mẫu |
|---|---|---|
| 30/10 23:31 → 31/10 08:16 | bật mới | 38–41 s |
| 31/10 11:59 → 13:02 | chạy tiếp từ `.vmss` (laptop sleep) | 54 s |
| 31/10 13:06 → 20:19 | chạy tiếp (laptop khởi động lại, `WM_ENDSESSION`) | 62–74 s |
| 31/10 23:07 → 1/11 11:11 | chạy tiếp | 46–61 s |

Journal Ubuntu: cả 4 phiên cùng 1 lần khởi động Linux. Không đổi giữa phiên nhanh và chậm: chế độ VMware (ULM trên
Hyper-V), QEMU 6.2, clocksource `tsc`, dịch vụ trong Ubuntu.

Thử (`run_probe.sh 3 10`, boot x86 không mẫu, giây tới shell):

| Lúc | Shell sau | CPU laptop |
|---|---|---|
| 30–31/10, phiên bật mới (`ntp_probe_*.log` cũ) | 14,1–16,8 s | — |
| 1/11 11:06, phiên chạy tiếp | 22,7–29,0 s | ~25 % |
| 1/11 11:13, sau khi tắt hẳn Ubuntu rồi bật lại | 17,5–20,5 s (ngay sau boot), 16,3–17,3 s | 50–66 % |

Tắt hẳn rồi bật lại là về gần mức cũ dù laptop bận hơn. Nguyên nhân chính là máy ảo chạy tiếp từ trạng thái tạm dừng;
game ở phiên chiều 31/10 chỉ làm chậm thêm (54–74 s so với ~50 s). Chưa rõ cơ chế bên trong VMware (bộ nhớ khôi phục
từ `.vmem` lười, `lazy = 1`, là một khả năng). Luật mới ở D20: trước lượt đo tắt hẳn Ubuntu rồi bật lại.

## Tái lập

```
bash run_probe.sh [lần] [giây] [off|late] > ~/sandbox_var/tmp/ntp_probe_<ngày>.log    # Ubuntu, boot không mẫu
tmux new -d -s sbxrun 'bash run_round.sh off|late'                                     # Ubuntu, 54 lượt ~2,7 h
ssh <ubuntu> 'python3 - ~/sandbox_var sample' < ../dataset_compare_20261026/export_runs.py   # + 'benign'; lọc x86, 31/10, tập +ntpoff / +ntplate
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "ntpoff_x86=silent+resp-ba7666+dns6+ntpoff+q62+hw8x1" "ntpoff_x86_benign=model-claude-haiku-5-5+silent+resp-ba7666+dns6+ntpoff+q62+hw8x1"
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py ntp.parquet ntpoff_x86=<groups>/ntpoff_x86 ntpoff_x86_benign=<groups>/ntpoff_x86_benign:benign
# gộp với r4 (x86_more_20261030) → r5; late: tương tự với +ntplate, gộp r5 → r6
python -I -X utf8 ../dataset_audit_20261029/round_compare.py r6.parquet x86:x86_dns6_44,ntpoff_x86,ntplate_x86 x86:ntpoff_x86_benign,ntplate_x86_benign:benign > compare.md
# mục 4: tmux new -d -s sbxrun 'bash run_round.sh rerun' (88 lượt ~4,8 h); kéo về lượt started ≥ 2026-10-31T12:00, materialize
# dns6_x86_r2 / ntpoff_x86_r2, e9_contrib, gộp r6 (bỏ dòng ds trùng) → r7
python -I -X utf8 ../dataset_audit_20261029/ks_check.py r7_out.parquet x86_dns6_44=<groups>/dns6_x86+<groups>/more_dns6_x86 ntpoff_x86=<groups>/ntpoff_x86 dns6_x86_r2=<groups>/dns6_x86_r2 ntpoff_x86_r2=<groups>/ntpoff_x86_r2 -- x86:x86_dns6_44,dns6_x86_r2 x86:ntpoff_x86,ntpoff_x86_r2 x86:dns6_x86_r2,ntpoff_x86_r2 x86:x86_dns6_44,ntpoff_x86 > ks_rerun.md
ssh <ubuntu> 'python3 - ~/sandbox_var x86 2026103' < boot_time.py > boot_time.md     # + '202611' cho phiên 1/11
# mục 5: như mục 4, kéo lượt started ≥ 2026-10-31T23:00 → dns6_x86_r3 / ntpoff_x86_r3, gộp r7 → r8, ks_check → ks_rerun3.md
```
