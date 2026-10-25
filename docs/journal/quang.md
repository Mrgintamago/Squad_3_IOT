# Journal — Quang

> Vấn đề, bài học, câu hỏi mở của Quang. Mới nhất ở **trên cùng**. Chỉ Quang sửa file này.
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

## 2026-10-25 — Thay hash chưa có link bằng mẫu "họ hàng": Mirai được, ngoài Mirai không (Quang)

**Bối cảnh:** 5.404/10.596 hash mã độc chưa có link tải. Hỏi: lấy mẫu liên quan (relation trên các web) thay vào thì kết quả / dataset có lệch nhiều không.
**Vấn đề / quyết định:**
- Phần thiếu link không lệch nhiều so với phần có link: adversarial AUC trên đặc trưng dataset 0,65 (riêng chip + họ đã 0,57; cột phân biệt mạnh nhất chỉ 0,58, đều là sar paging/interrupts/inode, giống hiệu ứng đợt thu). Mô hình học trên phần có link chấm phần chưa có: độ chính xác họ 0,872 so với 0,887, tỉ lệ báo mã độc 0,950 so với 0,955.
- Chỉ lần được họ hàng khi có hash mờ: YARAify biết 4.872 hash (không chia sẻ file) và trả telfhash/ssdeep; MalwareBazaar tra được theo telfhash (`get_telfhash`), không tra theo ssdeep.
- Lần theo URL (hash → URL phát tán → payload khác cùng URL) không đi được bằng nguồn abuse.ch: URLhaus `no_results` 5.401/5.404, ThreatFox 0/60, metadata YARAify không có URL. Chỉ còn VirusTotal (`itw_urls`), cần key.
- telfhash thử trên 60 hash: chỉ 12 hash có họ hàng. Mirai: 99,7 % họ hàng cùng nhãn. DarkNexus: họ hàng toàn Mirai/Gafgyt (telfhash của ELF tĩnh đã strip rất thô) → thay vào là đổi nhãn. ~16 % họ hàng đã nằm sẵn trong dataset → nhân đôi một cụm, có thể nằm ở 2 phía train/test.
- File đã tải (YNU chưa gửi mẫu): 3.581/7.949 hash ngoài Unknown, tỉ lệ họ gần như y dataset (Mirai 95,9 % so với 95,6 %); chỗ yếu là số tuyệt đối của họ hiếm (Generic 13, Gafgyt 32, DarkNexus 99) và MIPS/MIPSEL chỉ ~40 %, không phải lệch phân phối.
**Kết luận / bài học:** Không cần thay để giữ phân phối: chạy phần có link là đủ đại diện (chênh ~1,5 điểm). Nếu thay: chỉ Mirai, cùng chip, cùng nhãn, loại hash đã có trong `hash_list.csv`, để tập riêng (D7) và không dùng để so từng hash với dòng dataset. Ngoài Mirai không thay bằng telfhash. Số tuyệt đối đo bằng HGB sklearn chưa chỉnh, không phải LightGBM của pipeline; chỉ so phần chênh.
**Câu hỏi mở:** Lọc chip của họ hàng chưa làm (MB không trả chip, phải đọc file_name/tag hoặc tải về đọc ELF header). Lúc train=all, HGB báo mã độc cho 15,6 % lành tính so với 4,2 % khi train=found, chưa rõ vì sao (có thể do mô hình chưa chỉnh), cần chạy lại bằng LightGBM.

## 2026-10-25 — Dừng hiệu chỉnh tốc độ sandbox theo CIC; giữ INetSim (Quang)

**Bối cảnh:** E9 báo sai 100 % lành tính sandbox (cô lập, INetSim; lành tính Haiku, viết tay, GPT-5.6 Luna đều vậy) → nghi môi trường chạy khác CIC (tốc độ giả lập, mạng). Bàn theo kiểu grilling.
**Vấn đề / quyết định:** (1) Phiên bản QEMU (CIC 6.2 / mình 8.2.2): không đổi trước; nếu có ảnh hưởng thì qua tốc độ, mà hiệu chỉnh tốc độ đã bao phần đó. (2) Đo tốc độ bằng syscall/giây của Mirai gộp theo chip: không dùng được, vì cùng chip mỗi mẫu cho 12 → 24.000 syscall tuỳ nhánh hành vi, và dataset không có giờ của strace nên không đo riêng được tốc độ giả lập CIC. (3) So cùng hash (phần B) và phân tích từng mẫu chết sớm: không làm tiếp được trong phiên (bị chặn) → theo phương án đã chốt: dừng hiệu chỉnh tốc độ, ghi là "tốc độ giả lập CIC không đo được từ dataset". (4) Mạng: giữ INetSim, không chuyển FakeNet-NG; nếu chỉnh thì nhắm phản hồi cho lưu lượng quét (pcap), không nhắm C2. Lab từ nay luôn bật INetSim.
**Đã thử:** syscall/giây Mirai: dataset MIPS 53,4 · MIPSEL 49,5 · x86 22,9 · ARM 0,3 (strace ARM của dataset gần như rỗng); sandbox INetSim MIPS 11,6 (20 lượt) · MIPSEL 29,5 (5) · x86 0,1 (5, phần lớn mẫu dừng rất sớm).
**Kết luận / bài học:** chỉ số "tốc độ" phải độc lập với hành vi mẫu mới dùng để hiệu chỉnh được; với dataset chỉ có đếm cửa sổ, không có chỉ số như vậy. Hướng còn lại cho mô hình là học / tinh chỉnh trên dữ liệu sandbox (đã tách được AUC 0,97–1,0).
**Câu hỏi mở:** strace ARM của dataset gần như rỗng (0,3 syscall/giây) — báo Tâm; vì sao một số mẫu x86 dừng rất sớm trong sandbox — Tâm / nhóm xem trực tiếp.

## 2026-10-25 — E9 không chuyển sang dữ liệu sandbox, nhưng dữ liệu sandbox tự tách được (Quang)

**Bối cảnh:** nối pipeline sống của Tâm (E9, train trên dataset CIC) với luồng realtime của sandbox (`src/realtime/live.py`).
**Vấn đề / quyết định:** E9 báo động 100 % lượt lành tính sandbox (cô lập 180/180, INetSim 20/20), đoán gần như mọi thứ là Mirai. π và cả P(Benign) gốc đều bão hoà (≈ 0) ở mọi tầm của cả 3 nguồn, AUC < 0,5 → hiệu chỉnh ngưỡng / π không sửa được. Đổi mạng (INetSim) cũng không. Trong khi đó, gộp mỗi lượt sandbox thành 1 dòng rồi học thẳng trên sandbox thì tách lành / độc AUC 0,99–1,0, vẫn ~0,97–1,0 khi bỏ 1 chip và bỏ cột độ dài (trừ sar ARM 0,50).
**Đã thử:** π nhỏ nhất theo nguồn; P(Benign) gốc bằng cách bọc Scorer.score lúc chạy (không sửa code Tâm); AUC theo từng tầm; mạng cô lập vs INetSim.
**Kết luận / bài học:** lệch là giữa miền dataset CIC và miền sandbox, không phải do dữ liệu sandbox xấu. Hướng: train / tinh chỉnh trên dữ liệu sandbox (có nhãn 200+200 lượt và đang tăng), hoặc trộn dataset + sandbox. AUC gần 1 cũng có thể là lối tắt (lành tính do LLM viết có phong cách riêng; lành và thật chạy ở 2 khung giờ khác nhau), phải kiểm trước khi tin.
**Câu hỏi mở:** Tâm chọn hướng nào (train lại / tinh chỉnh / trộn); cần lành tính đúng GPT-4.1-mini để bớt lệch phong cách; sar ARM cần xử lý riêng.

## 2026-10-25 — Bộ đọc realtime RAM giành CPU của máy IoT; đợt đêm 360/360 (Quang)

**Bối cảnh:** chuẩn bị đợt chạy dài, Quang hỏi vì sao realtime đọc RAM lại trễ hơn forwarder.
**Vấn đề / quyết định:** đo thấy 3 bộ đọc RAM ăn ~100 % CPU mỗi cái, QEMU chỉ còn 9–27 % → máy IoT chạy chậm, tức "không đụng gì trong máy" nhưng vẫn làm lệch dữ liệu. Profile: đọc `/proc/<pid>/mem` 0,36 s + dò strace 0,18 s mỗi giây. Đổi sang `process_vm_readv` (nhanh ~10 lần) + chỉ đọc / dò trang vừa bị ghi (soft-dirty) + `nice 19`. Giữ cách đọc RAM (không đổi gì trong máy) thay vì forwarder (nhanh hơn nhưng lệch sar, phải tập riêng): Quang chốt "nhanh mà dữ liệu bằng hoặc hơn thì áp dụng". Mẫu thật xếp ngoài Mirai trước theo đề xuất phiên slave1.
**Đã thử:** `nice 19` làm bộ đọc chậm khi mẫu nặng CPU → `sandbox` giết bộ đọc sau 30 s, 17/180 lượt mẫu thật mất summary (dữ liệu chính vẫn đủ); sửa: bắt SIGTERM ghi summary. Đóng cửa sổ lab là dừng `sandbox run` (chạy qua `ssh -t`).
**Kết luận / bài học:** công cụ đo cũng tốn tài nguyên của chính thứ đang đo: phải xem `top` lúc chạy thật chứ không chỉ đo trễ. Đợt đêm 360/360 đạt, 0 phá máy, trễ strace thật ~1 s sau khi trừ lệch đồng hồ.
**Câu hỏi mở:** cho `sandbox run` chạy trong Ubuntu tách khỏi cửa sổ lab (tmux / nohup) để đóng nhầm không mất lượt; sar ARM vẫn trễ 12–19 s (định dạng sar cũ của image ARM); nâng máy ảo lên 8 vCPU (phương án C) chưa làm, cần Tâm đồng ý vì thay D13.

## 2026-10-24 — Chạy thử 80 mẫu lộ 4 lỗi mà rà soát trên laptop không thấy (Quang)

**Bối cảnh:** chạy tượng trưng 10 lành + 10 thật mỗi chip trước khi chạy hết (hết thì ~4 ngày).
**Vấn đề / quyết định:** (1) venv Ubuntu thiếu `dpkt` nên bộ đọc realtime chết ngay từ đầu ở mọi lượt, không ai thấy vì lượt vẫn "done" (strace/sar/pcap vẫn đủ); (2) lành tính lấy lại từ đầu manifest mỗi lần → chạy lặp đúng 10 bài cũ, không có bài Haiku; mẫu thật thì đúng (đạt thì sang `samples/done/`); (3) 1/10 lượt ARM pha 2 ra file 0 byte dù bản sống đủ → thêm `sync` trước khi tắt pha 1 (sau khi đã dừng thu nên không đổi số đo); (4) 1 mẫu Mirai MIPS phá `login.sh` nên pha 2 không vào shell: lỗi do mẫu, CIC cũng mất lượt kiểu này.
**Đã thử:** rà soát trước đó chỉ chạy cú pháp + lint trên laptop, nơi có sẵn `dpkt` / `pandas`, nên không lộ venv Ubuntu thiếu thư viện.
**Kết luận / bài học:** sửa gì chạm Ubuntu thì import thử mọi module trong đúng venv đó (kể cả qua sudo) và chạy test ở đó; lỗi "mềm" (realtime hỏng nhưng lượt vẫn done) phải có chỗ đếm, `sandbox rtstats` giờ làm việc đó.
**Câu hỏi mở:** Tâm cần thêm số nào cho RT4–RT8 ngoài `rtstats` (trễ theo sar / pcap từng bản ghi?); có chạy lại lượt hỏng do mẫu không.

## 2026-10-24 — Haiku từ chối prompt lành tính; tải Drive chậm do trễ mỗi file; probe chậm do chờ timeout (Quang)

**Bối cảnh:** cần thêm lành tính (CIC > 3.000/chip, mình có 11/chip), chưa có key OpenAI nên sinh bằng Claude Haiku (`claude -p`).
**Vấn đề / quyết định:** Haiku từ chối prompt dựng lại (lưu lượng định kỳ tới host trong/ngoài, im lặng khi lỗi, "variation seed" → giống khuôn mã độc né chữ ký). Giữ nguyên prompt bài báo, thêm system prompt nói đúng bối cảnh (tái tạo lớp lành tính của dataset, chỉ chạy trong sandbox cô lập) → viết bình thường. Gọi `claude -p` với `--setting-sources ""`, tắt hook, không tool, chạy ở thư mục ngoài repo để CLAUDE.md / hook của repo không lọt vào prompt. Tập `claude-haiku-5-5` là tập riêng theo D7.
**Đã thử:** `sandbox drive` 4 luồng: 0,57 file/s, không lỗi quota; zip ~40 KB nên cổ chai là trễ mỗi file của API Drive qua NAT VMware, 16 luồng → 2,3 file/s (laptop cùng thư mục ~6 file/s). Kiểm thật cô lập 53 s: mỗi máy ~4,5 s vì kết nối bị chặn phải chờ hết timeout 3 s, 12 máy lần lượt.
**Kết luận / bài học:** việc chờ mạng / timeout thì chạy song song là đủ, không cần đổi công cụ. Mã LLM sinh ~10 % lỗi build (thiếu include, gọi hàm không viết, ARM gcc 7.3 khắt khe hơn) → build.sh bỏ qua, ghi số.
**Câu hỏi mở:** sinh thêm tới ~3.000/chip không (thời gian chạy sandbox tăng theo); có dùng GPT-4.1-mini để khớp bài báo không.

## 2026-10-24 — Bật chạy mẫu thật; lành tính + thật chung hay tách; toolchain ARM cũ crash vì locale (Quang)

**Bối cảnh:** chuẩn bị chạy mẫu thật từ Drive cùng lành tính tự build.
**Vấn đề / quyết định:** Quang yêu cầu bật `SAMPLE_RUN_APPROVED=yes` (trước đó luật là chỉ bật khi Sab/GVHD đồng ý). Menu Chạy có 2 chế độ: chung 1 lượt (`--with-benign`, nhanh) và tách riêng (lành tính có kết quả trước, dừng / bật lại worker rồi mới chạy mẫu thật). Mỗi mẫu vẫn chạy trên image giải nén mới (`analysis.py` giải nén `image.zip` mỗi lần), nên "làm sạch" ở chế độ 2 là làm sạch worker / mạng giữa 2 lượt, không phải đĩa máy IoT.
**Đã thử:** build lành tính lần đầu trong Ubuntu: mọi file ARM lỗi `loadlocale.c Assertion ... Internal error` do `as` của SDK OpenWrt 18.06 (glibc cũ) đọc locale của Ubuntu mới; 3 nguồn `llm-prompted` thiếu `#include <sys/time.h>` lỗi trên cả 4 chip.
**Kết luận / bài học:** toolchain cũ thì chạy với `LC_ALL=C`. Heredoc của Git Bash qua công cụ làm hỏng `\` và `${`, nên script vá ghi bằng file chứ không bằng heredoc.
**Câu hỏi mở:** sửa 3 nguồn LLM lỗi (thêm include) hay giữ nguyên để đúng "mã do LLM sinh"? Cần GVHD xác nhận đã cho phép chạy mẫu thật.

## 2026-10-24 — Card NAT để lab tự cắm / rút; `tar --unlink-first` là nguyên nhân đồng bộ code luôn "lỗi" (Quang)

**Bối cảnh:** Ubuntu cần Internet lúc cài gói và kéo mẫu từ Drive, nhưng yêu cầu lab là cả máy không ra Internet khi chạy mẫu; trước đây phải vào VMware bỏ "Connected" bằng tay.
**Vấn đề / quyết định:** `vmrun -T ws connectNamedDevice/disconnectNamedDevice <vmx> ethernetN` cắm / rút card lúc máy đang chạy, SSH đi card Host-only nên không rớt (thử thật: Internet tắt / bật ngay). Lab cắm quanh đúng việc cần mạng, rút trước khi bật worker / chạy mẫu, không hỏi (đổi lại được, có in ra).
**Đã thử:** Đồng bộ code lần đầu với Ubuntu thật thì luôn báo lỗi: `tar --unlink-first` cố xoá cả thư mục đã có ("Cannot unlink: Directory not empty", mã 2) dù file vẫn giải nén. Kiểm bằng giữ file đang mở: GNU tar 1.35 mặc định đã xoá file cũ trước khi ghi (fd cũ thành "(deleted)"), đúng ý "script đang chạy đọc bản cũ" → bỏ cờ. Số inode không đổi không chứng minh gì (ext4 dùng lại số inode vừa giải phóng).
**Kết luận / bài học:** Code chưa từng chạy với máy thật (đồng bộ code) thì coi như chưa kiểm. Muốn biết file bị thay hay bị ghi đè thì giữ fd mở rồi xem `/proc/$$/fd`, không so số inode. bash: chạy từng màn trong `( set -e; ... )` để "bắt lỗi" mà vẫn giữ `set -e`; trong `if (...)` thì `set -e` bị bỏ qua.
**Câu hỏi mở:** lab.sh trên laptop Linux thật (tmux chia đôi, menu, e2e) chưa chạy thử; Git Bash không có vmrun nên chưa thử phần NAT của lab.sh.

## 2026-10-24 — TUI tự vẽ bằng PowerShell 5.1 vỡ liên tục → rich; vài lỗi "kiểm sai" trong sandbox_env (Quang)

**Bối cảnh:** Bảng theo dõi bên phải (Windows Terminal chia đôi), mỗi bước 1 màn, có hoạt ảnh.
**Vấn đề / quyết định:** Bản tự vẽ bằng PowerShell sập 3 lần liền: `$h` ghi đè `$H` và `$L` trùng `$l` (biến không phân biệt hoa thường), `$x = if (...) { $mảng }` mở mảng 1 lớp nên (chữ, màu) thành 2 đoạn, here-string trong file CRLF gửi sang bash có `
`. Tra mã nguồn mở: PwshSpectreConsole chỉ PowerShell 7; Textual quá nặng cho bảng chỉ đọc → chọn Python `rich` (Ubuntu đã dùng), bảng đọc `sandbox status --json` thay vì cắt cột theo vị trí.
**Đã thử:** Rà soát 2 trục (Standards / Spec bằng 2 agent riêng) bắt thêm: cài sandbox trong e2e không hỏi y/N, cài xong không kiểm, thử lại khi lượt cài cũ còn chạy sẽ cài song song (dpkg tranh khoá), kéo mẫu thật từ Drive trước khi biết có được phép chạy. `chk_rtsudo` luôn HỎNG dù đã cài: `cat` file sudoers 440 root bằng user thường. `scp` file từ working copy Windows (CRLF do autocrlf) làm hỏng `lib.sh` trong Ubuntu — đường đồng bộ chuẩn (`git archive`, autocrlf=false) không dính.
**Kết luận / bài học:** PowerShell 5.1 không hợp để vẽ màn hình; giao diện để Python/rich lo, PowerShell chỉ điều khiển. Hàm kiểm phải thử đúng năng lực cần (sudo -n -l lệnh đó) thay vì đọc file cấu hình. Không chép tay file từ Windows sang Linux; dùng SyncCode. Trước khi `pkill` trong máy dùng chung, kiểm tiến trình đó có phải của người khác đang dùng không.
**Câu hỏi mở:** lab.sh (laptop Linux) chưa có e2e theo màn / menu / bảng — nhóm có ai dùng laptop Linux không?

## 2026-10-24 — Bảng theo dõi e2e: chia pane Windows Terminal, không chia "màn" (Quang)

**Bối cảnh:** e2e chia bước có thanh tiến độ nhưng không thấy máy IoT đang làm gì; cần bảng realtime đặt cạnh các bước.
**Vấn đề / quyết định:** Thử 3 kiểu trên dữ liệu thật: (A) `wt split-pane`, (B) tmux trong Ubuntu, (C) tự vẽ 2 cột trong 1 console. Chọn A: các bước vẫn chạy trên laptop (bật máy ảo, kéo kết quả không chạy được trong tmux của Ubuntu như B), bảng dùng lại `sandbox watch` có sẵn, không phải tự vẽ màn hình như C.
**Đã thử:** `sandbox watch` ở nửa màn hình gãy dòng (9 cột ~115 ký tự) → bản hẹp. Biến môi trường để đánh dấu "đang là pane" không dùng được: pane mới do tiến trình Windows Terminal tạo, không thừa hưởng env → dùng cờ `-InPane`.
**Kết luận / bài học:** Bảng bên cạnh phải tự chờ / nối lại (màn 1 có thể đang bật máy, cài, đổi IP).
**Câu hỏi mở:** Máy không có Windows Terminal thì chỉ chạy không bảng — có cần kiểu C làm dự phòng không.

## 2026-10-24 — e2e "có rồi" nhưng chỉ là chuỗi lệnh, không tự sửa (Quang)

**Bối cảnh:** Dựng sandbox lần đầu trong Ubuntu thật từ laptop. Mục 8 e2e có sẵn nhưng Ubuntu chưa cài sandbox thì `sandbox start` hỏng im lặng; phải ssh vào cài tay.
**Vấn đề / quyết định:** (1) doctor/e2e không có bước cài sandbox vào Ubuntu → thêm FirstInstall (git bundle vì repo private, Ubuntu không clone được). (2) `Die` = `exit` nên mọi lỗi giữa e2e giết cả script → `Die` ném lỗi, e2e bắt từng màn và hỏi thử lại / sửa. (3) e2e kéo mẫu Drive trước khi biết chạy gì → hỏi trước, lành tính thì bỏ màn gửi mẫu.
**Đã thử:** Chạy install qua `ssh` thường: lần 1 dpkg bị ngắt giữa chừng (SSH rớt khi install đổi sang IP cố định .10, sau đó mọi apt báo "dpkg was interrupted"); lần 2 đóng cửa sổ ssh là install chết. → chạy dưới `nohup` + `tee` bỏ SIGHUP.
**Kết luận / bài học:** Lệnh dài trong máy từ xa mà chính nó đổi mạng thì phải sống sót khi SSH rớt. Kiểm cờ thật sự chạy: `sandbox check -y` chưa bao giờ chạy được (argparse REMAINDER không nhận cờ đứng đầu). Ngưỡng tự tính chỉ hạ mà không nâng lại sẽ kẹt (MAX_PARALLEL=1 sau khi VM lên 4 vCPU / 8 GB). Grep import thật của module (convert cần pyarrow mà venv không cài).
**Câu hỏi mở:** lab.sh chưa có e2e theo màn / menu mới (chỉ có FirstInstall) — có cần không, hay laptop nhóm đều Windows?

## 2026-10-24 — Tắt Hyper-V/VBS bằng script làm khoá đăng nhập Windows (Quang)

**Bối cảnh:** `lab doctor` tắt Hyper-V/VBS để VMware chạy thẳng trên VT-x. Lần sửa trước làm `bcdedit /set hypervisorlaunchtype off` ăn thật (trước đó lỗi im lặng) và thêm `Scenarios\WindowsHello Enabled=0`.
**Vấn đề / quyết định:** Máy có Windows Hello PIN + Enhanced Sign-in Security: khoá PIN nằm trong VBS. Khởi động lại không có hypervisor → PIN hỏng, Windows đòi internet tạo PIN mới, không đăng nhập được; phải vào WinRE đặt lại `hypervisorlaunchtype auto` và registry offline. Quyết định: tắt Hyper-V là **tuỳ chọn** (VMware 17 chạy được trên Hyper-V, chỉ chậm hơn), doctor chỉ LƯU Ý; chỉ tắt khi người dùng tự gỡ Windows Hello + `-ConfirmHelloRemoved` + ESS đã tắt; sao lưu trước, treo BitLocker, có `hyperv-restore` và hướng dẫn WinRE.
**Đã thử:** Cảnh báo cũ ghi "PIN vẫn dùng được" mà không kiểm; script không đọc ESS / BitLocker, không sao lưu, không có đường quay lại. Sau khi sửa tay trong WinRE còn lệch: khoá gõ sai `HypervisorEnforcedCodeIntegirity` (tạo khoá mới), `EnableVirtualizationBasedSecurity` vẫn 0 — README ghi chú gõ đúng chính tả và kiểm `Select\Current`.
**Kết luận / bài học:** Lệnh đổi cấu hình khởi động / bảo mật của Windows phải: kiểm phụ thuộc (Windows Hello ESS, BitLocker, Credential Guard, policy) trước, sao lưu giá trị cũ, có lệnh quay lại, và mặc định KHÔNG làm. Thử khô bằng hàm giả thay vì chạy thật. Không viết cảnh báo về hậu quả mình chưa kiểm.
**Câu hỏi mở:** Có cần tắt Hyper-V không: đo thử 1 lượt mẫu với Hyper-V bật vs tắt (trên máy không dùng Windows Hello) để biết độ lệch số đo. Máy Quang hiện `Scenarios\WindowsHello`=0, HVCI thật =0, VBS=0 — chưa đặt lại.

## 2026-10-24 — `$false.Count` = 1: lab tưởng máy ảo đã tắt vẫn đang chạy (Quang)

**Bối cảnh:** Chạy doctor 3 lần trên máy thật, lần nào cũng hỏi nâng 4 vCPU / 8 GB, "tắt mềm" 2 phút rồi báo chưa tắt được, `.vmx` không đổi — trong khi VMware không chạy máy nào.
**Vấn đề / quyết định:** `((& vmrun list) -match tên).Count`: có máy chạy thì vmrun in ≥ 2 dòng (mảng, `-match` lọc đúng); không có máy thì chỉ 1 dòng → chuỗi đơn, `-match` trả bool `$false`, mà PowerShell cho mọi giá trị đơn `.Count` = 1. Sửa: `@(& vmrun list) -match ...` (bọc đầu vào, không bọc kết quả: `@($false).Count` vẫn là 1).
**Đã thử:** Lần sửa trước nhắm "file .vmx bị khoá" — lỗi đó có thật nhưng không phải lỗi gặp lần này; log cho thấy chưa bao giờ tới bước sửa `.vmx`.
**Kết luận / bài học:** Đầu ra lệnh ngoài trong PowerShell là 1 chuỗi hoặc mảng tuỳ số dòng; đếm / lọc thì bọc `@()` trước. Thử cả trường hợp "không có gì" (0 máy chạy).
**Câu hỏi mở:** Hyper-V vẫn còn sau khi khởi động lại: `bcdedit {current}` không có `hypervisorlaunchtype` dù doctor đã "chạy" lệnh tắt — cửa sổ admin cũ luôn thoát mã 0 (lệnh cuối là `Start-Sleep`) nên không biết lệnh nào hỏng. Đã cho doctor ghi lỗi từng lệnh; chạy lại để xem bcdedit hỏng vì sao (hay bị Windows đặt lại do Windows Hello Enhanced Sign-in / KeyGuard).

## 2026-10-24 — Sửa .vmx ngay sau khi tắt máy: file còn bị giữ (Quang)

**Bối cảnh:** lab doctor nâng máy ảo 2 → 4 vCPU: tắt mềm, chờ `vmrun list` hết tên máy, rồi sửa `.vmx` → "being used by another process".
**Vấn đề / quyết định:** `vmrun list` hết tên máy trước khi `vmware-vmx` thoát hẳn và nhả `.vmx`. Chờ thêm tiến trình `vmware-vmx` của đúng máy, và `VmxSet` thử lại cả lượt đọc-sửa-ghi tới 30 s.
**Đã thử:** Bản đầu chỉ thử lại bước ghi; bước đọc lỗi thì PowerShell vẫn chạy tiếp (lỗi .NET là MethodInvocationException bọc IOException, `catch [IO.IOException]` không bắt) và ghi ra file chỉ còn 1 dòng. Lần chạy thật may dừng ở bước sao lưu nên `.vmx` của máy không hỏng.
**Kết luận / bài học:** Sửa file cấu hình phải đọc-sửa-ghi như một khối, kiểm nội dung đọc được (vd có `config.version`) trước khi ghi; thử với file bị khoá thật (job giữ khoá, chờ tới khi khoá có hiệu lực) thay vì tin là đã khoá.
**Câu hỏi mở:** Không.

## 2026-10-24 — Lấy user Ubuntu không cần mật khẩu; tail làm lab.ps1 lỗi (Quang)

**Bối cảnh:** Muốn lab tự điền `VM_USER` (không gõ tay) và tự nâng cấu hình máy ảo / khởi động lại Windows sau y/n.
**Vấn đề / quyết định:** Đọc thẳng file trong ổ ảo không làm được: `.vmdk` tách 12 phần, VMware khoá lúc máy chạy, Windows không đọc ext4 (có thể còn LVM). Chọn guestinfo của VMware: Ubuntu ghi `guestinfo.sbx.user/ip/repo` lúc khởi động (`setup/guestinfo.sh`), laptop đọc bằng `vmrun readVariable` — cần open-vm-tools chạy trong máy. Máy hiện tại chưa cài nên lần đầu vẫn phải nhập user + mật khẩu 1 lần.
**Đã thử:** `tail -F lab.log` từ Git Bash trong lúc lab.ps1 chạy → `Add-Content` báo "file is being used by another process" màu đỏ liên tục; `try/catch` không bắt vì lỗi non-terminating. Sửa: mở file bằng `FileShare.ReadWrite`.
**Kết luận / bài học:** Trên Windows, theo dõi log của tiến trình khác có thể làm tiến trình đó lỗi; ghi log phải cho chia sẻ. `.vmx` của VMware trên Windows có `.encoding = "windows-1252"` và CRLF: sửa phải giữ nguyên.
**Câu hỏi mở:** Máy Ubuntu này (Desktop 24.04, DHCP 192.168.252.129) có vẻ chưa chạy `lab.sh install` (chưa có IP cố định) — cần cài sandbox trong đó trước khi mục 8 chạy được.

## 2026-10-24 — Bỏ Wazuh/Splunk; rà lỗi lab push / đồng bộ code (Quang)

**Bối cảnh:** Nhóm dùng forwarder có sẵn trong máy IoT (busybox `tail | nc`, `--realtime agent`) + luồng NDJSON cho máy biên, không cần SIEM riêng.
**Vấn đề / quyết định:** Gỡ hẳn Wazuh/Splunk (code, menu, cấu hình, luật, thí nghiệm đo); realtime chỉ còn ghi `live/events.jsonl` + `RT_EDGE`. Bước realtime khi chạy: Không / forwarder trong máy / đọc RAM. `sandbox.conf` cũ còn dòng `RT_SYSLOG`/`RT_HEC_*` thì bị bỏ qua, không lỗi.
**Đã thử:** Bắt lỗi rclone theo chữ "token" thì lỗi 404 (sai id thư mục) cũng bị báo là token hết hạn (log rclone có chữ token ở chỗ khác) → kiểm 404/403 trước, token theo cụm `oauth client` / `invalid_grant` / `empty token`.
**Kết luận / bài học:** Đồng bộ file vào máy đang chạy phải ghi inode mới (`tar --unlink-first`), không thì bash đang đọc dở script bị hỏng. Chép cấu hình có bí mật sang máy khác chỉ nối đúng mục cần, không ghi đè cả file.
**Câu hỏi mở:** Thí nghiệm `do_tre_wazuh_splunk` đã xoá (còn trong git history) — số đo 21/10 trong worklog vẫn giữ.

## 2026-10-24 — lab tự dò máy ảo / IP, đồng bộ code sang Ubuntu (Quang)

**Bối cảnh:** `lab` phải chạy hết 1 lượt từ menu (Windows hoặc Linux), không điền `lab.conf` tay, không vào Ubuntu `git pull`.
**Vấn đề / quyết định:**
- IP cố định `192.168.56.10` trong `lab.conf.example` sai trên laptop này: VMnet1 là 192.168.252.0/24 (VMware tự chọn subnet lúc cài). Thay bằng dò: hỏi vmrun/VirtualBox, rồi quét cổng 22 trên các mạng VMnet/vboxnet.
- Máy Ubuntu có 2 card (NAT 192.168.100.130 + Host-only 192.168.252.129), cả 2 mở cổng 22 → quét thôi không biết chọn. Chọn theo MAC trong `.vmx` / `showvminfo` khớp bảng ARP, ưu tiên card không phải NAT; không lẫn máy Wazuh/Splunk.
- `vmrun getGuestIPAddress` cần VMware Tools trong máy (máy này chưa chạy) nên chỉ là đường phụ.
- Đồng bộ code: `git archive` từ `git stash create` (có cả phần sửa chưa commit, giữ quyền chạy). Trên Windows `core.autocrlf=true` làm `git archive` ra CRLF → script bash trong Ubuntu hỏng; phải `-c core.autocrlf=false`.
**Kết luận / bài học:** Không giả định subnet Host-only; dò theo MAC của chính máy. Chép file từ Windows sang Linux phải kiểm xuống dòng.
**Câu hỏi mở:** File mới chưa `git add` không được đồng bộ (stash create chỉ lấy file đã theo dõi). Lần đầu vẫn phải nhập mật khẩu (và user) Ubuntu 1 lần để chép khoá SSH.

## 2026-10-24 — Tải mẫu: giới hạn từng nguồn, 760 hash còn thiếu (Quang)

**Bối cảnh:** Chạy `src/download_samples.py` cho 5.192 hash có link trong `mb_lookup.csv`, zip AES về `~/sandbox_samples`, đẩy lên Drive bằng `rclone copy` (bỏ file trùng tên + cỡ).
**Vấn đề / quyết định:**
- MalwareBazaar: tải tới 1.999 file thì `get_file` trả 429 "sample download requests has been ratelimited" (giới hạn tải riêng, `get_info` vẫn chạy; `X-Ratelimit-Remaining` không phản ánh). Script coi 429 là lỗi tạm (4 lần × 60 s mỗi hash) → kẹt ~4 phút/hash; dừng tay, chuyển nguồn khác.
- yaraify `api_error` = "Could not locate file on backend": có metadata, không còn file; thử lại vô ích.
- Hybrid Analysis 403: key Active nhưng Authorization Level "Restricted", cần xin vetted.
- Thử lại hash thiếu qua mọi nguồn, bỏ qua `found_in` (script nháp ngoài repo): urlhaus +214, MalShare +1, VirusShare +232 (~4,5 h vì 16 s/request). Tức `found_in` bỏ sót khá nhiều.
**Kết luận / bài học:** Tải nhiều thì nên đặt cờ dừng nguồn khi 429 lặp lại (như VirusShare 204) thay vì thử lại từng hash; `found_in` chỉ là gợi ý, không phải danh sách đủ. Drive nhận file nhỏ chậm (~2.000 file/40 phút).
**Câu hỏi mở:** 520 hash chỉ Hybrid chờ vetted; 239 hash chỉ yaraify coi như mất. Còn thiếu: Mirai 602, Unknown 130, DarkNexus 18, Generic 8, Gafgyt 2. rclone đang dùng client_id chung (ngừng trong 2026) → tạo client_id riêng nếu còn dùng Drive lâu.

## 2026-10-23 — Lịch chạy trên 1 Ubuntu, bỏ Unknown, máy biên là Ubuntu (Quang)

**Bối cảnh:** Chuẩn bị chạy mẫu thật (~10k hash) + lành tính cho pipeline của Tâm; chỉ có 1 VM Ubuntu (4 vCPU, 8 GB), phải giữ realtime.
**Vấn đề / quyết định:** D11–D13 trong `DECISIONS.md`. Script cũ chỉ giới hạn số máy theo RAM (8 GB → 4 máy); thêm giới hạn theo CPU (`CPU_RESERVE=1` → 3 máy). `sandbox queue` bỏ họ Unknown theo `hash_list.csv`. Đo x86 (RAM 512 MB, nặng nhất): 2 máy → strace đầu 3,2 s, sar 7,5 s; 3 máy (sau khi tăng tốc bộ đọc sar: dò header bằng numpy, nhớ trang đầu file) → 3,9 s / 5,5 s. Độ trễ nằm ở bộ đọc (đọc 512 MB RAM ~0,8 s, quét strace ~0,5 s mỗi vòng), không ở số máy.
**Đã thử:** Dò header sar bằng `bytes.find` mẫu nhiều byte 0: chậm (~2 s / 512 MB) vì vùng RAM toàn 0; regex trên cả vùng RAM để tìm dòng strace: chậm hơn quét theo trang (3 s so với 0,5 s).
**Kết luận / bài học:** CIC chạy theo đợt từng chip (2/23 ngày có >1 chip), ~3 máy cùng chip ghi sar cùng lúc (5–6 worker), ~100 mẫu/giờ; mã độc 2025, lành tính 01/2026. 1 Ubuntu 3 máy: ~43 mẫu/giờ, tải máy nhẹ hơn CIC → đặc trưng hiệu năng (syscall/120 s, `IAT`, `Rate`) có thể lệch dataset.
**Câu hỏi mở:**
- Đợt A cho pipeline của Tâm (đề xuất, chưa chốt): toàn bộ 347 mẫu ngoài Mirai + ~1.000 Mirai chia theo chip + ~1.000 lành tính, trộn mã độc/lành tính trong cùng đợt từng chip (C4), ~2,2 ngày. Toàn bộ (17.627 lượt bỏ Unknown) ~16 ngày.
- File mẫu (bỏ Unknown, `mb_lookup.csv` theo `main` 4f52be0, tức tìm được link tải): Mirai 4.035/7.602, ngoài Mirai 176/347 (DarkNexus 117/225, Gafgyt 34/69, Generic 21/47), tổng 4.211/7.949. 10k file trên Drive chưa đối chiếu.
- `ANALYSIS_DURATION=121` (dataset ARM/x86 120 dòng sar mỗi mẫu; ở 30 s ra 29 dòng): chưa chốt.
- Chờ `SAMPLE_RUN_APPROVED` (lab/GVHD) và khoá API GPT-4.1-mini cho lành tính.

## 2026-10-22 — Nối sandbox với khung realtime của Tâm; lỗi đọc RAM khi nhiều máy chạy (Quang)

**Bối cảnh:** Tâm xong khung `src/realtime/` (nhánh `dev`): đặc trưng cộng dồn, mô hình theo tầm E9, giao diện NDJSON mục 9. Cần biết sandbox gửi đủ cho khung đó chưa.
**Vấn đề / quyết định:**
- Thêm luồng NDJSON v1 (`cli/edge_ndjson.py`, `RT_EDGE`). sar gửi bản ghi đã giải mã (tên cột dataset) thay vì byte b64; pcap gửi cửa sổ 10 gói tính bằng `convert/pcap_windows.py`. Mốc 0 lấy giờ Ubuntu lúc worker gửi lệnh strace (`data/<sha>/strace_started`): đồng hồ máy IoT trôi −3…+14 s khi 4 QEMU chạy cùng lúc.
- Chạy thử 4 chip cùng lúc làm lộ nhiều lỗi mà lần đo trước (2 máy) không thấy: regex dòng strace trong RAM đòi đúng 2 dấu cách sau PID → ARM (PID 3 chữ số) 0 dòng từ RAM; dòng vắt 2 trang bị bỏ rồi tới muộn từ đĩa → sai thứ tự, lệch ~20 cửa sổ mỗi dòng; sar từ RAM chờ header trên đĩa (~30 s), lấy trang đĩa đủ cỡ nhưng chưa ghi (toàn 0), suy vị trí bản ghi theo giờ (sai khi sar nhảy giây), và dò header trên mọi byte (x86 512 MB: 10 s mỗi vòng). Worker CIC bật QEMU pha 2 khi QEMU pha 1 chưa nhả `tap0` → mất cả 2 log.
**Đã thử:** Chụp RAM QEMU giữa pha 1 rồi dựng lại offline để tách lỗi dựng với lỗi vòng đọc; trộn trang `sar.out`/`strace.log` thật vào "RAM" giả để thử (đủ, trùng từng byte).
**Kết luận / bài học:** Số đo realtime phải đo ở đúng mức tải sẽ chạy thật (nhiều máy cùng lúc), không chỉ 1–2 máy. File pha 2 của CIC mất đuôi khi máy bận (có lượt còn 57/214 dòng strace): dữ liệu sống đầy đủ hơn file mà dataset dùng. Mô hình E9 Mirai/lành tính báo động gần hết lượt lành tính của sandbox (lối tắt theo môi trường, như D5/C4 của Tâm).
**Câu hỏi mở:** Dùng dòng strace sống (đầy đủ hơn) hay file pha 2 (giống dataset) cho tập train của sandbox; chọn lại ngưỡng E9 trên lành tính sandbox hay bỏ cột sar phụ thuộc môi trường (Tâm quyết).

## 2026-10-22 — convert/, lành tính, forwarder trong máy; lỗi x86 khi boot song song (Quang)

**Bối cảnh:** Làm bộ chuyển log → bảng giống dataset (`emu/sandbox/convert/`), lành tính tự build (`benign/`), realtime bằng forwarder trong máy, rồi chạy lành tính 4 chip.
**Vấn đề / quyết định:**
- sar giải mã bằng `sadf` 12.7.9 build trên Ubuntu (không dùng sysstat trong máy IoT): 11.6.0/12.7.5 thiếu `memory.shared`, gọi `retrseg` là `retrans`; 12.7.8/12.7.9/12.8.0 ra đúng cột dataset, 12.8.0 ra sau bài báo → chọn 12.7.9. File ARM nâng định dạng `sadf -c` trước.
- pcap theo `pcap2csv` CICIoT2023 (bài báo tr. 9): cửa sổ 10 gói, mô phỏng cắt 10 MB của `tcpdump -C 10`; giữ cả lỗi của bản gốc (LLC = IPv). Mode hoà lấy số nhỏ.
- Lành tính build động bằng toolchain OpenWrt từng chip (12 syscall đầu của mọi mẫu Benign cho thấy nạp `libgcc_s.so.1`).
- `sandbox run --benign` không cần `SAMPLE_RUN_APPROVED` (chỉ chạy ELF tự build, đúng sha256 trong manifest), vẫn kiểm cô lập.
- Forwarder trong máy (`--realtime agent`) và mô hình khác bài báo đi vào tập riêng (`features/_agent`, `_model-<mô hình>`), không trộn tập sạch. `convert/sar_agent.py` trừ phần forwarder khỏi cột mạng sar theo gói thật trong pcap, dò lệch đồng hồ máy IoT ↔ Ubuntu bằng độ khớp số gói gửi mỗi giây; CPU, ldavg, pgtbl, bộ nhớ không trừ được.
- x86 hỏng 3/4 lượt (thiếu `strace.log`, có lượt thiếu cả `sar.out`): CIC chỉ chờ prompt mạng 20 s ở x86 (prompt này không bao giờ in ra). 3 máy x86 boot song song không KVM thì sau 20 s máy còn `root@(none)`, chưa có `br-lan` → gán IP hỏng → không tải được mẫu (pha 1) / không tải log lên (pha 2). Sửa worker: hết 20 s thì chờ trong máy tới khi cổng bridge ở trạng thái forwarding (tối đa 120 s), trước mọi lệnh của CIC (`worker/CHANGES.md`). Thêm: `sandbox` gửi mẫu ngay khi tiến trình worker có mặt nhưng uvicorn chưa nghe cổng → chờ `/healthcheck`.
- Cùng gốc: selftest 4 chip cùng lúc làm MIPS/MIPSEL bỏ lượt sau 44 s (prompt mạng bắt buộc, `qemu_timeout=30`). Sửa: hết giờ thì chờ thêm tối đa 120 s cùng prompt, không gửi thêm lệnh vào máy.
- `sandbox_net.sh verify` thỉnh thoảng báo hỏng "route mặc định" khi nhiều worker cùng bật: `grep -q` thoát ở dòng khớp đầu, `ip` ghi dòng sau bị SIGPIPE, `pipefail` biến thành lỗi. Bỏ `-q` trong các pipeline của script này.
- Trừ forwarder khỏi sar: canh theo giây nguyên thì lệch 1 s giữa chừng (sar lấy mẫu trôi dần trong giây, có giây bị nhảy) → hơn 100 ô âm mỗi lượt. Dùng `uptime_cs` trong header bản ghi sar.out (10 ms) để có thời điểm lấy mẫu thật; thêm 2 điều chỉnh đo được: `br-lan` không tính 14 B header khi nhận, softnet đếm 2 lần mỗi gói nhận qua bridge. Còn 0–50 ô âm mỗi lượt, ở vài giây sát lúc lấy mẫu.
**Đã thử:** Selftest x86 (1 máy) không lộ lỗi vì boot < 20 s; chỉ lộ khi chạy theo đợt nhiều máy x86.
**Kết luận / bài học:** Thời gian chờ cố định của CIC giả định 1 máy mỗi container; chạy nhiều máy QEMU cùng lúc phải kiểm lại mọi chỗ chờ cố định. Lượt hỏng vẫn bị luật bài báo loại, nhưng phải tìm nguyên nhân thay vì chấp nhận tỉ lệ hỏng. `grep -q` sau `|` trong script có `pipefail` là lỗi chập chờn.
**Câu hỏi mở:** CIC có gặp cùng lỗi x86 không (tỉ lệ x86 trong dataset thấp hơn chip khác?). Prompt lành tính nguyên văn của bài báo (chưa có PDF).

## 2026-10-21 — Chọn trong script thay cho cờ; Wazuh cần JSON trần (Quang)

**Bối cảnh:** Nhóm không muốn nhớ cờ (`--inetsim`, `--realtime`, `-Inetsim`...) và không muốn chữ "SIEM": chỉ có Wazuh hoặc Splunk.
**Vấn đề / quyết định:** Mọi lựa chọn hỏi trong menu bằng số; cài đặt realtime lưu trong `sandbox.conf` của Ubuntu (laptop sửa qua `sandbox conf set`, chỉ khoá `RT_*`, giá trị kiểm chặt vì file được bash `source`). Cờ chỉ còn cho script tự động.
**Đã thử:** Gửi Wazuh theo kiểu syslog có header (`<134>... iot-sandbox: {json}`, cả RFC 5424 lẫn 3164) thì `wazuh-logtest` báo "No decoder matched": decoder `json` có sẵn chỉ bắt dòng bắt đầu bằng `{`. Đổi sang JSON trần: Wazuh 4.14.9 thật ra đủ cảnh báo, Splunk 9.3.1 thật index đủ.
**Kết luận / bài học:** Đích gửi phải thử với phần mềm thật, máy nhận giả chỉ kiểm được giao thức, không kiểm được Wazuh có hiểu hay không.
**Câu hỏi mở:** Như handoff mục 8.6 (keep hay dirty, Wazuh hay Splunk, có gửi hết strace không).

## 2026-10-21 — Realtime: forwarder phía Ubuntu thay vì agent trong máy IoT; 1 lệnh mỗi OS (Quang)

**Bối cảnh:** Nhóm muốn mọi chức năng nằm trong 1 script, chỉ chia Windows / Linux, và muốn realtime kiểu agent trace rồi forward sang Wazuh hoặc Splunk (1 VM riêng, headless).
**Vấn đề / quyết định:** Giữ các file bên trong, nhưng người dùng chỉ gọi `lab.sh` (Linux, tự biết đang ở laptop hay trong Ubuntu) hoặc `lab.ps1` (Windows). Không cài agent vào máy IoT: image OpenWrt 32-bit không có Wazuh agent / Splunk UF, agent làm lệch sar/strace, thêm gói vào pcap và cần mở đường mạng (trái README mục 4). Forwarder chạy trên Ubuntu, đọc đĩa ảo + pcap, gửi syslog (Wazuh) / HEC (Splunk) sang VM SIEM; máy IoT vẫn không tới được VM đó (probe kiểm). Cách hạ thời gian ghi đĩa để là tuỳ chọn (mặc định tắt), worker ghi giá trị vào `run.json`.
**Đã thử:** Đọc thẳng image chỉ đủ cho ARM; MIPS/MIPSEL/x86 gần như không thấy dòng mới vì cỡ file nằm trong journal ext4 (lần thử trước chỉ thử ARM). Chép thưa image ra `/dev/shm` rồi replay journal trên bản chép chỉ tốn ~0,06–0,09 s nên để mặc định. Script đo lần đầu đọc sai `sadf` vì sysstat 12.x tô màu tiêu đề → `S_COLORS=never`.
**Kết luận / bài học:** Thử 1 chip chưa đủ để kết luận cho cả 4 (khác kernel, khác ổ ảo virtio/IDE). Hạ `dirty_expire` không chỉ lệch nhóm disk mà còn lệch `memory.dirty`. Số trễ phải đo mỗi lượt đọc (độ cũ của dòng mới nhất), không chỉ lúc có dữ liệu mới, kẻo ra số lạc quan.
**Câu hỏi mở:** Keep hay dirty; Wazuh hay Splunk; có gửi hết strace lên SIEM không (handoff mục 8.6).

## 2026-10-21 — Chạy theo đợt từng chip, nhiều máy mỗi chip, mạng giả tuỳ chọn (Quang)

**Bối cảnh:** Làm mục 4 của `docs/handoff_2026-10-21_realtime.md`: phần mạng đã chia theo máy (`arm`, `arm-2`...) và có netns gateway + INetSim, nhưng lệnh `sandbox`, script cài và `lab` vẫn theo chip.
**Vấn đề / quyết định:** `sandbox run` mặc định chạy theo đợt từng chip như dataset CIC (hết chip này mới sang chip khác, mỗi lúc tối đa `min(SLOTS_PER_CHIP, MAX_PARALLEL)` máy), có `--chips-parallel` để chạy như cũ; `selftest` vẫn chạy 4 chip song song cho nhanh. Thêm `--gap` (mặc định 0) để thử khoảng cách 24–27 s giữa hai lần bắt đầu như CIC, chưa bật mặc định vì nhóm chưa chốt. Mạng giả chỉ bật khi gọi `--inetsim`, mỗi mẫu bật/tắt riêng, log về `runs/<chip>/<sha>/inetsim/`, `run.json` ghi `fake_net` để tách tập. Worker máy 2.. chỉ bật khi tới đợt chip đó, xong thì tắt (đỡ RAM); chỉ máy 1 bật lúc khởi động. `ensure_net` gọi thẳng `sandbox_net.sh up <máy>` thay vì restart `iot-sandbox-net.service`, vì restart dừng mọi worker (BindsTo) và `down --force` mọi máy, kể cả máy đang chạy mẫu.
**Đã thử:** Container Ubuntu 24.04: dựng 3 máy, verify + probe đạt; logic chia mẫu kiểm bằng bài thử giả lập worker (đồng hồ giả). Chưa chạy được worker + QEMU thật qua đường mạng mới (thư mục dữ liệu thử đặt dưới `/tmp` thì worker mất đường dẫn vì `/tmp` riêng; sau đó không còn quyền chạy lệnh root trong môi trường thử).
**Kết luận / bài học:** Thư mục dữ liệu (`SBX_VAR`) không được nằm dưới `/tmp`: `sandbox_worker.sh` bind `/tmp` riêng cho mỗi máy. Cùng SHA-256 không được chạy chồng trên 2 máy (worker dùng chung `data/<sha>/`), `dispatch` tự xếp lần lượt.
**Câu hỏi mở:** Như handoff mục 6, thêm: có dùng `--gap` cho giống dataset không; tập chính chạy cô lập hay `--inetsim`.

## 2026-10-20 — Lấy số đo trong máy ảo về máy chủ (Quang)

**Bối cảnh:** Req yêu cầu phát hiện "đáp ứng thời gian thực", nên môi trường phải cho đo được độ trễ, RAM đỉnh, thời gian nạp mô hình và số khung bị từ chối trong máy ảo. Lấy file ra khỏi máy ảo thì Linux và Windows (WSL2) phải làm khác nhau.
**Vấn đề / quyết định:** Không lấy file ra khỏi máy ảo. Số đo đi về máy chủ qua kết nối TCP sẵn có (khung chào: `load_ms`, `rss_peak_kb` đọc từ `VmHWM` trong `/proc/self/status`, `rejected_total`) và ghi ở `outputs/results/demo/`. Trong máy ảo chỉ in sự kiện ra console để xem và gỡ lỗi (Python của OpenWrt không có `logging`). Số đo trên WSL2 và trên Linux không gộp chung một dòng so sánh, vì QEMU trong WSL2 chạy chậm hơn. Phần ghi và tính số liệu (`detector.py`, `replay_feeder.py`) thuộc pipeline của Tâm.
**Đã thử:** Chưa build, mới ghi vào spec và plan.
**Kết luận / bài học:** Đưa số đo qua kết nối có sẵn thì Linux và Windows làm giống nhau. Giới hạn của môi trường (đã ghi vào spec): console máy ảo không được lưu (cần thì dùng `script -c "bash emu/run_vm.sh ARM qemu" .../console.log`); `VmHWM` chỉ tính cho tiến trình cuối, nên lần chạy có khởi động lại không dùng để báo RAM đỉnh; thời gian xử lý do thiết bị biên tự báo.
**Câu hỏi mở:** Trên thiết bị thật cần đo đối chiếu thời gian xử lý.

## 2026-10-20 — Thiết bị biên giả lập chạy Python thay C (Quang)

**Bối cảnh:** GVHD yêu cầu (2026-10-20): mô hình chạy trên môi trường ảo hóa, chỉ dùng Python, không dùng C/C++/C#. Môi trường lúc đó đang dựng cho C (toolchain OpenWrt, `detectord`).
**Vấn đề / quyết định:** Môi trường chạy mô hình bằng Python có sẵn trong gói của OpenWrt, chỉ dùng thư viện chuẩn: `setup_env.sh` tải gói Python cho từng máy ảo (ghim SHA-256), bỏ toolchain C. Theo đề xuất máy biên của Tâm, ARM là thiết bị biên chính (Tâm: 1 thiết bị biên ARM), MIPSEL, MIPS, x86 là mở rộng. Spec, báo cáo, REVIEW bỏ hẳn C, chỉ ghi một dòng là không dùng theo yêu cầu GVHD.
**Đã thử:** Kiểm môi trường bằng mô hình thử (LightGBM 100 cây, 50 đặc trưng, dữ liệu tổng hợp, xuất ra Python thuần 415 KB chỉ cần `import math`). ARM (OpenWrt 18.06.1, Python 3.6.12): p50 0,9–1,1 ms, p99 2,3–3,7 ms, RAM đỉnh 18 MB. MIPSEL (OpenWrt SNAPSHOT, Python 3.11.16): p50 0,3–0,9 ms, p99 2,3–2,9 ms, RAM 6–20 MB; nạp mô hình lần đầu khoảng 7 s. Lệch tối đa so với LightGBM 5,6e-17 trên 200 dòng; 20/20 kết quả khớp trên cả hai máy ảo (số đo trên giả lập).
**Kết luận / bài học:** Môi trường đáp ứng được yêu cầu GVHD và thời gian thực của req với mô hình cây cỡ này. Toolchain C vừa dựng không còn dùng cho demo. Ràng buộc môi trường đặt ra cho pipeline: code chạy trong máy ảo phải chạy được trên Python 3.6 (ARM 18.06) và không có numpy/shap/lightgbm/logging, nên mô hình phải xuất ra Python thuần, còn SHAP chạy trên máy chủ. Thời gian đo trong QEMU chỉ dùng để so sánh tương đối.
**Câu hỏi mở:** Chưa thử Python trên máy ảo MIPS và x86. Chưa thử cả luồng trên Windows (WSL2).

## 2026-10-20 — Máy ảo đóng vai máy biên (gateway), không phải thiết bị IoT (Quang)

**Bối cảnh:** Tâm đề xuất kiến trúc 3 tầng (`docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md`): suy luận đặt ở máy biên (gateway), thiết bị IoT nằm ngoài phạm vi. Spec lúc đó lại gọi máy ảo OpenWrt là "thiết bị IoT giả lập".
**Vấn đề / quyết định:** Dựng máy ảo theo đề xuất này. Cùng một image OpenWrt dùng cho 2 vai: **máy biên** (vai chính, chạy mô hình; laptop đóng vai thiết bị IoT gửi dữ liệu) và thiết bị IoT giống CIC (chỉ khi cần thu thêm dữ liệu). Bỏ kiểm tra "mạng cô lập" khỏi spec vì demo chỉ phát lại đặc trưng, không chạy mã độc; thay bằng mở riêng cổng 9000 trên firewall OpenWrt.
**Đã thử:** ARM và MIPSEL, chuyển cổng 9000 của laptop vào máy ảo (`hostfwd`): laptop gửi/nhận được qua `127.0.0.1:9000`. Firewall khác nhau giữa các image: ARM 18.06 dùng iptables, các image còn lại dùng nft.
**Kết luận / bài học:** Máy biên thụ động chỉ tự thấy lưu lượng mạng, không tự thu được strace/sar của thiết bị khác, nên pipeline phải ghi rõ phần nào dùng dữ liệu thiết bị gửi lên. Không nhận là "chạy trực tiếp trên thiết bị IoT" (Tâm: `strace` dùng `ptrace` làm chậm tiến trình, mã độc có thể chống theo dõi, thiết bị chỉ có 32–64 MB RAM).
**Câu hỏi mở:** Không có.

## 2026-10-20 — Mạng máy ảo: từ chặn Internet sang giống CIC (`tap0` + NAT) (Quang)

**Bối cảnh:** Commit `e9575b4` chặn Internet cho máy ảo (`-netdev user,restrict=on`). Khi viết `setup_env.sh`, phần thu dữ liệu cần giống cách CIC đã ghi.
**Vấn đề / quyết định:** Dựng mạng giống CIC: `tap0` có IP `192.168.40.1`, bật `ip_forward`, NAT `MASQUERADE` cho `192.168.40.0/24`, bắt gói bằng `tshark -i tap0`. Chạy nguyên sandbox CIC với mẫu mã độc thật thì phải đặt `ALLOW_VM_INTERNET=false`.
**Đã thử:** Máy ảo MIPSEL hỏi DNS `8.8.8.8`, gói ra ngoài qua `eth0` đã NAT và có phản hồi. Máy có Docker cần thêm 2 luật `FORWARD` vì Docker đặt mặc định là DROP. So `tshark -i tap0` với `filter-dump` của QEMU (25 gói): cùng nội dung, nhưng `filter-dump` đệm gói ngắn lên 60 byte, lệch giờ cố định khoảng 0,24 s và ra pcap thay vì pcapng → `filter-dump` chỉ dùng dự phòng.
**Kết luận / bài học:** Bắt gói khác cách CIC thì đặc trưng có thể lệch so với dataset; muốn so được phải ghi giống CIC.
**Câu hỏi mở:** Máy cloud không ra Internet trực tiếp nên chưa thử tải trang web thật. Chưa thử `filter-dump` và mạng trên Windows.

## 2026-10-20 — Boot image CIC: MIPS không có FPU, đĩa `needs_recovery` (Quang)

**Bối cảnh:** Thử boot 4 image QEMU của CIC và chạy chương trình biên dịch chéo bên trong, để chuẩn bị script cài đặt.
**Vấn đề / quyết định:** File tĩnh build bằng gcc Ubuntu chạy được trên ARM và x86 nhưng MIPS/MIPSEL báo `Illegal instruction`: CPU 24Kc không có FPU còn glibc Ubuntu bản MIPS là hard-float (thêm `-msoft-float` thì ld báo lệch ABI). Chọn toolchain OpenWrt 24.10.8 target `malta` (gcc 13.3.0, musl, soft-float) vì cùng kernel 6.6 với image CIC.
**Đã thử:** qemu-user mặc định giả lập CPU có FPU nên không lộ lỗi, phải chạy `qemu-mipsel-static -cpu 24Kc` mới thấy. Toolchain OpenWrt: chương trình softmax 7 lớp chạy được cả bản tĩnh (244 KB) lẫn động (8,8 KB), khớp từng bit với x86. `root.ext4` của MIPS, MIPSEL, x86 có cờ `needs_recovery`: ghi file bằng `debugfs` mà chưa `e2fsck -fy` thì kernel phát lại journal và xoá file (đã gặp với x86). Phải chờ `br-lan` lên (MIPSEL khoảng giây 29) rồi mới đặt IP. Trong Docker, `apt-get install --no-install-recommends qemu-system-mips` thiếu ROM (`vgabios-cirrus.bin`, `efi-pcnet.rom`).
**Kết luận / bài học:** Phải thử trong image thật, không tin kết quả của qemu-user. Luôn `e2fsck -fy` trên bản sao đĩa trước khi ghi file vào. (Về sau đề tài bỏ C nên toolchain này không còn dùng cho demo, xem entry "Thiết bị biên giả lập chạy Python thay C".)
**Câu hỏi mở:** Chưa thử boot và Docker Desktop trên Windows.

## 2026-10-20 — Chung một tập test cho mọi mô hình (Quang)

**Bối cảnh:** REVIEW lần 2 (#2): LSTM tự chia train/test riêng, mô hình cây chia theo dòng, cả hai ghi chung `tree_models_comparison.csv` → F1 không so được với nhau (T3).
**Vấn đề / quyết định:** Chia **theo Hash** một lần trong `train_tree_models.py`, ghi `outputs/results/split.json` (`split_id` = sha1 của danh sách Hash test); LSTM đọc lại file này thay vì tự chia. LSTM vì vậy chỉ học trên Hash có đủ SAR+PCAP+STRACE (giống cây) — chấp nhận ít dữ liệu hơn để so công bằng. `select_best_model` cảnh báo nếu bảng có nhiều `split_id`. Gom siêu tham số vào `models.py` thay vì để `cross_architecture_test.py` import script khác. SHAP/permutation luôn chọn mô hình cây tốt nhất (`candidates=TREE_MODEL_FILES`).
**Đã thử:** Kiểm STRACE (MIPS): không có cột thời gian, chỉ `Hash/MalwareFamily/Arch` + 127 `Call_*`; 29.993.871 dòng, 4.308 Hash, đúng 4.308 khối liền nhau → mỗi Hash được ghi liền một mạch.
**Kết luận / bài học:** "Cùng tập test" phải được ghi ra file và có mã (`split_id`) thì mới kiểm được; nói miệng "cùng random_state" là chưa đủ vì hai script lọc dữ liệu khác nhau trước khi chia.
**Câu hỏi mở:** Thứ tự dòng trong khối của mỗi Hash có đúng là thứ tự thời gian không — cần xác nhận với mô tả dataset trước khi tính TTD (T7). Chưa kiểm 3 kiến trúc còn lại. Chưa có test so khớp C và Python.

## 2026-10-20 — Báo cáo "tham khảo Tâm" nhưng chưa xử lý hết cản trở (Quang)

**Bối cảnh:** User hỏi báo cáo tổng hợp đã giải quyết các cản trở trong `docs/research_notes/Tâm/tom_tat_nghien_cuu_trien_khai.md` chưa.
**Vấn đề / quyết định:** Rà ra báo cáo chỉ *nhắc* phần lớn cản trở chứ không đưa vào kế hoạch: mô hình chỉ PCAP và E4 chéo kiến trúc bị để "làm thêm"; sơ đồ gọi OpenWrt là gateway nhưng chấm bằng đặc trưng syscall (mâu thuẫn điểm 2 của Tâm); thiếu anti-tracing, rollback, kịch bản theo họ, vòng phản hồi, đo toàn đường. Quyết định tách demo thành B1 host-assisted và B2 chỉ PCAP, đưa E1–E4 vào phải làm, thêm bảng "cản trở → cách xử lý → nơi" ở mục 2 để truy vết.
**Đã thử:** Không có.
**Kết luận / bài học:** Ghi "theo Tâm" ở phần lý thuyết chưa đủ; mỗi cản trở phải có dòng tương ứng trong kế hoạch (mục 10), nếu không thì coi như chưa xử lý. Bảng truy vết giúp kiểm lại nhanh.
**Câu hỏi mở:** Bộ dữ liệu có phát hành PCAP gốc không (ảnh hưởng B2 tính đặc trưng trên gateway hay vẫn phát lại). B2 nhóm theo địa chỉ thiết bị — cần xác nhận parquet PCAP còn cột IP nguồn. Thời gian tăng khoảng 3 ngày (bước 2b + B2).

## 2026-10-20 — Gom tiền xử lý về 1 chỗ để chuẩn bị xuất sang C (Quang)

**Bối cảnh:** REVIEW kiến trúc chỉ ra tiền xử lý viết 3 lần, 3 bản khác nhau; muốn xuất mô hình sang C thì C phải tạo đúng vector đặc trưng như Python.
**Vấn đề / quyết định:** Chỉ fit (mean điền NaN, lọc NZV, danh sách nhãn) trên train trong `preprocess.fit_transform`, kết quả là `contract` dạng dict → lưu `outputs/models/feature_contract.json` để C đọc. `data_loader` không điền NaN nữa. Đổi tên cache thành `tabular_raw_*` để không dùng nhầm cache cũ đã rò rỉ. LSTM: chia theo Hash rồi mới fit `StandardScaler`.
**Đã thử:** Lần đầu sửa xong thì user yêu cầu roll back để xem lại, sau đó làm lại y hệt.
**Kết luận / bài học:** Hold-out cây trước đây dùng mean toàn bộ dữ liệu rồi `fillna(0)` → số liệu cũ hơi lạc quan; khi chạy lại, kết quả có thể giảm nhẹ, đó là số đúng hơn chứ không phải lỗi.
**Quyết định thêm:** Đã thử chạy lại `train_tree_models.py` rồi dừng giữa chừng (lúc đang đọc STRACE, chưa ghi file nào): dự án đang ở mức nghiên cứu, chưa train lại.
**Câu hỏi mở:** Chưa chạy lại pipeline trên dữ liệu thật, số liệu cũ (nếu có) vẫn là số bị rò rỉ. Scaler của LSTM chưa vào contract — cần khi xuất LSTM. Test "C và Python cùng nhãn" chưa viết.
