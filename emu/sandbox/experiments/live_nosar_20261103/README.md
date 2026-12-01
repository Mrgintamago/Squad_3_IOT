# Chạy sống luật không sar (D19) trên sandbox, 3/11

## 1. Mục đích

- Tâm nhờ (tin 3/11): chạy `live.py` sống với bundle `bo100_nosar` (strace bỏ 119 dòng đầu + pcap, không sar) trên 1 đợt
  cấu hình D18, lành tính + mã độc cùng khung giờ, đọc RAM (`read = ram`). Giữ `edge.ndjson` từng lượt để Tâm đo lại thời
  gian phát hiện bằng giờ Ubuntu (`t_host`).
- Bộ: đúng bộ 29/10 Tâm đã phát lại (`benign_part1_20261029/`: `benign40.txt`, `malware30.txt`, `malware_x86_10.txt`),
  40 lành tính + 40 mã độc (37 Mirai + 3 họ khác), không hash test (D16).

## 2. Điều kiện

- Cấu hình D18 / D20 như `set300_d18_20261102`: DNS6 mọi chip; hàng xóm chỉ MIPS / MIPSEL; ARM 2 máy không hàng xóm; x86
  1 máy + tắt `sysntpd`. QEMU 6.2, tshark 3.6, im lặng + responder, cô lập (card NAT rút, kiểm không ra Internet).
- Ubuntu bật mới trước lượt (D21). Chạy 11:14–13:31, convert xong 13:45. 80/80 `done`, mọi lượt đọc RAM.
- Đọc sống: `run_resp.sh RT=ram` (`sandbox run --realtime ram`, tập `+rt` riêng: không đè lượt 2/11), `RT_EDGE=127.0.0.1:9900`,
  đường hầm `ssh -R 9900` tự nối lại về laptop, laptop chạy
  `python src/realtime/live.py --listen 127.0.0.1:9900 --task mirai --model-dir outputs/models/shortcut/bo100_nosar`.
- Sửa trong lúc chạy (`a08ce8a`): `run_start` ghi `read = disk` vì nhãn lấy lúc QEMU chưa bật; vòng đọc vẫn bám RAM sau đó.
  2 lượt đầu (`f301ff58`, `909080a9`, ARM lành tính) còn nhãn `disk` trong `edge.ndjson`, nhưng `run.json` xác nhận đọc
  RAM (725 dòng strace từ RAM, 0 dòng bù từ đĩa).

## 3. Kết quả sống (`live_summary.md`)

| Chip | Loại | Lần chạy | Có báo động strace / pcap / any | any: giây báo đầu, trung vị | any ≤ 10 s | Phát lại 29/10 any |
|---|---|---|---|---|---|---|
| ARM | lành tính | 10 | 6 / 10 / 8 | 23,6 | 2/10 | 4/10 |
| MIPS | lành tính | 10 | 0 / 0 / 0 | — | 0/10 | 0/10 |
| MIPSEL | lành tính | 10 | 0 / 0 / 0 | — | 0/10 | 0/10 |
| x86 | lành tính | 10 | 2 / 9 / 2 | 11,7 | 1/10 | 1/10 |
| **Tổng** | **lành tính** | 40 | 8 / 19 / **10** | 17,7 | 3/40 | 5/40 |
| ARM | Mirai | 10 | 5 / 10 / 9 | 16,1 | 1/10 | 10/10 |
| MIPS | Mirai | 9 | 8 / 9 / 9 | 3,3 | 8/9 | 9/9 |
| MIPSEL | Mirai | 9 | 9 / 9 / 9 | 2,7 | 8/9 | 9/9 |
| x86 | Mirai | 9 | 8 / 8 / 9 | 5,7 | 8/9 | 9/9 |
| **Tổng** | **Mirai** | 37 | 30 / 36 / **36** | 4,8 | 25/37 | 37/37 |
| | họ khác | 3 | 3 / 3 / 3 | 4,5 | 3/3 | 3/3 |

- Giờ = giờ Ubuntu từ lúc gửi lệnh chạy mẫu (`t_host` − `t_exec_host`).
- **Đường sống đúng:** phát lại chính 80 lượt này bằng `src/realtime/exp_sandbox_live.py` (giờ đã ghi) cho báo động **khớp
  80/80 lượt ở cả 3 luật**. Báo sống tới muộn hơn phát lại: trung vị 0,9 s, p10 0,5 s, p90 6 s (thời gian dữ liệu tới tay +
  đồng hồ máy IoT trôi).
- Truyền: 0 khoảng hở bản tin, 40/40 lượt cuối `verified`, trễ tới laptop trung vị ~3 ms sau khi trừ lệch đồng hồ
  (~−1,4 s).
- Mirai ARM bị sót (`016cc2b1`): luật pcap báo ở 14,5 s nhưng π chưa tới α của any (chặt hơn α pcap).

## 4. So với phát lại 29/10 của Tâm (cùng hash, phiên 29/10 cấu hình D17)

- **MIPS / MIPSEL / x86 giữ hoặc tốt hơn:** x86 Mirai trung vị 13,2 → 5,0 s (phát lại), ≤ 10 s 4/9 → 8/9 (x86 1 máy +
  tắt NTP thay 3 máy).
- **ARM chậm hơn và báo nhầm nhiều hơn:**
  - Mirai: pcap báo đầu trung vị 5,8 → 14,0 s (phát lại); any ≤ 10 s 8/10 → 4/10 (phát lại), 1/10 (sống).
  - Lành tính: any 4/10 → 8/10; pcap 10/10 cả 2 phiên.
  - Nghi: 29/10 ARM có hàng xóm (D17) chép thêm gói → cửa sổ pcap 10 gói đầy sớm hơn. Bỏ hàng xóm (D18) thì Mirai ARM
    chậm tới cửa sổ đầu. Báo nhầm lành tính 4 → 8 chưa giải thích (2/11 cùng cấu hình chấm gần đúng 4/10) → nghi do phiên.
- **Theo hash (E13 phần B của Tâm, `benign_repeat.py`):** 5/5 chương trình lành tính báo nhầm ở 29/10 (ARM 4, x86 1)
  báo lại ở 3/11; 35 chương trình còn lại có 5 mới báo (ARM 4, x86 1), không chương trình nào hết báo.
  **Sửa 4/11, thêm phiên 2/11** (cùng D18, phát lại `figures_20261104/replay_benign_20261102_runs.csv`, 9/40, ARM 4):
  qua 3 phiên chỉ 3 chương trình bị báo cả 3 lần (ARM `3e3cfe69`, `b45ff252`, x86 `064bf662`), 3 bị báo 2 lần, 9 chỉ
  1 lần (2/11 có 5 chương trình không bị báo ở 2 phiên kia, gồm MIPS 1, MIPSEL 2). Nên báo nhầm chỉ một phần gắn với
  chương trình, phần lớn đổi theo phiên; kết luận "gắn với chương trình" từ 2 phiên ở trên là quá mạnh. ARM 2/11 vẫn
  4/10 cùng cấu hình D18 → phần tăng ở ARM 3/11 nghiêng về phiên hơn là bỏ hàng xóm.
- Lỗi nhỏ ở `exp_sandbox_live.py` (của Tâm): nhận lành tính theo chuỗi `_benign_` trong tên thư mục → `arm_benign` (bản
  xuất 20261102, 20261103) bị coi là mã độc rồi bị lọc. Ở trên phát lại ARM lành tính riêng bằng bản chép đổi tên.

## 5. Bản xuất cho Tâm

`outputs/results/sandbox/20261103/`: cùng dạng 20261102 (`runs/<thư mục>/<chip>/`, `runs.csv`, `run_json/`) + `live/`:
- `live/<thư mục>/<lượt>.edge.ndjson.gz`: luồng NDJSON v1 sống từng lượt (gzip; tên lượt = cột `run` của `runs.csv`).
- `live/live_20261103_111349.jsonl`: mọi lần chấm của `live.py` lúc chạy sống.

## 6. Tái lập

```bash
tmux new -d -s sbxrun 'bash run_round.sh'                 # Ubuntu bật mới; laptop: live.py + đường hầm như mục 2, ~2,5 h
ssh <ubuntu> 'python3 - ~/sandbox_var sample benign' < ../dataset_compare_20261026/export_runs.py   # lọc started ≥ 2026-11-03T11:00
python -I -X utf8 ../responder_20261027/export_for_tam.py <kéo về> runs_20261103.txt ../../../../outputs/results/sandbox/20261103 "arm|benign=arm_benign" … (8 thư mục)
python -I -X utf8 live_summary.py ../../../../outputs/results/realtime/live_20261103_111349.jsonl > live_summary.md
python src/realtime/exp_sandbox_live.py --batch outputs/results/sandbox/20261103/runs     # từ gốc repo: phát lại để đối chiếu
```
