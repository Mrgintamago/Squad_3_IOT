# Journal — Tâm

> Vấn đề, bài học, câu hỏi mở của Tâm. Mới nhất ở **trên cùng**. Chỉ Tâm sửa file này.
> Quyết định ảnh hưởng cả nhóm → ghi thêm 1 dòng vào `docs/DECISIONS.md` (qua PR).

## Mẫu

```markdown
## YYYY-MM-DD — <Tiêu đề ngắn> (<Tên>)

**Bối cảnh:** đang làm gì, vì sao.
**Vấn đề / quyết định:** gặp gì, chọn phương án nào.
**Đã thử:** cái gì không chạy và tại sao.
**Kết luận / bài học:** điều cần nhớ lần sau.
**Câu hỏi mở:** việc chưa rõ, cần hỏi GVHD / nhóm.
```

---

## 2026-11-04 — Báo nhầm lành tính qua 3 phiên: ARM theo chip, không theo chương trình (Tâm)

**Bối cảnh:** Quang chạy sống luật không sar (3/11) và so theo hash với 29/10 (E13 phần B): 5/5 chương trình báo nhầm báo lại, thêm 5, không chương trình nào hết báo. Quang kết luận báo nhầm gắn với chương trình (H2).
**Vấn đề / quyết định:** `exp_sandbox_live.py` nhận lành tính bằng `"_benign_"`, nên bỏ mất `arm_benign` của 2/11 và 3/11. Sửa xong, phát lại đủ 3 phiên (29/10, 2/11, 3/11) trên cùng 40 chương trình và so theo hash.
**Đã thử:** lành tính any: 29/10 5/40, 2/11 9/40, 3/11 10/40. 3 chương trình báo cả 3 phiên (ARM `b45ff252`, `3e3cfe69`, x86 `064bf662`), 3 báo 2 phiên, 9 báo 1 phiên. 2 trong 5 chương trình của 29/10 (`f301ff58`, `909080a9`) không báo ở 2/11. Gộp 40 chương trình: 3 báo cả 3 phiên, nếu độc lập chỉ chờ 0,28 (p = 0,003). Trong ARM thì chờ 1,28, thấy 2 (p = 0,37); trùng 29/10 với 2/11 là 2/4, ngẫu nhiên cho 1,6. ARM pcap báo 10/10 lành tính ở 2/11 và 3/11.
**Kết luận / bài học:** (1) Phần lớn "gắn với chương trình" là do chip: ARM lành tính sát α (pcap báo gần hết), luật any qua α hay không gần như ngẫu nhiên. (2) Chỉ x86 `064bf662` (báo bằng strace) có dấu hiệu theo chương trình. (3) So 2 phiên không đủ: 3/11 một mình thì ủng hộ H2, thêm 2/11 thì không. (4) ARM 4/10 → 8/10 (2/11 → 3/11) chưa chắc là do phiên: Fisher p = 0,17, n = 10.
**Câu hỏi mở:** ARM pcap lệch vì môi trường ARM sandbox (không hàng xóm, 2 máy) hay vì chương trình LLM? Cần lành tính giống CIC (T6) chạy trên ARM.

---

## 2026-11-03 — Báo nhầm của luật không sar không phải đỉnh ngẫu nhiên (Tâm)

**Bối cảnh:** sandbox 29/10, luật any báo nhầm 5/40 lành tính, mỗi lần 1 lần chấm. Luật "2 lần chấm liền" (any_x2) với α của any bỏ được cả 5, nên tưởng là cách sửa.
**Vấn đề / quyết định:** E13 phần A (`b03ef8d`): H1 đỉnh ngẫu nhiên vs H2 do chương trình / môi trường. Hiệu chỉnh any_x2 công bằng (1 % trên val CIC) và xem hàng xóm của lần chấm báo nhầm so với phân phối xáo.
**Đã thử:** any_x2 hiệu chỉnh: α tăng 5 lần (0,0068), val không hơn any (0,87 % / 80,7 % vs 0,67 % / 81,6 %), sandbox tệ hơn (10/40, 7 ở ARM). Hàng xóm của lần chấm báo nhầm (val, 10 lần chạy): π trung vị 0,0067, xáo: 0,50 (p = 0,001).
**Kết luận / bài học:** (1) so 2 luật phải hiệu chỉnh mỗi luật về cùng mức báo nhầm; "0/40" trước đó là do α quá chặt, mình đã báo quá lên. (2) Báo nhầm nằm trong đoạn giống Mirai, ủng hộ H2; vì đặc trưng cộng dồn nên chưa phân định hẳn. (3) Lưới chấm dày hơn (chống né tránh) sẽ thêm báo nhầm, phải hiệu chỉnh lại α.
**Câu hỏi mở:** phần B: Quang chạy lại 5 chương trình báo nhầm + 10 đối chứng, và ARM không hàng xóm (D18), để tách chương trình với môi trường.

---

## 2026-11-02 — Chạy sống luật không sar trên sandbox (Tâm)

**Bối cảnh:** sản phẩm cuối là mô hình phát hiện sống, báo động thời gian thực, bắt được mã độc chạy trên sandbox. `live.py` (Quang, 25/10) đã chạy sống với bundle E9, nhưng E9 báo nhầm gần hết lành tính sandbox.
**Vấn đề / quyết định:** cho đường sống chạy bundle `bo100_nosar` (bỏ 119 dòng strace đầu, không sar). Kiểm bằng cách phát lại đợt 29/10 qua đúng `live.py`, giờ lấy từ `*_time.parquet`, và so với E11.
**Đã thử:** tỉ lệ báo động trùng E11 ở cả 6 khoá (76 lần chạy đủ 3 nguồn). Mirai 37/37, trung vị 5,3 s; lành tính 5/40 (4 ở ARM, 3 trong số đó ở lần chấm lúc kết thúc ~119 s). Báo động sớm nhất thường là cửa sổ pcap đầu (10 gói, ~4,9 s): thời gian phát hiện do dữ liệu tới chậm, không do mô hình (~0,04 ms / lần chấm).
**Kết luận / bài học:** (1) không cần đa luồng: đặc trưng cộng dồn ~1 µs / syscall, 1 vòng asyncio. (2) α rất nhạy trên sandbox: gấp đôi α (0,0013 → 0,0027) làm báo nhầm 5/40 → 17/40, vì điểm π của lành tính sandbox thấp hơn CIC (lệch miền). (3) Lưới tầm cố định là chỗ yếu với mã độc né tránh: ngủ thì không tới tầm, xả syscall rác thì hết tầm sớm rồi không chấm nữa.
**Câu hỏi mở:** chạy sống thật trên sandbox (Quang) để có giờ Ubuntu cho strace. E13: chấm lại theo cửa sổ trượt sau tầm cuối và theo đồng hồ.

---

## 2026-11-02 — CV 5 phần cho luật báo động; giờ strace giả định sớm hơn giờ thật (Tâm)

**Bối cảnh:** số validation của D19 (`bo100_nosar`: báo nhầm 0,67 %, bắt Mirai ≤ 10 s 81,6 %) đến từ 1 lần chia. Câu hỏi thêm: "thời gian phát hiện" tính bằng giây có đúng không, khi strace của CIC không có giờ.
**Vấn đề / quyết định:** E12 (`exp_cv.py`, `08441f7`): 5 phần theo Hash trên train + val, mỗi phần đúng cách làm E11. So giờ giả định với giờ thật trong `*_time.parquet` của sandbox 29/10 (Quang xuất, `strace -tt`; chưa code nào đọc).
**Đã thử:** E12, luật any: `bo100_nosar` 0,76 % ± 0,14 / 83,2 % ± 1,0; `main_nosar` 0,64 % / 86,0 %. Luật E9 (có sar) chỉ có α khả thi ở 2/5 phần: π nhỏ nhất là 1/1492 và > 1 % lành tính chạm mức này. Giờ: Mirai sandbox, dòng strace 139 (lần chấm đầu của bo100) giờ thật trung vị 8,7 s, giả định U 4,8 s (U sớm hơn ở 84 % lần chạy); pcap cửa sổ 1: thật 4,9 s, đồng hồ dataset 3,6 s.
**Kết luận / bài học:** (1) số D19 ổn qua các phần (±1 điểm). (2) Luật có sar mong manh khi chọn α, thêm 1 lý do cho D19. (3) "bắt ≤ 10 s" của luật strace / pcap có thể quá cao vì cả 2 đồng hồ sớm hơn giờ thật trên sandbox; số syscall thì chính xác. Lưu ý: sandbox là QEMU, có thể chậm hơn máy CIC. (4) Lúc đầu ghi sai: CV học trên 80 %; thật ra 4/5 của train + val = 64 %, bằng E11 (review chỉ ra).
**Câu hỏi mở:** đo thời gian phát hiện bằng giờ thật trên sandbox (phát lại qua đường sống với `*_time.parquet`), rồi chạy sống `bo100_nosar` trên sandbox.

---

## 2026-11-01 — Chấm E9 trên đợt lành tính + mã độc cùng khung giờ; bỏ nhóm disk không giảm báo nhầm (Tâm)

**Bối cảnh:** Quang xuất đợt 29/10 (`outputs/results/sandbox/20261029/`): mỗi chip 10 lành tính LLM rồi 10 mã độc, cùng cấu hình, cùng giờ. Đây là lần đầu đo báo nhầm mà 2 nhóm chỉ khác nhãn. Điều tra dataset của Quang (29/10) chỉ ra lối tắt đợt thu ở CIC: `disk await` Benign gấp ~5 lần mã độc, MHz x86, dấu NTP hỏng ở Benign.
**Vấn đề / quyết định:** chấm `mirai` theo cấu hình E11 (α chọn trên val CIC, không mở test, mã độc chỉ Hash train + val). Thêm biến thể `activity_nodisk` để kiểm lối tắt disk.
**Đã thử:** báo nhầm lành tính 29/10 (luật any): main 39/40, activity 15/40, activity_nodisk 16/40; Mirai bắt được 36/36 ở cả 3. strace báo cả 36 Mirai ở tầm 2 (~0,1 s): đây là kiểu build (95 % mã độc tĩnh, lành tính động), không phải hành vi. Bỏ disk làm báo nhầm sar tăng (sandbox 27/10: 28,9 % → 39,5 %, n=367), AUC sar val CIC vẫn 0,998.
**Kết luận / bài học:** (1) tín hiệu đợt thu nằm rải trên nhiều cột sar, bỏ từng nhóm không hết, cần cách khác (đo theo tháng trong từng chip, cột ổn định khi chạy lại). (2) "Mirai bắt được 100 %" trên sandbox chưa là bằng chứng hành vi khi strace tách được ở 20 syscall đầu. (3) Gộp nhánh của Quang làm E10 / E11 hỏng vì đổi tên thư mục, và fixture test bỏ qua thay vì báo lỗi nên pytest vẫn xanh: test dựa vào dữ liệu có trong git nên báo lỗi khi thiếu dữ liệu.
**Thêm (cùng ngày):** luật không dùng sar, strace bỏ 100 syscall đầu + pcap (`bo100_nosar`, E11 `a171fd1`): đợt 29/10 báo nhầm 5/40, Mirai 36/36; val CIC bắt Mirai ≤ 10 s giảm 100 % → 81,6 %. Cần cả 2 bước: chỉ bỏ sar còn 14/40 vì strace vẫn bắt kiểu build. Sandbox 25-26/10 (cấu hình cũ, nhiều loại chương trình LLM) vẫn 59,9 %, nên 5/40 chỉ đúng cho cấu hình hiện tại và 10 chương trình / chip. Đề xuất D19.
**Câu hỏi mở:** thước chỉnh sandbox của Quang (D18) dùng đầu ra E9, mà E9 dựa vào cột lối tắt: có nên đo thêm bằng mô hình bỏ cột lối tắt? Bên lành tính sinh lại theo hành vi lành tính CIC (in console, UDP / DHCP) có đáng làm không?

---

## 2026-10-28 — E11: báo nhầm lành tính sandbox có 3 nguyên nhân, mỗi nguồn một kiểu (Tâm)

**Bối cảnh:** E9 `mirai` báo động 90 % lần chạy lành tính sandbox (367 lần, 25–26/10), 0,94 % trên lành tính val CIC. E10 cho thấy chọn đặc trưng không đổi được. E11 (`src/offline/exp_shortcut.py`) thử bỏ từng kênh lối tắt, mỗi biến thể chỉ đổi 1 nguồn như E9; chỉ train + val.
**Vấn đề / quyết định:** Ba giả thuyết: B1 lối tắt đợt thu thập, B2 loại chương trình (LLM viết), B3 môi trường sandbox. Mục tiêu: chỉ cần tìm ra nguyên nhân.
**Đã thử:**
- sar "activity" (bỏ memory, filesystems, kernel, hugepages, swap, power, serial): báo nhầm lành tính sandbox luật sar 327 / 367 (89 %) -> 106 / 367 (29 %); validation CIC (1.179 Mirai, 1.491 lành tính): AUC sar trung bình theo tầm 0,99999 -> 0,998, FPR theo lần chạy giữ 0,87 %, bắt Mirai sar ≤ 10 s 100 % -> 94 %; Mirai sandbox (Hash train + val) luật sar 22 / 22 -> 19 / 22.
- strace bo100 (bỏ 100 syscall đầu): báo nhầm luật strace 232 / 367 (63 %) -> 109 / 364 (30 %; 3 lần chạy <= 100 syscall không được chấm); bắt Mirai ≤ 10 s trên val 76 % -> 65 % (n = 1.179). `main` và `bo100` khớp E9 ở mọi cột số của validation.
- So cặp: 110 chương trình lành tính chạy cả mạng cô lập lẫn INetSim (cùng Hash). pcap 105 / 30 (76 chỉ cô lập, 1 chỉ INetSim, McNemar p ~1e-21); sar 108 / 86 (23 / 1); strace 71 / 72 (0 / 1).
- Kiểm tra phụ: chương trình lành tính sandbox CÓ `set_tls` / `set_thread_area` ở syscall 2 như lành tính CIC (120 / 120), Mirai sandbox thì không (0 / 20). Nên dấu vết khởi động này không phải nguyên nhân.
**Kết luận / bài học:**
- sar: chủ yếu là lối tắt trạng thái máy (B1 qua đặc trưng trạng thái, bị môi trường mới kích hoạt). Mô hình CIC dùng trạng thái image để tách lành tính / Mirai (khác đợt thu thập), không phải hành vi.
- pcap: môi trường mạng (B3). Chương trình lành tính có kết nối (TCP 26 %, SYN 26 % cửa sổ); mạng cô lập không trả lời nên thành SYN lặp lại, giống quét. Lưu ý: cô lập là đợt đêm 25/10 (hw4x3, máy chủ quá tải), INetSim là 26/10 (hw8x4), nên ngoài mạng còn khác đợt và máy chủ.
- strace: không do mạng; một nửa từ phần khởi động (100 syscall đầu), nửa còn lại chưa rõ (B2 hoặc môi trường không phải mạng) -> cần T6.
- Tách nguyên nhân theo từng nguồn, đừng gộp: mỗi nguồn hỏng một kiểu.
**Câu hỏi mở:** T6 (chạy lành tính gốc của CIC trong sandbox) cho phần còn lại của strace. Lành tính dưới cấu hình Phần I. Có nên đổi mô hình sống sang sar "activity" không (mất 6 điểm bắt sar ≤ 10 s trên val)?

---

## 2026-10-28 — E10: lệch miền CIC → sandbox nằm ở họ hiếm, không ở đặc trưng (Tâm)

**Bối cảnh:** Trước khi huấn luyện lại E9, cần biết bỏ / đổi đặc trưng nào thì mô hình theo tầm (học trên CIC) đoán dữ liệu sandbox của Quang giống dataset. Viết `src/offline/exp_shift.py` (E10), 7 nhóm đặc trưng; chỉ train + validation, không mở test, Hash test của sandbox để làm tập test kín.
**Vấn đề / quyết định:** Đo trên lần chạy tốt nhất mỗi chip (31 Hash train + val, 10 / chip trừ Hash test), nhiễu chạy lại từ `arm_K3_*`, `mips_K2_*`. Nhóm "robust" (bỏ tín hiệu đến + chỉ giữ `_mean`, 111 đặc trưng thay vì 696) là ứng viên: validation CIC gần như giữ nguyên, độ khớp sandbox +1,4 điểm (KTC 95 % theo Hash: 0,0 đến 3,5 điểm).
**Đã thử:**
- Bỏ mạng (`nonet`), bỏ tín hiệu đến (`no_inbound`), chỉ `_mean`, chọn theo KS (`lowshift`), 3 đặc trưng bất biến tốc độ (`engineered`): độ khớp sandbox vs CIC chỉ đổi ≤ 1,5 điểm (85 → 86 %). `engineered` làm tụt bắt ≤ 10 s trên validation CIC (75 % so với 83 %).
- Giả thuyết "thứ tự card mạng khác" sai: cùng bố cục `dev_1` / `dev_3`; khác ở lượng gửi mỗi giây (MIPS 14 so với 22 gói/s).
**Kết luận / bài học:**
- Nhiễu chạy lại nhỏ (98–99 % cùng họ giữa 2 lần chạy y nguyên) → lệch là thật, không phải nhiễu (H3 sai).
- Mirai: cùng họ 100 % ở cả 3 nguồn, mọi nhóm đặc trưng. Toàn bộ chỗ lệch ở họ hiếm (9 Hash: DarkNexus 4, Gafgyt 4, Generic 1): sar / pcap ở sandbox bị đoán thành Mirai 120 / 126 lần chấm, trong khi trên CIC đúng 78–88 %. Khớp với "không có C2 thì họ hiếm không lộ hành vi riêng" (H4). Chọn / đổi đặc trưng không sửa được hành vi bị thiếu.
- Không phụ thuộc tầm (H5 sai): pcap ~77 %, sar 74–77 % ở mọi tầm.
- Lành tính sandbox: mọi nhóm đặc trưng vẫn báo động 90–95 % lần chạy (luật sar báo gần hết). Bỏ đặc trưng không chữa được báo nhầm lành tính.
- Bảng tiền tố có dòng ở MỌI tầm (Hash ngắn lặp lại phần đã có), còn lúc chạy sống chỉ chấm tới hết bản ghi + 1 lần lúc kết thúc. Đếm báo động trên bảng tiền tố mà không lọc theo `stream_policy.schedule` thì đếm thừa (pcap lành tính 261 thay vì 247). Sau khi lọc, đường offline và đường sống (bundle 'robust' qua `replay.Scorer`) khớp từng con số.
- Với `no_inbound`, `mean_only`: α của luật "nguồn nào trước" (mirai) không khả thi → luật không bao giờ báo, đừng đọc FPR 0 là cải thiện.
**Câu hỏi mở:** Giả lập C2 cho họ hiếm (Quang, ưu tiên thấp trước đây) có đáng nâng lên không? Lành tính dưới cấu hình Phần I. Lặp lại E10 trên bộ 300 hash (n hiện tại quá nhỏ: 9 Hash họ hiếm, 2 ở val).

## 2026-10-20 — Đọc trực tiếp dataset, thêm giao diện xem dữ liệu (Tâm)

**Bối cảnh:** `main` vừa đưa `dataset/` và `outputs/` lên repo; cần hiểu dữ liệu trước khi sửa pipeline.
**Vấn đề / quyết định:** Viết `src/dataset_viewer.py` (Streamlit + DuckDB, chỉ localhost) để cả nhóm tự xem, thay vì in từng lát bằng script. DuckDB lọc theo `file_row_number` nên trang STRACE 30 triệu dòng mở < 1 giây.
**Đã thử:** `OFFSET` lớn trên STRACE mất ~50 giây; lọc theo khoảng `file_row_number` chỉ 0,1–0,4 giây.
**Kết luận / bài học:**
- STRACE: cửa sổ 20 syscall **trượt từng syscall một** (19 dòng đầu mỗi Hash tổng 1..19, hai dòng liền nhau khác đúng 1 lời gọi) → số dòng ≈ số syscall, thứ tự dòng = thứ tự syscall, **không có timestamp**. SAR có `timestamp` mỗi giây (~120 giây/mẫu); PCAP không có cột thời gian.
- Nhãn "Unknown" (2.647 Hash) trùng khớp đúng các Hash không có STRACE. Sau inner join còn 17.023 Hash: Benign 55%, Mirai 43%, các họ khác < 2%. Không Hash nào ở 2 kiến trúc.
- ARM bất thường: Mirai trung vị 34 syscall (MIPS 4.580), tỉ lệ Telnet 0,02 (các kiến trúc khác ~0,5–0,67). Suy từ CSV: ≥ 1.801/1.945 mẫu lành tính ARM bị đoán là Mirai khi giữ ARM lại để test.
- 181 tên `Call_*`, chỉ 87 có ở cả 4 kiến trúc; 15 cột tên bị cắt cụt (`Call_g`, `Call_gett`, ...).
- `outputs/` là kết quả pipeline cũ (cache `tabular_merged_*`, không còn NaN, không có `split_id`), chưa phải của code hiện tại.
**Câu hỏi mở:** Vì sao bản ghi ARM ngắn và Mirai ARM gần như không quét? `set_tid_address_mean` (đứng đầu SHAP) có phải chỉ phản ánh độ dài bản ghi không — cần baseline chỉ dùng số dòng.

## 2026-10-20 — Đối chiếu review "Early, Explainable … at the Edge" với repo (Tâm)

**Bối cảnh:** Nhận một review tài liệu (27 nguồn) viết khi chưa xem repo; các con số 1.147 đặc trưng, 0,99 acc, ~0,70 macro-F1, chéo ARM là số nhóm tự báo.
**Vấn đề / quyết định:** Lưu nguyên văn vào `docs/research_notes/Tổng quan tài liệu/`, thêm phụ lục A đối chiếu từng giả định với code thay vì sửa ngay báo cáo tổng hợp. Không sửa code trong lần này.
**Đã thử:** Không chạy lại được (container không có `dataset/`, `outputs/`).
**Kết luận / bài học:** Code đã đúng ở chia theo Hash và fit trên train. Lỗ hổng nặng nhất: SHAP/permutation tính trên `X_test`, mà README đề xuất chọn top-K từ đó → chọn đặc trưng bằng tập test. Tiếp theo: FP Mirai chưa tách lành tính/họ khác, cột thiếu theo kiến trúc bị điền mean (có thể là nguyên nhân sụp đổ chéo kiến trúc), inner join loại Hash thiếu nguồn mà không đếm, std dùng 2 quy ước (ddof=1 và 0).
**Câu hỏi mở:** Con số "87,1% Mirai ngủ bị bỏ sót" ở mục 4 báo cáo tổng hợp chưa thấy trong tóm tắt preprint [11] của review — cần mở lại PDF. Nhóm có muốn sửa A2 #1–#6 trước khi train lại không.
