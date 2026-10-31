# x86: sysntpd trong cửa sổ đo (30–31/10)

`x86_more_20261030` thấy x86 lệch dataset chủ yếu do lượt có NTP (sar 12,6–14,9 so với 6 ở lượt không NTP), DNS6 không
đổi được. Ở đây tìm vì sao ntpd lúc ồn lúc im, rồi thử 2 cách, mỗi lượt đổi 1 thứ so với `x86_dns6_44` (1 máy, DNS6).

**Kết luận:** cả 2 cách đều bỏ được DNS của ntpd ra mạng, nên pcap mã độc gần dataset hơn hẳn (4,90 → 2,9, chắc
chắn). Ở sar thì 2 cách kéo ngược nhau:

- **off:** mã độc tốt hơn một chút (9,05).
- **late:** lành tính tốt hơn rõ (sar gọi Mirai 94 → 61 %) nhưng có 43 % lượt kẹt vòng chờ.

Lành tính vẫn còn rất xa dataset (0 %), do môi trường lệch chỗ khác (`benign_env.md`).

**Chốt off (D19, 31/10):** ưu tiên mẫu thật trước, chưa cần cải thiện lành tính.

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

## Tái lập

```
bash run_probe.sh [lần] [giây] [off|late] > ~/sandbox_var/tmp/ntp_probe_<ngày>.log    # Ubuntu, boot không mẫu
tmux new -d -s sbxrun 'bash run_round.sh off|late'                                     # Ubuntu, 54 lượt ~2,7 h
ssh <ubuntu> 'python3 - ~/sandbox_var sample' < ../dataset_compare_20261026/export_runs.py   # + 'benign'; lọc x86, 31/10, tập +ntpoff / +ntplate
python -I -X utf8 ../dataset_audit_20261029/materialize.py <kéo về> <groups> "ntpoff_x86=silent+resp-ba7666+dns6+ntpoff+q62+hw8x1" "ntpoff_x86_benign=model-claude-haiku-5-5+silent+resp-ba7666+dns6+ntpoff+q62+hw8x1"
python -I -X utf8 ../dataset_audit_20261029/e9_contrib.py ntp.parquet ntpoff_x86=<groups>/ntpoff_x86 ntpoff_x86_benign=<groups>/ntpoff_x86_benign:benign
# gộp với r4 (x86_more_20261030) → r5; late: tương tự với +ntplate, gộp r5 → r6
python -I -X utf8 ../dataset_audit_20261029/round_compare.py r6.parquet x86:x86_dns6_44,ntpoff_x86,ntplate_x86 x86:ntpoff_x86_benign,ntplate_x86_benign:benign > compare.md
```
