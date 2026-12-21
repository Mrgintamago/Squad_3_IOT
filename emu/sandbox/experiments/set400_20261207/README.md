# Bộ 400 + 40 lành tính (7/12), cấu hình D18 / D20

- **Mẫu:** `hashes400.txt`, 100 mã độc / chip phân tầng (họ, chết / sống) như bộ 300 (`pick.py --n 100 --exclude
  ../set300_20261027/hashes300.txt`): không hash test, không trùng bộ 300. Lành tính: `dns_aaaa_20261029/benign40.txt`.
- **Chạy:** Ubuntu bật nguội 06:52, NAT tắt, `run_round.sh` 06:53–18:08, 440/440 đạt; convert xong 18:19.
- **Chấm:** kéo về `sandbox_pull/20261207_set400/` (gitignore), `materialize.py` nhóm `s400_<chip>[_benign]` (lọc
  started ≥ 2026-12-07T06:50), `e9_contrib.py` 2 thước (E9 và `bo100_nosar`), `detail.py` → `detail.md`.

## Kết quả (`detail.md`, luật `any`)

| | 7/12 (bộ 400) | 2/11 (bộ 300) |
|---|---|---|
| Luật không sar: bắt Mirai | 370/382 (ARM 95/96, MIPS 92/95, MIPSEL 93/96, x86 90/95) | 281/288 |
| Luật không sar: lành tính báo nhầm | 7/40 (ARM 2, MIPS 0, MIPSEL 1, x86 4) | 9/40 |
| E9 ba nguồn: lành tính báo nhầm | 39/40 | 38/40 |

- Kết luận của 2/11 lặp lại trên bộ hash mới: bỏ sar giảm báo nhầm từ gần như mọi lành tính xuống 7/40, giữ bắt Mirai ~97 %.
- |Δlogit| sar (TB): ARM 3,49 / MIPS 6,83 / MIPSEL 4,58 / x86 7,91 (2/11: 2,04 / 5,31 / 6,78 / 13,12); pcap 3,2–3,9
  (2/11: 3,3–4,2). Hai bộ khác hash nên chỉ so mức, không so cặp.
- Lành tính vẫn là 10 chương trình / chip như các đợt trước: số báo nhầm đọc theo chiều, không theo mức tuyệt đối.
