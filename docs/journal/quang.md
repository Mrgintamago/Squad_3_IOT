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

## 2026-12-23 — Đường hầm realtime lỗi khi bấm Chạy trên dashboard (Quang)

**Bối cảnh:** chạy menu 8 → dashboard → Chạy; realtime hay không lên (không có `ssh -R 9900`).
**Vấn đề / quyết định:** dashboard.log: `ubuntu_tun()` (ssh `ss -ltn | grep -c 9900`) quá 20 s → `TimeoutExpired` không bắt,
cả yêu cầu Chạy hỏng trước khi mở đường hầm. Nhật ký sshd: phiên đó mở lúc 06:32:25 nhưng không có dòng đóng → client
ssh.exe không ngắt dù lệnh xong ngay. Chọn sửa phòng thủ: `ssh -n` + stdin DEVNULL (dashboard chạy cửa sổ ẩn, ssh.exe kế
thừa stdin console), ServerAlive, hết giờ trả mã 124 chứ không ném lỗi, `ubuntu_tun` hỏi lại 1 lần.
**Đã thử:** tái hiện bằng 45 lệnh ssh 3 luồng song song và 36 lệnh song song lúc đang mở cửa sổ console mới (giống live.py):
không lần nào treo (chậm nhất 0,78 s) → nguyên nhân stdin là giả thuyết, chưa chứng minh.
**Kết luận / bài học:** mọi lệnh ssh gọi từ tiến trình không có người (dashboard, vòng lặp đường hầm) phải có `-n` /
stdin DEVNULL và không được để hết giờ làm sập yêu cầu.
**Câu hỏi mở:** nếu còn treo sau bản sửa thì bắt lại lúc treo: `ss -tnp` ở Ubuntu + danh sách ssh.exe trên laptop.

---

## 2026-12-21 — "Bật lab SSH lỗi / nối lâu": lỗi ở phía laptop, không phải SSH (Quang)

**Bối cảnh:** mấy hôm nay bật lab hay báo SSH không được hoặc chờ lâu.
**Vấn đề / quyết định:** đo trước khi sửa. Nhật ký sshd trong Ubuntu ngày 19/12: 14.978 lần đăng nhập (bảng theo dõi 1,5 s +
dashboard 5 s mỗi lần mở SSH mới), chậm nhất 0,09 s, không lần nào quá hạn → sshd và mạng Host-only ổn. Lỗi thật: (1) chạy
`lab.ps1` ở worktree `Squad_3_IOC_bcck` chưa có lab.conf → lấy từ example (`VM_USER=sandbox`, IP .56.10), log sshd ghi
"Invalid user sandbox"; (2) máy đang tắt vẫn thử SSH (chờ 5 s) rồi dò IP; (3) lúc chờ boot cứ 15 s chạy FindIp (quét mạng,
Get-NetNeighbor lần đầu ~5 s), chặn vòng lặp cả khi sshd đã nghe ở đúng VM_IP. Sửa cả ba trong `lab.ps1`.
**Đã thử:** đo từ máy tắt đến SSH được: bản cũ 50,9 / 50,2 s, bản mới 30,6 s (Ubuntu tự boot tới sshd ~25 s).
**Kết luận / bài học:** lab.conf nằm theo từng worktree, mỗi worktree mới là một lần cấu hình sai; nay tự chép từ worktree khác.
Thấy "SSH lỗi" thì xem `journalctl -u ssh` trong Ubuntu trước: biết ngay lỗi nằm ở phía nào.
**Câu hỏi mở:** `lab.sh` (bản Linux) có cùng vòng chờ, chưa sửa vì nhóm chạy trên Windows.

## 2026-12-15 — Demo trực tiếp: console máy IoT + hành vi gắn nhãn (Quang)

- **Quyết định:** "thấy mã độc chạy trong máy ảo" lúc đang chạy = đặt cạnh nhau console của chính máy IoT (`root@OpenWrt`, lệnh
  `strace ... ./exec`) và hành vi gắn nhãn từ strace sống. Nhãn sống dùng đúng hàm của trang hồ sơ (`label_line`), không viết
  luật thứ hai, để demo và trang xem lại không bao giờ nói khác nhau.
- **Giới hạn đã chấp nhận:** Phần I không có strace sống (máy IoT chỉ ghi file, đọc ra ở pha 2) nên chỉ có console; muốn thấy
  nhãn theo giây phải chạy Phần II. Console đi theo nhịp hỏi Ubuntu 5 s (hỏi dày hơn thì giành CPU của máy IoT, đo 26/10).
- **Câu hỏi mở:** chạy mẫu nào lúc bảo vệ (nên là mẫu đã biết chắc có quét sớm trong 10 s đầu, như Mirai ARM đợt 25/10).

## 2026-12-15 — Trình bày "mã độc chạy thật, trong máy ảo" bằng log sẵn có (Quang)

**Bối cảnh:** chuẩn bị bảo vệ; GVPB dễ hỏi "mã độc có chạy thật không, có chắc nằm trong máy ảo không", mà ta chỉ có bảng số.
**Vấn đề / quyết định:** không thu thêm gì: `qemu.log` (console máy IoT do worker ghi) đã là bằng chứng "trong máy ảo" mạnh nhất
(nhân ARMv7 / MIPS khởi động, OpenWrt, `root@OpenWrt`, IP 192.168.6x.3); `strace -y -yy` đủ để gắn nhãn hành vi bằng ~13 quy tắc;
trang xem lại tự chứa là phương án chính, demo trực tiếp chỉ là phần thêm (phụ thuộc lab trong phòng bảo vệ).
**Đã thử:** căn giờ pcap theo "gói đầu tiên ≈ lời gọi mạng đầu tiên" lệch 5 s (gói đầu của máy IoT là của CIC, trước `execve`) →
căn theo IP đích chung đầu tiên giữa strace và pcap (lệch còn 0,05 s). Tóm tắt kiểu "hỏi DNS = tìm máy chủ điều khiển" sai với
lành tính → chỉ ghi điều log cho thấy, không suy diễn.
**Kết luận / bài học:** câu chữ trên trang trình bày phải trung tính, mỗi nhận định trỏ được về dòng log; lượt mẫu ARM tháng 10 chỉ
quan sát 30 s và mạng INetSim (cấu hình cũ) → bản trình bày phải dùng lượt cấu hình chuẩn.
**Câu hỏi mở:** chọn lượt nào của đợt 7/12 để trình bày (cần bật Ubuntu kéo thư mục thô); có làm demo trực tiếp (US3) không.

---

## 2026-12-06 — Cấu hình tốt nhất chỉ nằm trong script thí nghiệm (Quang)

**Bối cảnh:** rà phần sandbox trước khi chốt báo cáo.
**Vấn đề / quyết định:** D18 / D20 chỉ được bật theo lượt (`run_resp.sh DNS6=1 NB=1 NTPOFF=x86 TAM_CONF=SLOTS_X86=1`),
mặc định repo giữ bản 27/10 "tới khi chạy hết hàng đợi". Dashboard / menu lab đọc mặc định → ai cài mới hoặc chạy demo từ
dashboard ra dữ liệu chưa hiệu chỉnh, khác số trong báo cáo. Đổi mặc định ngay, lấy đúng giá trị từ `run.json` đợt 2/11, 3/11.
**Đã thử:** —
**Kết luận / bài học:** cấu hình đã chốt phải về mặc định ngay khi chốt, không chờ một lượt chạy lớn; nguồn thật là `run.json`
(ghi cấu hình từng lượt), không phải comment trong conf.
**Câu hỏi mở:** `~/sandbox_var/responder.conf` và `sandbox.conf` trên Ubuntu có đè mặc định không — kiểm lần bật Ubuntu tới.

---

## 2026-12-01 — C và F của D22 trên sandbox: không bộ nào hơn bo100_nosar (Quang)

**Bối cảnh:** Thuyên đề xuất D22 (bộ nền F = 276 cột strace dùng chung, hoặc C = 40 strace + 22 pcap), giao Quang chấm cả hai
trên sandbox vì trên CIC không tách được.
**Vấn đề / quyết định:** chấm qua đúng đường chạy sống thay vì bảng tiền tố offline, để số so thẳng với 36/37, 10/40 (mốc chấm
lại khớp cả 3/11 và 2/11 → đường chấm đáng tin). Phát hiện Mirai đếm trên mọi lượt: lượt strace < 119 dòng mà bộ không có pcap
là bỏ lọt thật, không được loại khỏi mẫu số.
**Đã thử:** F, C bản đầy đủ: báo ở cửa sổ syscall đầu (0,08 s) → học chỉ báo khởi động, lành tính tự build báo nhầm 14–29/40.
Bỏ 100 syscall đầu: F_bo100 báo nhầm ngang mốc nhưng ARM nhiều lượt Mirai quá ngắn, không pcap bù → bỏ lọt 26 %. C_bo100
vẫn báo nhầm 7–10/10 mỗi chip: 22 cột pcap của C là các cột lệch dataset nhiều nhất (KS D pcap 0,26–0,40).
**Kết luận / bài học:** cột "tốt nhất trên CIC" không chuyển sang được môi trường khác; bỏ syscall khởi động và giữ pcap (đúng
thiết kế D19) là cái giữ được cả báo nhầm thấp lẫn bắt Mirai. Luồng strace sống không phải giới hạn: cho đủ 276/276 cột F.
**Câu hỏi mở:** nhóm duyệt D23 (đề xuất giữ `bo100_nosar`); lành tính chỉ 40 chương trình lặp lại ở 3 đợt nên chênh 1–2 lượt là
nhiễu; nửa "giữ lại" chưa dùng.

---

## 2026-12-01 — Nhánh local bị viết lại lịch sử, dọn lại không force-push (Quang)

**Bối cảnh:** Thuyên đẩy `feature/analysis` (bàn giao D22). Muốn nhận về và đẩy việc 8–15/11 lên thì thấy `feature/realtime`
local lệch origin 182 / 189 commit dù nội dung tới 5/11 gần như trùng: lịch sử local đã bị viết lại (mã commit khác hết).
**Vấn đề / quyết định:** không force-push (đè mất 4 commit tài liệu 5/11 trên origin). Dựng nhánh mới từ origin, cherry-pick
đúng 11 commit chỉ có ở local (so theo tiêu đề + so nội dung), xung đột duy nhất ở sơ đồ 3.2 thì giữ bản 5/11 (vẽ rõ hơn, có
bảng). `main` = `feature/analysis` (đã chứa `dev`) + `feature/realtime`, kiểm mọi nhánh là tổ tiên của `main` và pytest đạt
trước khi đẩy. Mỗi bước có tag `backup/*-20261201`.
**Kết luận / bài học:** trước khi đẩy, kiểm `git merge-base` với origin; lệch lớn mà nội dung giống là dấu hiệu viết lại lịch
sử, xử lý bằng cherry-pick lên origin chứ không force. Làm trong worktree riêng để thư mục đang làm không bị đụng.
**Câu hỏi mở:** Tâm (`dev`) và Thuyên (`feature/analysis`) nên gộp `main` về nhánh của mình trước khi làm tiếp.

---

## 2026-11-15 — Dashboard báo "Chưa SSH được" khi Ubuntu chỉ đang bận (Quang)

**Bối cảnh:** chạy thử đường demo bằng `lab.ps1` → 8 trước buổi trình bày. Ubuntu vừa bật và vừa cắm card NAT để lấy mẫu
từ Drive, nên `unattended-upgrades` và `snap` chạy nền, load average 9–11.
**Vấn đề / quyết định:** `fetch_once` của dashboard mỗi vòng ghi đè cả trạng thái. Chỉ một lần SSH quá hạn
(ConnectTimeout 3 s, giới hạn 20 s) là đặt `ssh=False` và xoá luôn log, đường hầm, nên UI báo "Chưa SSH được" và nút Chạy bị
chặn, dù SSH tay vẫn vào được. Sửa: trượt dưới 3 lần liền thì giữ số liệu lần trước. Dashboard do `lab.ps1` mở ở cửa sổ ẩn
nên mọi lỗi mất dấu: nay stderr ghi ra `emu/sandbox/dashboard.log`.
**Đã thử:** một lần nút Chạy đóng kết nối mà không trả lời, mở lại dashboard thì hết, dựng lại theo đúng cách `lab.ps1` mở
cũng không lặp lại được. Chưa rõ nguyên nhân, lần sau xem `dashboard.log`.
**Kết luận / bài học:** trạng thái lấy qua mạng thì một lần lỗi chưa phải là hỏng; tiến trình chạy ẩn phải có log.
Ổ Ubuntu cũng đầy (2,7 GB < 3 GB): dọn log hệ thống + cache apt / pip được 2,5 GB, không đụng dữ liệu chạy.
**Câu hỏi mở:** `runs/` (9,8 GB) và `live/events.jsonl` (3,3 GB) chỉ có trên Ubuntu từ 27/10: nén, kéo về laptop rồi mới
xoá. Selftest MIPS có báo động pcap ở 127 s (luật 1 nguồn, luật `any` không báo).

---

## 2026-11-08 — Menu demo realtime chấm bằng mô hình không có lớp lành tính (Quang)

**Bối cảnh:** chuẩn bị demo luồng thời gian thực cho GVHD qua menu `lab.ps1` (Theo dõi → 4, rồi Chạy, Realtime = Có).
**Vấn đề / quyết định:** lượt sống 3/11 chạy bằng `run_round.sh` + `live.py --task mirai --model-dir bo100_nosar` gõ tay;
menu thì gọi `live.py` không tham số = `malfam` (E9 3 nguồn). Bài toán malfam không có lớp Benign nên chương trình lành
tính cũng bị gán 1 họ mã độc: demo mà chạy lành tính sẽ ra "Mirai". Menu nay hỏi mô hình, mặc định luật không sar (D19).
**Đã thử:** phát lại 1 lượt MIPS 3/11 qua `live.py` + `bo100_nosar` trên laptop: nạp được, báo động Mirai.
**Kết luận / bài học:** đường đã kiểm bằng script thí nghiệm chưa chắc là đường menu đi; trước demo phải đi lại đúng các
phím menu sẽ bấm. Menu Chạy vẫn chưa áp cấu hình D18 / D20 (DNS6, hàng xóm MIPS / MIPSEL, tắt sysntpd, 1 máy x86): chỉ
`run_resp.sh` có; mặc định repo giữ nguyên tới khi chạy hết hàng đợi.
**Câu hỏi mở:** có đưa cấu hình D18 / D20 vào mặc định trước buổi demo không (ảnh hưởng số liệu đang so)?

## 2026-11-04 — Báo nhầm lành tính qua 3 phiên: chủ yếu do phiên, không do chương trình (Quang)

**Bối cảnh:** vẽ hình báo nhầm theo chương trình cho quyển ĐATN (`experiments/figures_20261104/`), cần thêm phiên 2/11
(cùng 40 lành tính, D18) mà trước chỉ có số đếm gần đúng.
**Vấn đề / quyết định:** phát lại 40 lành tính 20261102 bằng `exp_sandbox_live.py` (đổi tên thư mục né lỗi `_benign_`):
9/40 (ARM 4, MIPS 1, MIPSEL 2, x86 2), khớp đếm gần đúng. Sửa kết luận 3/11 trong 03, 05, README thí nghiệm / bản xuất.
**Đã thử:** 3 phiên 5 / 9 / 10 trên 40, gộp 15 chương trình: 3 bị báo cả 3 phiên (ARM 2, x86 1), 3 bị 2 phiên, 9 chỉ 1
phiên. Hôm qua kết luận "gắn với chương trình" từ 2 phiên (5/5 báo lại) là quá mạnh.
**Kết luận / bài học:** 2 phiên chưa đủ để nói "lặp lại"; cần ≥ 3 phiên. Với α hiện tại, phần lớn báo nhầm sandbox của
luật không sar thay đổi theo phiên, chỉ một nhóm nhỏ ổn định; điều kiện (1) của review D19 càng đúng.
**Câu hỏi mở:** phiên khác nhau ở đâu (tốc độ máy IoT, boot, thứ tự chạy)? So `t_exec_host − started` của 3 phiên.

---

## 2026-11-03 — Review D19: đồng ý, nhưng số sandbox của luật không sar phụ thuộc phiên (Quang)

**Bối cảnh:** Tâm đề xuất D19 (bài `mirai` báo động bằng strace sau 119 dòng + pcap, không sar), cần 1 người review.
Có thêm bằng chứng độc lập: chạy sống 3/11 cùng 80 hash của đợt 29/10 mà Tâm dùng để đề xuất.
**Vấn đề / quyết định:** đồng ý D19. Bỏ sar là đúng hướng: E9 báo nhầm gần hết lành tính sandbox do sar, CV 5 phần
của Tâm cho thấy luật có sar khó chọn α. Kèm 3 điều kiện khi báo cáo (ghi ở dòng D19).
**Đã thử:** đối chiếu số trong D19 với lượt sống: báo nhầm lành tính 5/40 (29/10) → 10/40 (3/11), toàn bộ phần tăng ở
ARM (4 → 8/10; 2/11 cùng cấu hình ~4/10); ≤ 10 s theo giờ Ubuntu 25/37 (68 %, ARM 1/10) so với 81,6 % trên val CIC
theo đồng hồ dataset; luật strace riêng vẫn báo 8/40 lành tính.
**Kết luận / bài học:** cùng hash, cùng cấu hình, khác phiên mà báo nhầm gấp đôi → số sandbox của 1 phiên không đủ làm
kết quả; α chọn trên CIC rơi vào vùng điểm π dày của lành tính sandbox nên nhạy. Báo cáo theo khoảng qua nhiều phiên.
**Câu hỏi mở:** ARM 4 → 8 là phiên hay bỏ hàng xóm (chờ Tâm chấm lại `arm_benign` 20261102 sau khi sửa `_benign_`).
strace còn báo lành tính là do chương trình LLM hay máy sandbox: chỉ trả lời được khi có lành tính giống CIC.
**Thêm (cùng ngày):** so theo hash (`benign_repeat.py`): 5/5 chương trình báo nhầm 29/10 báo lại ở 3/11, 5 chương trình
mới báo (ARM 4), không chương trình nào hết báo → báo nhầm gắn với chương trình (ủng hộ H2 E13 của Tâm), phiên chỉ cộng
thêm; 2/11 cùng D18 ARM ~4/10 nên phần tăng ARM nghiêng về phiên, không phải bỏ hàng xóm.

---

## 2026-11-03 — Chạy sống luật không sar: đường sống đúng, ARM chậm và báo nhầm hơn khi bỏ hàng xóm (Quang)

**Bối cảnh:** Tâm nhờ chạy `live.py` sống với bundle `bo100_nosar` (D19) trên 1 đợt D18, lành tính + mã độc cùng khung
giờ, đọc RAM, để có giờ Ubuntu thật cho thời gian phát hiện. Chạy bộ 29/10 (cùng hash Tâm đã phát lại) để so thẳng.
**Vấn đề / quyết định:** (1) `run_start` ghi `read = disk` vì nhãn lấy lúc QEMU chưa bật, dù sau đó đọc RAM → sửa giữa
đợt, 2 lượt đầu giữ nhãn sai (ghi trong README). (2) `edge.ndjson` 275 MB → gzip (~22 lần) trước khi đưa vào git.
**Đã thử:** phát lại chính 80 lượt bằng `exp_sandbox_live.py`: báo động khớp sống 80/80 ở cả 3 luật, sống muộn hơn
0,9 s trung vị. Script phát lại bỏ sót `arm_benign` vì nhận lành tính theo `_benign_` → phát lại riêng bằng bản chép
đổi tên.
**Kết luận / bài học:** đường sống chấm đúng như phát lại; độ trễ do dữ liệu tới tay (~1 s, đuôi 6 s do đồng hồ máy IoT
trôi). Lành tính 10/40 (ARM 8), Mirai 36/37 trung vị 4,8 s. ARM xấu hơn phiên 29/10: Mirai pcap đầu 5,8 → 14 s, lành
tính 4 → 8 / 10. Hàng xóm (D17) có thể đã làm cửa sổ pcap ARM đầy sớm hơn: D18 chọn theo độ giống dataset, nhưng làm
chậm phát hiện sống ở ARM.
**Câu hỏi mở:** ARM lành tính 4 → 8 do phiên hay do bỏ hàng xóm (2/11 cùng cấu hình chấm gần đúng 4/10)? Cần Tâm chấm
lại 20261102 với `arm_benign` (sửa `_benign_`) để biết.

---

## 2026-11-02 — Bộ 300 theo D18 / D20: bản xuất mới tốt hơn rõ, nhưng MIPS lệch giữa 2 phiên (Quang)

**Bối cảnh:** chạy bộ 300 + 40 lành tính theo cấu hình chốt, Ubuntu bật mới (D21), vừa để xác nhận vừa để xuất cho Tâm
kiểm giả thuyết ARM (báo nhầm do hàng xóm).
**Vấn đề / quyết định:** so bản xuất 29/10 cùng hash, sar giảm 2–3 lần ở MIPS / MIPSEL / x86 → dùng 20261102 làm bản
xuất hiện hành. ARM bỏ hàng xóm vẫn 4/10 lành tính bị báo (luật không sar) → giả thuyết ARM không đứng.
**Đã thử:** so MIPS với lượt DNS6 29/10 cùng cấu hình, cùng tốc độ boot: hôm nay xa hơn ở cả 3 nguồn (sar 3,25 → 5,98,
pcap 2,08 → 3,85, strace bo100 0,83 → 2,61). Không do tạm dừng (log VMware sạch), không do tốc độ.
**Kết luận / bài học:** cùng cấu hình mà 2 phiên MIPS khác nhau theo E9 ngang mức núm D18 đã chỉnh, nhưng KS-D thấy
ngang → một lần so cặp, một thước ở MIPS chưa đủ để chốt. Bộ mẫu khác (75 vs 37 hash) đổi luôn lưu lượng hàng xóm chép
sang → nghi hàng xóm là nguồn nhiễu theo bộ mẫu. So với bản 29/10, sar tốt lên một phần nhờ máy nhanh (`queue_ldavg`),
không tách được với cấu hình. Theo E9 lành tính bị báo nhầm vì sar (10/10 mọi chip); ARM báo nhầm ở pcap / strace.
**Câu hỏi mở:** chạy lại 37 hash DNS6 MIPS đúng bộ cũ để tách "do bộ mẫu chạy cùng" với "do phiên"? x86 cuối ngày boot
45–48 s (laptop đang dùng) có làm sar x86 xa hơn lượt nhanh 30–31/10 (11,40 vs 9,05) không?

---

## 2026-11-02 — Kiểm thước hiệu chỉnh bằng mô hình không thấy lối tắt (Quang)

**Bối cảnh:** Tâm (1/11) chỉ ra E9 dựa nhiều vào lối tắt đợt thu CIC (sar đĩa / filesystem, syscall khởi động, dấu NTP);
chỉnh sandbox cho E9 giống CIC có thể chỉ là chép dấu vết đợt thu.
**Vấn đề / quyết định:** chấm lại mọi lượt D18 / D20 bằng `bo100_nosar` (strace sau 119 dòng + pcap, không sar), không
chạy mẫu mới. D18 / D20 vẫn đứng (DNS6 MIPS strace 2,93 → 0,83, ARM không hàng xóm pcap +1,07, `NTP_OFF` pcap +2,4 /
+6,2 / +5,5). Riêng x86 1 máy thì chỉ sar ủng hộ. Từ nay báo cả 2 thước (D21).
**Đã thử:** kiểm cách đếm báo động gần đúng (π nhỏ nhất ≤ α_any) bằng số E11 của Tâm: 39/40 và 5/40 khớp, nên dùng được.
**Kết luận / bài học:** pcap của thước 2 trùng E9, nên thông tin mới chỉ ở strace sau khởi động; một thước "độc lập" phải
xem nó khác thước cũ ở nguồn nào. Hash có lượt chạy < 120 syscall rơi khỏi strace bo100 (ARM còn 15/31).
**Câu hỏi mở:** DNS6 làm lành tính bị báo nhầm nhiều hơn theo thước 2 (5 → 11 / 40, 7 mới / 1 hết, p ≈ 0,07), ngược E9
(39 → 34). Do DNS6 hay do 2 đợt khác giờ? Kiểm khi có lành tính giống CIC.

---

## 2026-11-01 — Máy IoT chậm vì Ubuntu chạy tiếp từ trạng thái tạm dừng, không vì laptop bận (Quang)

**Bối cảnh:** entry dưới quy x86 chậm cho laptop bận (game, rồi trình duyệt). Nhưng 29–31/10 laptop cũng mở trình duyệt
mà vẫn nhanh, nên giải thích đó không đứng.
**Vấn đề / quyết định:** log VMware chia đúng theo cách bật máy ảo: phiên bật mới 30/10 23:31 nhanh (boot 38–41 s), mọi
phiên sau khi VMware chạy tiếp từ `.vmss` (laptop sleep 08:16, khởi động lại 13:02) chậm. Boot x86 không mẫu: chạy tiếp
23–29 s, tắt hẳn rồi bật lại 16–17 s (cũ 14–17 s) dù CPU laptop 50–66 %. Luật mới ở D21: bật lại Ubuntu trước lượt đo.
**Đã thử:** loại chế độ VMware (cả 4 phiên đều ULM trên Hyper-V), QEMU, clocksource `tsc`, dịch vụ trong Ubuntu; `uptime -s`
lệch 6,5 h với journal vì đồng hồ không chạy lúc tạm dừng (ban đầu tưởng Ubuntu khởi động lại).
**Kết luận / bài học:** đừng quy nguyên nhân theo thứ đang thấy (laptop bận) khi chưa đối chiếu với phiên tốt; tìm mốc
thay đổi trong log trước. "Laptop bận" ở D21 trước đó là sai phần lớn.
**Câu hỏi mở:** cơ chế bên trong VMware (bộ nhớ khôi phục lười từ `.vmem`?); các lượt D18 chậm (quảng bá 59–86 s) có phải
phiên chạy tiếp không — log VMware cũ đã bị xoay vòng, không kiểm lại được.

## 2026-11-01 — Laptop chỉ hơi bận cũng làm x86 lệch như chơi game (Quang)

**Bối cảnh:** chạy lại 44 hash x86 lần 3 qua đêm để đo nhiễu chạy lại lúc máy chủ rảnh. Laptop vẫn mở trình duyệt để làm
việc (CPU 20–45 %).
**Vấn đề / quyết định:** boot x86 46–61 s cả đêm, sar xa dataset thêm ~9, gần bằng lúc chạy game (63–89 s). Không đo
được nhiễu lúc rảnh, nhưng đo được nhiễu giữa 2 phiên cùng chậm: E9 sar 0,2–1,0, KS sar 0,004. D20 đổi E9 +2,8 / +5,5
(vượt nhiễu), KS +0,008 / +0,055 (ngang nhiễu) → giữ D20; KS "ngược" ở D20 là không thấy khác, không phải thấy xấu đi.
**Đã thử:** tìm nguyên nhân phiên chậm: QEMU vẫn 6.2, Ubuntu cùng lần khởi động với lượt nhanh đêm 30 → 31/10, laptop cắm sạc + chế độ
hiệu năng. Chưa ra. `host_during.busy_pct` ghi ~13 % ở cả phiên nhanh lẫn chậm: nó đo trong Ubuntu nên không thấy laptop bận.
**Kết luận / bài học:** chỉ boot cho biết máy chủ chậm; đã sửa hướng dẫn lọc trong `03`. Tốc độ máy chủ là biến lớn nhất
hiện nay (gấp ~3 lần D20), mọi so sánh phải cùng tốc độ.
**Câu hỏi mở:** vì sao các lượt 29–31/10 nhanh (37–41 s)? Thử 1 phiên ngắn (~10 hash) với laptop tắt hết ứng dụng để xem
boot có về 40 s không.

## 2026-10-31 — Các lượt D18 không cùng tốc độ máy chủ (Quang)

**Bối cảnh:** sau khi thấy máy chủ bận làm x86 lệch mạnh, đo boot máy IoT mọi lượt 28–31/10 để biết các so sánh
trước có cùng điều kiện không.
**Vấn đề / quyết định:** không cùng. MIPS boot: hàng xóm lượt 2 (mốc DNS6) 38 s, DNS6 30–35 s, quảng bá 59–86 s. Bỏ
quảng bá (sar MIPS 3,31 → 13,38) có thể một phần do máy chậm; DNS6 tốt lên có thể một phần do máy nhanh hơn. Chưa đổi
D18, ghi vào hạn chế (3) của D21 và "Còn làm" 9 ở `05`.
**Đã thử:** —
**Kết luận / bài học:** mỗi lượt so phải ghi kèm tốc độ máy chủ (boot), không chỉ cấu hình; `run.json` đã có đủ
(`started`, `t_exec_host`, `host_during`) nên kiểm lại được không cần chạy lại.
**Câu hỏi mở:** quảng bá tự làm máy chậm (thêm khung cho máy IoT xử lý) hay máy chủ bận lúc đó; muốn tách phải chạy lại
quảng bá lúc máy chủ rảnh.

---

## 2026-10-31 — Máy chủ bận làm x86 lệch gấp 5 lần mọi thay đổi cấu hình (Quang)

**Bối cảnh:** chạy lại 44 hash x86 cùng phiên (DNS6 rồi DNS6 + off) để đo nhiễu chạy lại và so D20 trong cùng điều kiện.
**Vấn đề / quyết định:** cả 2 nhóm đều xa dataset gấp đôi lượt đêm (sar 11,00 → 20,35, 9,05 → 18,42), ngay từ lượt đầu.
Script, cấu hình, responder giống lượt late; nguyên nhân là laptop chạy game, máy khách x86 boot 54–74 s thay vì 38–41 s,
mã độc gửi còn ~1 / 3 số gói, `ldavg` gấp đôi. So cùng phiên vẫn dùng được: off tốt hơn DNS6 ở E9 (sar chắc), KS ngược
như lần đầu → giữ D20.
**Đã thử:** nghi `sandbox_net.sh` đổi (hash khác lượt 00:35), nhưng lượt late 03:32 cùng bản vẫn bình thường; nghi lab
reset lúc 13h, nhưng lượt lệch từ 12:00.
**Kết luận / bài học:** sar x86 nhạy với tải máy chủ hơn mọi núm đã chỉnh. Mỗi lượt phải kiểm boot (`boot_time.py`)
trước khi so; so cặp chỉ hợp lệ khi 2 bên cùng điều kiện máy chủ. Có thể các nhóm "ban ngày" trước đây cũng bị ảnh hưởng.
**Câu hỏi mở:** nhiễu chạy lại thật (máy chủ rảnh) vẫn chưa đo; có nên để worker tự dừng / ghi cờ khi boot > 45 s.

---

## 2026-10-31 — Thước E9 và thước phân phối không cùng chiều ở pcap và D20 (Quang)

**Bối cảnh:** luật so sandbox / dataset đòi KS-D / Wasserstein từng đặc trưng, đủ mẫu, phân tầng; từ 29/10 chỉ chốt theo
\|Δlogit\| E9 mà chưa có dòng quyết định riêng (D21 ghi bù).
**Vấn đề / quyết định:** kiểm lại 20 quyết định bằng KS-D trên đúng phần E9 nhìn, 15 cột E9 dựa nhiều nhất. sar cùng
chiều 10 / 14, pcap chỉ 6 / 14. DNS6 làm pcap `DNS` khớp nhưng `TCP` / `syn` xa thêm (tỉ lệ trong cửa sổ); D20 xấu đi
nhẹ theo KS (`softnet`, `memory_dirty`, `IAT`, `Rate`). Chưa đổi D20, chờ bàn.
**Đã thử:** W/σ không dùng được cho sar x86 (cột dataset gần hằng → 17–130).
**Kết luận / bài học:** 1 thước tổng theo mô hình bỏ sót lệch ở vùng cây không chia; phải đặt 2 thước cạnh nhau mỗi lượt.
Thước lấy chính mô hình được đánh giá thì kết quả đánh giá ngoài nghiêng về mô hình đó (như chỉnh trên val).
**Câu hỏi mở:** khi 2 thước ngược, chọn theo cái nào; KS cần nhiễu chạy lại (cùng hash, khác giờ) để biết 0,02–0,03
có phải lệch thật; báo Tâm hạn chế (1) của D21.

---

## 2026-10-31 — D20: x86 tắt sysntpd; hoãn ntpd giúp lành tính nhưng không giúp mã độc (Quang)

**Bối cảnh:** x86 lệch dataset do `sysntpd` trong cửa sổ đo (journal 30/10).
**Vấn đề / quyết định:** probe cho thấy lệnh CIC ghi `nameserver 8.8.8.8` vào `resolv.conf` lúc ~35 s, netifd ghi lại
127.0.0.1 sau đó (không phải lượt nào cũng ghi lại); ntpd bật lúc resolv còn 8.8.8.8 thì hỏi DNS + NTP ra mạng (ồn),
không thì hỏi dnsmasq qua loopback (im, như dataset mã độc). Thử 2 cách, mỗi lượt 1 thay đổi so với DNS6: tắt hẳn (off)
và hoãn tới khi resolv về 127.0.0.1 (late). Chốt off vì ưu tiên mẫu thật.
**Đã thử:** late làm pcap tốt như off, nhưng vòng chờ kẹt 43 % lượt (resolv không về 127.0.0.1 → ntpd không bật, vòng
`sleep` + `grep` sinh 2 tiến trình/s). Lượt late bật lại được ntpd (`idgm` ≈ 1, gần dataset hơn off) thì mã độc sar
lại xa hơn (11,57 vs 9,07 off), lành tính gần hơn (logit Mirai sar −4 … 0 vs +6,7).
**Kết luận / bài học:** giống dataset ở 1 cột (`idgm`) chưa chắc giống ở đầu ra mô hình; phải đo bằng E9. Dataset
mã độc và Benign ở 2 trạng thái ntpd khác nhau, nên 1 cấu hình chung không vừa cả 2 nhãn. Sửa vòng chờ late không gỡ
được đánh đổi này nên không chạy thêm.
**Câu hỏi mở:** khi quay lại lành tính: off làm `idgm` 0 (dataset 1,93), có cần giả luồng UDP loopback không.

---

## 2026-10-30 — DNS6 không giúp x86; x86 lệch vì NTP trong cửa sổ đo (Quang)

**Bối cảnh:** D18 ghi DNS6 làm x86 sar giảm 13,03 → 10,14, nhưng 20 hash, so cặp CI95 chạm 0.
**Vấn đề / quyết định:** chạy thêm tới 44 hash; DNS6 vẫn giữ cho x86 (vô hại, giống cấu hình chip khác).
**Đã thử:** 44 hash: 10,23 → 11,00, không khác. Tách theo có / không NTP: sar 6 không NTP vs 12,6–14,9 có NTP, DNS6 không
đổi tỉ lệ (28 vs 25 / 44). NTP theo thứ tự trong đợt, không theo hash; máy chủ rảnh.
**Kết luận / bài học:** so mức giảm trung bình với nhiễu từng hash là sai thước; phải so cặp và đủ hash. Mức giảm 20
hash là trùng hợp: mốc tình cờ nhiều lượt có NTP. Ở x86 phải khử NTP trong cửa sổ đo mới gần dataset.
**Câu hỏi mở:** vì sao NTP xuất hiện theo thứ tự trong đợt; khử bằng tắt `sysntpd` trong ảnh x86 hay chờ nó xong.

---

## 2026-10-30 — D18: chốt mạng Phần I theo đầu ra E9; x86 3 máy thua vì chậm (Quang)

**Bối cảnh:** xong 3 lượt chỉnh sau điều tra (DNS AAAA, quảng bá, x86 3 máy + hàng xóm + DNS6).
**Vấn đề / quyết định:** D18 thay phần mạng của D17: DNS6 mọi chip, hàng xóm chỉ MIPS / MIPSEL, ARM bỏ hàng xóm (pcap
3,7–4,2 ở 4 lượt có vs 2,8 không có — dùng số sẵn có, không chạy lại), x86 1 máy không hàng xóm.
**Đã thử:** x86 3 máy như CIC ở 3 biến thể (không / có hàng xóm, có DNS6): sar luôn 14,5–18,9 vs 1 máy + DNS6 10,14.
pcap thô: 3 máy làm máy x86 khởi động chậm nên `sysntpd` hỏi DNS + gửi NTP trong 120 s đo; 1 máy thì xong trước.
**Kết luận / bài học:** "giống CIC về cấu hình" (3 máy) không bằng "giống CIC về đặc trưng": máy chủ của CIC nhanh
hơn, nên số máy phải chọn theo tốc độ đo được, không theo số máy của CIC. Lượt đã định trước (ARM bỏ unicast) mất lý do
khi lượt trước đổi kết luận → thay bằng ô còn thiếu thay vì chạy cho đủ kế hoạch.
**Câu hỏi mở:** đổi mặc định repo (`DNS_AAAA`, `NB_*`, `SLOTS_X86`) lúc chạy hết hàng đợi; lối tắt NTP / đĩa / MHz báo Tâm.

---

## 2026-10-30 — Quảng bá của hàng xóm làm mã độc xa dataset; đổi lượt 3 sang x86 (Quang)

**Bối cảnh:** lượt 2: chép thêm DHCP / ARP / multicast của máy cùng chip (`experiments/broadcast_20261029/`).
**Vấn đề / quyết định:** giả thuyết C4 (dataset DHCP nhiều hơn) đúng về pcap nhưng E9 thấy sar MIPS / MIPSEL lệch gấp
3–4 lần lượt 1, tệ hơn mọi cấu hình đã chạy → bỏ quảng bá. Lượt 3 ARM "tắt unicast, giữ quảng bá" mất lý do; ARM
không hàng xóm đã có số (bộ 160) nên không chạy lại; dùng giờ lab cho ô x86 còn thiếu (3 máy + hàng xóm + DNS6).
**Đã thử:** tìm cơ chế: không bão gói (bản chép như lượt 1), máy nhận không trả lời DHCP, cảnh báo `own address` có
cả lượt trước → chưa rõ, dừng vì kết luận đã đủ theo đầu ra mô hình.
**Kết luận / bài học:** một cột pcap lệch (DHCP) không có nghĩa sửa nó có lợi — đổi môi trường kéo theo sar. Lành tính
tốt lên cùng lúc mã độc xấu đi là dấu hiệu đang trượt theo lối tắt nhãn của dataset, không phải giống hơn.
**Câu hỏi mở:** vì sao vài trăm khung quảng bá làm `cswch` giảm, `ldavg` tăng trong máy MIPS.

---

## 2026-10-29 — Sửa DNS AAAA: mã độc gần dataset, lành tính xa hơn vì dataset Benign có NTP hỏng (Quang)

**Bối cảnh:** lượt chỉnh 1 sau điều tra: dnsmasq trả NODATA thay vì REFUSED cho AAAA (`experiments/dns_aaaa_20261029/`).
**Vấn đề / quyết định:** mã độc MIPS / MIPSEL / x86 gần dataset hơn theo đầu ra E9 (sar \|Δlogit\| −24 đến −55 %), ARM
(không có `sysntpd`) không đổi — đối chứng tự nhiên. Nhưng lành tính x86 bị gọi Mirai 48 → 100 % (sar): ở CIC,
Benign hỏi DNS 2–3× mã độc và x86 `kernel_file_nr` 256 vs 224 — đúng dấu NTP hỏng. Giữ DNS6 (mỗi điều kiện 1 môi
trường, không giả theo nhãn); báo Tâm như lối tắt đĩa / MHz.
**Đã thử:** —
**Kết luận / bài học:** sửa lỗi sandbox đúng có thể làm lành tính tệ hơn khi dataset có lối tắt theo nhãn; luôn so
giá trị ds mã độc vs ds Benign của cột đổi trước khi kết luận "sandbox xấu đi". Chip không có cơ chế bị sửa (ARM)
dùng làm đối chứng khác ngày chạy.
**Câu hỏi mở:** Tâm có bỏ các cột NTP (`kernel_file_nr`, pcap `DNS`) khỏi E9 / ghi khi đọc báo nhầm không.

---

## 2026-10-29 — Điều tra: chỉnh theo KS-D trung bình là đo sai chỗ (Quang)

**Bối cảnh:** sau 3 đợt chạy, trước khi chỉnh responder tiếp, điều tra dataset / chip để biết lệch nào quan trọng và
có tái tạo được không (`experiments/dataset_audit_20261029/`).
**Vấn đề / quyết định:** mô hình E9 chỉ nhìn phần đầu lần chạy và dựa vào cột mà bộ đo cũ không có; đo bằng đóng góp
TreeSHAP của chính E9 (cùng hash) thì hàng xóm ARM xấu, x86 tốt — ngược KS-D. Báo nhầm lành tính chủ yếu do chương
trình (lành tính CIC không TCP, in console) và lối tắt đợt thu trong dataset (đĩa, tần số CPU), không do sandbox.
Lỗi thật của sandbox: dnsmasq trả REFUSED cho AAAA → musl coi phân giải hỏng → NTP OpenWrt hỏi DNS 40–73 lần / lượt.
**Đã thử:** REA cho luồng C2 x86: mẫu bị strip, đọc tay quá tốn → pcap thô + log dnsmasq trả lời nhanh hơn và chắc hơn.
**Kết luận / bài học:** trước khi chỉnh môi trường, hỏi "mô hình nhìn cột nào, ở tầm nào" và đo bằng đầu ra mô hình,
không bằng trung bình đều các cột. Lệch "do mã độc" (DNS x86) có thể là tiến trình hệ thống của image — xem pcap thô
trước khi đọc code mã độc. Cột khác giữa Benign và mã độc trong dataset mà không liên quan hành vi (đĩa, MHz) là lối
tắt, sandbox không nên giả.
**Câu hỏi mở:** nguồn multicast 3,2 / s ở `br-lan` dataset; Tâm có bỏ `disk[0].*` / `power-management.*` khỏi E9 không.

---

## 2026-10-29 — x86 chạy lại 1 máy: khớp bộ 160 trong nhiễu; lỗi chọn lượt theo phút (Quang)

**Bối cảnh:** lành tính x86 buổi sáng chạy 3 máy + hàng xóm, trái D17 → chạy lại 10 lành tính + 10 mã độc, 1 máy, rồi
xuất cấu hình chốt cho Tâm.
**Vấn đề / quyết định:** mã độc 1 máy 0,028 / 0,289 / 0,246 vs bộ 160 0,017 / 0,263 / 0,235 → giữ D17. Xuất chỉ cấu hình
chốt; lượt x86 3 máy để lại trên Ubuntu + README thí nghiệm.
**Đã thử:** khung giờ ghi `14:27` làm lượt mã độc đầu (bắt đầu 14:26:41) rơi vào thư mục lành tính (11 / 9 hash) →
đặt ranh giới đúng phút log ghi lượt sau bắt đầu và đếm hash / họ mỗi thư mục sau khi xuất. `export_runs.py` chỉ lấy
`kind == sample` nên index thiếu lành tính → thêm tham số loại lượt. Danh sách file in bằng Python Windows bị CRLF làm
`tar -T` trên Ubuntu không tìm thấy → đặt stdout LF trong script.
**Kết luận / bài học:** khung giờ theo phút chỉ an toàn khi 2 phần cách nhau ≥ 1 phút; luôn kiểm số hash và
`MalwareFamily` của từng thư mục xuất. Cột `quality` của `runs.csv` chỉ gom cờ sar thiếu dòng, không
gom `sar_error` / `strace_cut_byte` → đọc cả các cột cờ khi viết phần chất lượng (lượt MIPSEL `0199a9ee` mất hẳn sar). Lượng strace x86 cùng cấu hình dao động ~1,7 lần giữa các lượt → so x86 cần
nhiều hash hơn 10.
**Câu hỏi mở:** E9 báo nhầm trên `x86_benign_1vm` và các thư mục `*_benign_nb` (Tâm chấm).

---

## 2026-10-29 — Lành tính dưới Phần I: lệch do chương trình; x86 không hợp hàng xóm (Quang)

**Bối cảnh:** Tâm cần biết báo nhầm E9 trên lành tính do chương trình LLM hay do môi trường. Chạy 10 chương trình / chip
dưới cấu hình Phần I, cùng khung giờ với mã độc; x86 lần đầu thử hàng xóm (cần 3 máy).
**Vấn đề / quyết định:** ELF build lại trùng sha256 cũ 257/257 → ghép được cặp cùng hash với cô lập / INetSim 25–26/10.
strace / sar của cùng 10 chương trình cách Benign dataset gần như bằng nhau ở cả 3 điều kiện, cột lệch nhất giống nhau
(`Call_sendto` / `socket` / `close` KS-D 0,6–0,77) → lệch nằm ở chương trình. x86: p 0,944 đo từ dataset nhưng tải tự
gửi x86 sandbox khác hẳn → một máy quét mạnh tràn sang 2 máy kia, gói nhận gấp 3,5 dataset; 3 máy cũng kém 1 máy →
x86 giữ 1 máy, không hàng xóm (D17).
**Đã thử:** x86 3 máy + hàng xóm (pcap KS-D 0,238 → 0,393).
**Kết luận / bài học:** Xác suất chép đo từ dataset chỉ đúng khi máy hàng xóm gửi giống dataset; x86 sandbox gửi
~1/3 dataset nhưng phân bố lệch (vài mẫu quét rất mạnh) nên p cao khuếch đại đúng phần đuôi. Gỡ tính năng mà giữ
nguồn + build tái lập được thì dữ liệu cũ vẫn ghép lại được.
**Câu hỏi mở:** E9 báo nhầm bao nhiêu trên lành tính Phần I (Tâm chấm)? Lành tính LLM khác lành tính CIC ở mạng
(`sendto` / `socket`) — có nên sinh lại theo đúng prompt CIC nếu tìm được nguyên văn?

---

## 2026-10-29 — Lượt hàng xóm 2: hết RST, nhưng hàng xóm chỉ bù được phần SYN (Quang)

**Bối cảnh:** Lượt 2 sau khi sửa MAC (`hashes165_nb.txt`), so cặp 99 hash với bộ 160 và lượt 1.
**Vấn đề / quyết định:** Sửa đúng: RST do máy gửi 0–43 / lượt (lượt 1: 2 645), strace cùng hash 0,95–1,00 bộ 160.
sar rxpck MIPS / MIPSEL 1,2 → 9,9 (ds 17–18), Rate / IAT pcap tốt lên rõ. Nhưng KS-D TB pcap MIPS / MIPSEL vẫn cao hơn
bộ 160 (0,228 / 0,221 so với 0,191 / 0,196): gói thêm toàn SYN TTL 63 → syn vượt (90 % so với 72), TTL TB 63,7 so với
66,2. Phần dataset còn có mà sandbox thiếu là gói trả lời (RST / ACK / ICMP, TTL khác 64) → việc của responder.
**Đã thử:** —
**Kết luận / bài học:** Ghi chú lượt 1 sai một chỗ: tshark bắt ở `tap0` phía Ubuntu, không trong máy → pcap thấy mọi gói
bơm vào, còn sar chỉ đếm gói vào được máy. Hai bảng có thể lệch khác nhau với cùng một thay đổi. ARM (`eth1` ngoài
bridge, không promiscuous) gần như không nhận gói khác MAC → sar ARM không đổi; MIPS / MIPSEL `eth0` là cổng bridge nên
nhận. So KS-D TB thôi thì dễ kết luận "hàng xóm làm xấu pcap", tách từng đặc trưng mới thấy phần nào tốt, phần nào thiếu.
**Câu hỏi mở:** Giữ hàng xóm (sar / Rate / IAT gần hơn) hay tắt (KS-D TB pcap thấp hơn)? Máy ARM của CIC có nhận gói
lọt không (rxpck ds 3,16 so với 1,44)? Đặc trưng nào E9 dựa nhiều nhất để chọn đánh đổi.

---

## 2026-10-29 — Dựng lại chạy lành tính; nhãn lấy từ run.json, không từ manifest (Quang)

**Bối cảnh:** Tâm cần lành tính chạy dưới cấu hình Phần I để tách báo nhầm strace của E9 do chương trình LLM hay do môi
trường. Lành tính gốc CIC (GPT-4.1-mini) không công bố → chỉ còn chạy lại chương trình LLM tự sinh.
**Vấn đề / quyết định:** Chức năng đã gỡ 27/10 cùng ELF, `manifest.tsv`, `run.json` lành tính → mất ánh xạ hash →
chương trình, 110 cặp cô lập / INetSim chỉ còn đếm được theo hash. Dựng lại tối thiểu: `--benign` dùng chung `--only`
(bỏ `--with-benign`, `benign_done`, bench); convert lấy nhãn và tập `model-…` từ `kind` / `note` trong `run.json` thay
vì đọc `manifest.tsv` lúc convert.
**Đã thử:** —
**Kết luận / bài học:** Thông tin nhận diện mẫu phải nằm trong bản ghi từng lượt (`run.json`), không chỉ ở file phụ có
thể bị xoá / build lại. Gỡ chức năng thì giữ lại dữ liệu gốc của các lượt đã chạy.
**Câu hỏi mở:** ELF build lại có trùng sha256 lượt 24–26/10 không (nếu không, không ghép được cặp với lượt cũ). x86
chạy 1 hay 3 máy cho lành tính (bộ 160 x86 1 máy, mặc định 3).

---

## 2026-10-28 — Lượt hàng xóm 1: đổi MAC đích làm máy nhận trả RST (Quang)

**Bối cảnh:** Lượt 1 có máy hàng xóm (bộ 160 ARM / MIPS / MIPSEL), so cặp cùng hash với bộ 160.
**Vấn đề / quyết định:** Gói nhận tăng đúng hướng (cửa sổ pcap 0,34–0,39 → 0,62–0,80 dataset, rxpck MIPS 1,2 → 9,8 / s)
nhưng rst / ack pcap 3 → 34 % (dataset 7) và strace MIPS / MIPSEL cùng hash còn 0,66–0,70. `pcap_sources.py`: máy nhận
tự gửi RST/ACK cho gần mọi SYN chép sang. Lý do: bộ chép đổi MAC đích = MAC máy nhận → nhân nhận gói lên tầng IP. Sửa:
giữ MAC đích gốc (gateway bên gửi) → tshark trong máy (promiscuous) vẫn bắt, nhân bỏ ở tầng 2 như CIC.
**Đã thử:** Thiết kế ban đầu ghi "đích IP không phải A → A không giao lên" nhưng chỉ kiểm bộ chép không chạy mẫu, không
kiểm guest thật phản ứng ra sao với gói đó.
**Kết luận / bài học:** Giả thiết về hành vi của máy nhận phải kiểm trên guest thật trước lượt dài (vài mẫu, nhìn pcap
theo nguồn) — một lượt 2,5 h thiếu bước kiểm 5 phút. Gói đúng IP mà sai MAC vẫn đổi được cả strace.
**Câu hỏi mở:** Sau khi sửa, strace MIPS / MIPSEL có về lại như bộ 160 không (tshark trong máy vẫn phải bắt thêm gói)?

---

## 2026-10-28 — Đổi tên sang tiếng Anh: thay chuỗi toàn repo chạm file của người khác (Quang)

**Bối cảnh:** Đổi toàn bộ tên file / dữ liệu sandbox Phần I sang tiếng Anh (kể cả dữ liệu đã giao Tâm), từ nay đặt tên
tiếng Anh.
**Vấn đề / quyết định:** Đổi tên chỉ trong `emu/sandbox`, `docs/sandbox`, `outputs/results/sandbox`; sửa chỗ trỏ tới ở mọi
file. `run.json` đã xuất giữ nguyên (bản ghi gốc, đường dẫn đúng lúc chạy). Dữ liệu trên Ubuntu đổi bằng script riêng
sau khi lượt đang chạy xong (convert cuối lượt vẫn ghi tên cũ).
**Đã thử:** Luật `lanh_tinh` → `benign` không chặn biên từ nên đổi cả khoá JSON `chan_nham_lanh_tinh` trong code / kết
quả offline của Tâm → trả lại; luật tên thư mục lần chạy chạy sau luật `bo160` nên sót `x86_bo160_1may`.
**Kết luận / bài học:** Thay chuỗi toàn repo: giới hạn file theo thư mục mình sở hữu hoặc chặn biên từ, chạy thử khô rồi
xem `git status` ngoài phạm vi trước khi commit; luật đổi tên chồng nhau thì để luật dài / cụ thể chạy trước.
**Câu hỏi mở:** Báo Tâm đường dẫn mới (`runs/`, `runs.csv` cột mới, `*_time.parquet`, `benign/`, `merged/`).

---

## 2026-10-28 — Gói hàng xóm là gói QUÉT, không phải trả lời; dựng bộ chép gói (Quang)

**Bối cảnh:** Bàn cách giả "hàng xóm" (mục trên). Đề xuất đầu là chép gói **trả lời** của responder giữa các máy.
**Vấn đề / quyết định:** Trước khi chọn, nhìn pcap dataset của mẫu im: 70 % SYN Telnet, ACK ~0, TTL ~63 — gói quét của
Mirai qua 1 chặng, không phải trả lời (trả lời có ACK). → Chép **gói đi ra** của máy cùng đợt (`net/neighbors.py`), xác
suất p theo chip đo từ dataset. Cô lập: một chiều, chỉ gói nguồn = IP máy, đích ngoài 192.168/16, không đường mạng giữa
netns. Bỏ chạy bộ 300 làm mốc: bộ 160 đêm 28/10 đã là mốc của cấu hình đang chốt; lượt hàng xóm chạy lại đúng danh sách
đó (so cặp, đổi 1 thứ). Hoãn chỉnh cờ responder: hàng xóm sẽ pha loãng tỉ lệ ACK / RST / ICMP trong pcap.
**Đã thử:** `sim-info` thoát mã 1 khi tắt hàng xóm: vòng `for … && printf` trong ống + `pipefail` → `|| continue`.
**Kết luận / bài học:** Xem **hình dạng** gói (cờ, TTL, cổng) trước khi chọn cách mô phỏng nguồn của nó — số lượng
(sar) chỉ nói "có gói lạ", không nói gói gì.
**Câu hỏi mở:** x86 cần p ≈ 0,94 (máy x86 CIC gửi ít mà nhận lạ nhiều) → CIC có thể chạy > 3 máy x86 hoặc lọt chéo chip.
x86 bộ 160 chạy 1 máy → thử hàng xóm x86 phải lên 3 máy (2 thay đổi).

---

## 2026-10-28 — Gói nhận còn thiếu là của "hàng xóm", không phải Internet trả lời (Quang)

**Bối cảnh:** Sau bộ 160, lệch lớn nhất ở cả 4 chip là sar gói nhận (−87 … −93 %) và số cửa sổ pcap (−40 … −62 %), trong
khi `recvfrom` đã thừa — tăng responder chỉ làm `recvfrom` thừa thêm.
**Vấn đề / quyết định:** Tách gói nhận theo bộ đếm kernel trong sar: MIPS dataset `irec` 16,5 / s mà `idel` 0,40,
không chuyển tiếp, không lỗi → gói tới IP của máy nhưng không dành cho nó, tường lửa OpenWrt chặn. Phép thử quyết định:
mẫu dataset gần như không gửi gì vẫn nhận 10 gói lạ / s; lành tính (đợt riêng, hàng xóm cũng lành tính) chỉ 1,3 → là
lưu lượng của máy chạy cùng lúc. Code CIC: QEMU không đặt MAC (mọi máy `52:54:00:12:34:56`), `tap0` bridge vào mạng
Docker chung. Chưa sửa sandbox: đụng thiết kế cô lập, cần bàn (chéo trả lời giữa các máy cùng đợt, hoặc responder sinh
gói đích IP khác).
**Đã thử:** Tương quan "lạ" với lượng tự gửi (0,13–0,47) lúc đầu lẫn lành tính; tách riêng mã độc mới thấy rõ.
**Kết luận / bài học:** Đặc trưng "Internet trả lời" của dataset trộn cả lưu lượng hàng xóm. Hiệu chỉnh responder theo
tỉ lệ cờ pcap / gói nhận sar đã đếm lẫn hai thứ — trả lời cho chính mẫu có thể còn ít hơn đang đặt. Xem bộ đếm theo từng
lớp (card → IP → giao lên) trước khi đoán nguồn.
**Câu hỏi mở:** CIC chạy bao nhiêu worker, các chip có chung mạng không (ARM sar không có bộ đếm IP để kiểm)? Chọn cách
mô phỏng hàng xóm nào mà vẫn cô lập?

---

## 2026-10-28 — Hash test: chạy nhưng niêm phong; số báo nhầm lành tính phải ghi đợt (Quang)

**Bối cảnh:** Tâm đọc lại tài liệu sandbox, nhận xét 3 điểm: câu "100 % mã độc" của malfam (đã sửa trước đó), hash test,
và số báo nhầm lành tính.
**Vấn đề / quyết định:** (1) Với bộ 300, Tâm không bảo bỏ hash test khỏi lượt chạy mà bảo **chạy để riêng làm tập test
kín** cho E9 huấn luyện lại — tôi đã hiểu thành "bỏ hẳn". Sửa: bộ chính giữ không có test (để phân tích), thêm
`hashes300_sealed_test.txt` 60 hash test cùng cách phân tầng; convert tự gắn `+sealed` vào tên tập để lượt test không bao
giờ gộp vào tập phân tích (tách ở gốc, không trông vào người chạy nhớ). (2) Báo nhầm lành tính: Tâm đo lại bằng `mirai`,
luật "nguồn nào trước": toàn bộ `benign/` 331 / 367 (90 %), cô lập 190 / 192, INetSim 141 / 175; CIC validation
14 / 1.491 (0,94 %). "100 %" (180 / 180, 20 / 20) chỉ đúng đợt 25/10 — tài liệu đã trích như số chung. Số lượt Tâm dùng
khớp dữ liệu (192 + 175 = 367).
**Đã thử:** —
**Kết luận / bài học:** Trích số thì kèm phạm vi (đợt nào, mô hình nào, luật nào). Câu hỏi mở ở mục 28/10 trước ("180/180
đo bằng mô hình nào") đã có trả lời: `mirai`, luật "nguồn nào trước".
**Câu hỏi mở:** Cỡ tập test kín 15 / chip đủ cho Tâm chưa (theo tỉ lệ 20 % của tập chia)? Tự đo lại 331 / 367 cần
viết thêm phần áp luật báo động trên thư mục sandbox (`replay.py` chỉ phát lại val / test của dataset).

---

## 2026-10-28 — "Không nhìn test" là mọi phân tích, không chỉ chấm mô hình (Quang)

**Bối cảnh:** Sau D16 mới bỏ hash test ở `score_e9.py` và khi chọn bộ 300; KS-D (`numbers_table` / `dist` / `direction`) và bản xuất
cho Tâm vẫn còn hash test (73 / 480 lượt ở 21 / 36 thư mục, 139 lượt trong `merged/`).
**Vấn đề / quyết định:** Lọc ở 1 chỗ mọi phân tích đi qua: `analyze.sh` bỏ hash test khi ghi `index.jsonl`, thay vì sửa
từng script. Bản xuất bỏ hash test (bản gốc còn trên Ubuntu). Số trong mục 1–2d của báo cáo 27/10 để nguyên, ghi chú là
bản còn test; bảng đầy đủ, mục 2e, 05, README tính lại.
**Đã thử:** —
**Kết luận / bài học:** Một quy tắc về tập test phải áp ở chỗ dữ liệu vào (index), không ở từng công cụ — sửa 1 công cụ
thì các công cụ khác vẫn rò. Bỏ test không đổi kết luận nào (ARM giữ K‴, MIPSEL RST 3 %, x86 ICMP 15 %).
**Câu hỏi mở:** Nhiễu chạy lại (`repeatability_*.md`) tính 27/10 còn gồm hash test ARM — tính lại khi cần dùng làm mốc.

---

## 2026-10-28 — Giờ từng dòng: để file riêng, mốc theo đúng đồng hồ của từng nguồn (Quang)

**Bối cảnh:** Tâm cần giờ để đo độ trễ thật của hệ thống phát hiện. Dataset CIC không có: chỉ công bố parquet đã xử lý,
strace không có giờ, pcap chỉ `IAT`, sar có `timestamp` máy IoT; log thô không nằm trong danh sách tải.
**Vấn đề / quyết định:** Không thêm cột vào bảng đặc trưng (giữ đúng cột dataset, D16) → file `<bảng>_time.parquet` cùng
thứ tự dòng. 3 nguồn 2 đồng hồ: strace `-tt` và sar cùng đồng hồ máy IoT (UTC, đo trên lượt thật: sar bật sau syscall
đầu ~0,1–0,9 s, cả hai ~120 s) → mốc syscall đầu; pcap là giờ Ubuntu (tshark) → mốc `t_exec_host`. Lượt cũ không có
`t_exec_host` (file mốc bị xoá cùng `data/<sha>`) → pcap chỉ có `t_host`.
**Đã thử:** Chuyển lại 480 lượt rồi so bảng cũ bằng `Table.equals` → 38 pcap "khác": báo nhầm vì Arrow coi NaN ≠ NaN
(cửa sổ 1 gói có Std = NaN như dataset); so lại coi NaN = NaN thì 38/38 giống. Script đã giữ bản cũ khi khác, nên không
mất gì. Giờ strace bị cắt cụt (`12:00:0`) lúc đầu vẫn đọc ra 12:00:00 → test bắt được, giờ chỉ nhận đủ `HH:MM:SS.ffffff`.
**Kết luận / bài học:** So bảng có NaN phải nói rõ NaN = NaN. Chuyển lại dữ liệu đã xuất thì giữ bản cũ và so trước khi
ghi đè.
**Câu hỏi mở:** Độ trễ từ `t_exec_host` tới syscall đầu chưa đo (cần 1 lượt mới có `t_exec_host`); đồng hồ máy IoT có
chạy nhanh / chậm trong 120 s không (khác với lệch mốc −3…+14 s).

---

## 2026-10-28 — Sandbox không được nhìn lại tập test của mô hình; bỏ test làm lệch tỉ lệ hash "chết" (Quang)

**Bối cảnh:** Tâm trả lời 2 câu hỏi ở `03_data_for_tam.md` mục 7: chưa train trên sandbox (Phần I chỉ có mã độc → cột
miền = nhãn), sandbox chỉ để đánh giá ngoài, không có hash test (→ D16).
**Vấn đề / quyết định:** Tập chia `split_offline.json` (D4, Tâm, 20/10: 64/16/20 theo Hash, phân tầng họ × chip, seed 42);
mô hình E9 fit trên train, hiệu chỉnh trên val, test mở đúng 1 lần (`--final`, 22/10). `score_e9.py` từ 27/10 đã chấm cả
hash test ở 2 phía → nhìn test thêm lần nữa. Sửa: bỏ hash test khi chấm và khi chọn bộ chạy. Lúc đầu tôi phản biện "bỏ
test thì điểm bị đẩy lên" — sai mục tiêu: phép so là theo cặp cùng hash (sandbox vs dataset), không cần mẫu chưa thấy.
**Đã thử:** Chỉ bỏ hash test khỏi bộ 300 (thay bằng hash kế tiếp cùng họ) → ARM trượt kiểm đại diện (strace 0,173,
`sendto` 0,115 > p95): hash "chết" 27 % vs dataset 42 %. Bộ cũ đã sát ngưỡng (33 %) vì chọn "sha nhỏ nhất trong họ" không
giữ tỉ lệ chết / sống, mẫu có trên Ubuntu cũng ít chết hơn (36 %). Phân tầng thêm (họ, chết / sống) → 16/16 đạt.
**Kết luận / bài học:** Trước khi chấm bằng mô hình của người khác, hỏi tập chia và quy tắc mở test. Một tầng ẩn lớn (42 %
hash chết ở ARM) phải vào khoá phân tầng, không trông vào may rủi của cách chọn trong họ.
**Câu hỏi mở:** Tâm cần giờ từng dòng strace để làm gì (mốc `t_exec_host` hay dòng đầu)? `t_exec_host` chỉ có cho lượt
chạy từ bản code này — lượt cũ mất vì `data/<sha>` bị xoá sau mỗi lượt.

---

## 2026-10-28 — Bộ 160 xác nhận cấu hình mỗi chip; khung giờ phải theo `started`, không theo tên thư mục lượt (Quang)

**Bối cảnh:** Đợt 2 đã chạm nhiễu của 10 hash → chạy 40 hash / chip phân tầng (tỉ lệ họ như bộ 300) bằng cấu hình tốt nhất
mỗi chip, phải xong trước 5h30 nên thêm `--until 04:35` (thứ tự chip cố định ARM → MIPS → MIPSEL → x86, x86 chạy cuối).
**Vấn đề / quyết định:** Khung giờ lần chạy ghi lần đầu theo giờ trong tên thư mục lượt → mất 3 lượt đầu MIPS / MIPSEL và
1 lượt x86 (37 / 37 / 39 hash). Tên thư mục mang giờ **kết thúc**, còn chọn lượt theo `started` → đặt khung theo `started`
trong `index.jsonl`, chạy lại xuất / bảng so / chấm. ARM strace KS-D 0,119 do 1 hash (`043794c7`, 78 nghìn cửa sổ vs 5
nghìn): KS-D gộp bị 1 hash phình kéo cả bộ → luôn xem số cửa sổ từng hash trước khi kết luận cấu hình tệ đi.
**Đã thử:** —
**Kết luận / bài học:** Trên hash chung với đợt 2, bộ 160 ra số trong nhiễu → cấu hình mỗi chip lặp lại được. Lệch lớn
còn lại (sar gói nhận −87 … −93 %, cửa sổ pcap −40 … −61 %) có ở mọi chip và không do tỉ lệ responder (`recvfrom` đã thừa).
**Câu hỏi mở:** `043794c7` phình strace là ngẫu nhiên hay lặp lại? Gói nhận của dataset (17 gói/s ở MIPS) đến từ đâu nếu
không phải trả lời TCP — có cần nguồn lưu lượng nền (broadcast / quét từ ngoài vào) không?

---

## 2026-10-28 — "100 % mã độc" của malfam là hiển nhiên; đợt 2 đã chạm mức nhiễu của 10 hash (Quang)

**Bối cảnh:** Chấm sandbox bằng E9 để biết mô hình có nhận ra dữ liệu sandbox không; đợt 2 thử giá trị giữa cho ARM / MIPSEL, thêm ICMP cho x86.
**Vấn đề / quyết định:** `score_e9.py` mặc định dùng `bundle_malfam.pkl`, mà malfam train chỉ trên dòng mã độc (`src/offline/data.py`: `fam != BENIGN`) → chỉ có 4 lớp Mirai / DarkNexus / Gafgyt / Generic, đầu vào nào cũng bị gọi là mã độc. Câu "E9 coi là mã độc 100 % lần chấm" đã ghi ở 03 / 05 / README là đúng hiển nhiên, không chứng minh gì. Đã sửa: malfam chỉ báo "cùng họ"; thêm `--task mirai` (Benign / Mirai) chấm 7 hash Mirai / chip → strace 100 %, sar 84–100 %, pcap 75–97 % (dataset 97–100 %); responder nâng MIPS sar 80 → 93–96 %.
**Đã thử:** Đợt 2 — ARM SYN-ACK 1 %: cờ ACK gần dataset hơn nhưng pcap KS-D và tỉ lệ mirai nhận Mirai trên pcap tụt → giữ 2 %. MIPS chạy lại ICMP 12 %: lặp lại được, nhưng mọi chênh với 5 % đều trong nhiễu chạy lại. MIPSEL RST 3 %, x86 ICMP 15 %: tốt nhất mỗi chip nhưng chỉ 1 lần chạy.
**Kết luận / bài học:** Trước khi viết kết luận từ một mô hình, kiểm tập lớp nó được train — chỉ số "đúng 100 %" là dấu hiệu nên nghi. Với 10 hash / chip, chênh giữa các cấu hình giờ đã cỡ nhiễu chạy lại → tiếp tục chỉnh trên 10 hash không còn tách được; cần bộ lớn hơn, phân tầng.
**Câu hỏi mở:** Báo sai lành tính 25–26/10 (180/180) đo bằng mô hình nào — ghi chép nhắc P(Benign) nên nhiều khả năng là `mirai`, cần xác nhận lại. Duyệt bộ 300 để xác nhận MIPSEL RST 3 % / x86 ICMP 15 %.

---

## 2026-10-27 — Đợt 1 cả 4 chip: bớt trả lời không phải lúc nào cũng tốt hơn (Quang)

**Bối cảnh:** Lần đầu chạy MIPSEL / x86 (tỉ lệ responder suy theo MIPS / ARM), rồi đợt 1: mỗi chip 1 thay đổi theo chỗ lệch lớn nhất.
**Vấn đề / quyết định:** x86 lần đầu chỉ ~½ dataset ở mọi hash dù máy chủ bận 39 %, steal 0 → thử 1 máy: strace KS-D 0,040 → 0,017 — máy IoT x86 (QEMU TCG 1 luồng) chậm là nguyên nhân chính, nhưng vẫn thiếu ~25–40 %. ARM bớt SYN-ACK (2 → 0,5 %) và MIPSEL bớt RST (4,8 → 1,5 %): `recvfrom` khớp dataset hơn, nhưng ARM bớt phiên Telnet nên làm ít việc hẳn (strace −39 %), MIPSEL cờ RST / ACK tụt dưới dataset. Giữ mặc định repo, đợt 2 thử giá trị giữa.
**Đã thử:** Ước lượng dung lượng 7 MB / lượt → 21 GB cho hàng đợi là sai: lấy trung bình gộp cả lượt có realtime; lượt Phần I chỉ ~3 MB → ~9 GB.
**Kết luận / bài học:** Mỗi chỉ số nhận (`recvfrom`, cờ RST / ACK, lượng việc) kéo theo hướng khác nhau — không chỉnh theo 1 chỉ số; xem cả 3 bảng KS-D trước khi chọn. Tốc độ máy IoT phải hiệu chỉnh theo chip (x86 khác MIPS / ARM).
**Câu hỏi mở:** x86 1 máy vẫn thiếu ~30 % — CPU máy chủ CIC nhanh hơn từng nhân? Có cách nào bù (vd `-icount`, giảm tải khác) mà không đổi lệnh QEMU của CIC?

---

## 2026-10-27 — Nhiễu chạy lại ±20 %: K″ "đẹp" một phần do may (Quang)

**Bối cảnh:** Chạy lại 2 lần cấu hình chốt (ARM K‴, MIPS K″) để có nhiễu chạy lại trước khi so số máy / tinh chỉnh tiếp.
**Vấn đề / quyết định:** Cùng cấu hình, cùng 9 hash MIPS: `sendto` 21,8k / 13,8k / 17,3k (dataset 20,4k). K″ lần đầu là lần cao nhất — kết luận "MIPS khớp `sendto`" phải sửa thành "trung bình ~86 % dataset, dao động ±20 %". MIPS 2 máy (K‴) nằm trong khoảng đó → chưa nói được 2 hay 3 máy tốt hơn. Theo KS-D: strace lệch dataset ≈ nhiễu chạy lại (khớp); pcap 4–5 lần, sar ~2 lần (còn sửa được ở phía mạng).
**Đã thử:** Lệnh kiểm `sandbox check | grep -E "a|b"` gửi qua PowerShell → dấu nháy kép bị nuốt, `|` thành dấu nối lệnh bên Ubuntu, `tshark` chạy như lệnh riêng và bắt gói card `ens160` vài giây (tự dừng khi SSH đóng; xoá file tạm). Lệnh ssh có `|` / nháy lồng nhau → chạy bằng Bash tool, không qua PowerShell.
**Kết luận / bài học:** 1 lần chạy / cấu hình trên 10 hash chỉ đủ cho thay đổi lớn (K → K″); tinh chỉnh nhỏ phải có ≥ 2 lần chạy và nhiều hash (bộ 300). Báo kết quả theo khoảng, không theo 1 lần đẹp nhất.
**Câu hỏi mở:** Nhiễu chạy lại có nhỏ đi khi 75 hash / chip không, hay phải lặp mỗi cấu hình 2–3 lần?

---

## 2026-10-27 — Số máy MIPS: 1 lượt / cấu hình chưa đủ để kết luận (Quang)

**Bối cảnh:** K‴ chạy MIPS 2 máy với đúng cấu hình responder K″ (3 máy), để xem ít máy có cho nhiều syscall hơn như lượt A (1 máy > 3 máy).
**Vấn đề / quyết định:** Ngược lại: 2 máy cho `sendto` thấp hơn 3 máy ở cả 6 hash còn hoạt động (6–39 %), dù máy chủ nhẹ hơn (bận 16–26 % vs 23–38 %, steal 0). Bỏ hash hay phá máy `ed6baf48` không đổi kết luận. Không chốt số máy từ lượt này.
**Đã thử:** Kiểm tải máy chủ từng lượt (`host_during`), so từng hash, bỏ hash lỗi — không cái nào giải thích được.
**Kết luận / bài học:** Mức nhiễu giữa 2 lần chạy cùng cấu hình (Mirai quét IP ngẫu nhiên → trúng đích có / không trả lời khác nhau) chưa đo, mà có vẻ ~15–30 % — lớn hơn tác động mình đang tìm. Nhiễu nền của dist.py (dataset vs dataset, khác hash) không thay được nhiễu "chạy lại cùng hash". Phải đo nhiễu lặp lại trước, rồi mới so số máy, và so trên nhiều hash (bộ 300).
**Câu hỏi mở:** Chạy lại cùng cấu hình mấy lần là đủ? CIC có chạy mỗi hash nhiều lần không (dataset mỗi hash 1 lượt)?

---

## 2026-10-27 — Audit cuối ngày: so A với K đã đổi 2 thứ mà không biết (Quang)

**Bối cảnh:** Tranh thủ lúc chờ K‴, audit mọi thứ đã chạy trong ngày.
**Vấn đề / quyết định:** Bảng audit theo cấu hình từng đợt cho thấy tshark đổi 4.2.2 → 3.6.2 giữa A (11:00) và K (12:30) — lúc cài tshark 3.6 mình định "gộp vào lượt kiểm sau responder" rồi quên rằng như vậy K đổi cả tshark lẫn responder. Hash MIPS `ed6baf48` (Generic) phá máy IoT 5/7 lần, làm cụt strace của đợt chứa nó.
**Đã thử:** —
**Kết luận / bài học:** Mỗi đợt phải in ra cấu hình đầy đủ (QEMU, tshark, mạng + thông số, số máy) và so cấu hình hai đợt trước khi kết luận "đổi 1 thứ" — `audit_day.py` làm việc này. Hash hay hỏng log nên loại khỏi bộ so sánh nhỏ (10 hash / chip: 1 hash cụt là 10 % dữ liệu).
**Câu hỏi mở:** Có cần chạy A′ (A + tshark 3.6) để chứng minh tshark không ảnh hưởng không, hay ghi giới hạn là đủ?

---

## 2026-10-27 — Rà tái lập: 3 lỗi âm thầm; DNS mới là thứ kìm máy quét (Quang)

**Bối cảnh:** Sau K″, rà lại mọi thứ đã làm trong lúc chạy để bảo đảm lặp lại được.
**Vấn đề / quyết định:** (1) `provenance.repo_commit` của mọi lượt ghi `94c0d66` — repo git cũ trên Ubuntu, vì lab đồng bộ bằng `git archive` không đẩy `.git` → không lượt nào biết đã chạy code nào. Sửa: lab giữ commit `git stash create` ở `refs/sync/*`, ghi `.sync_rev`, `run.json` đọc vào `code_sync`. (2) `_hash_tree` (`worker_code_sha256`) gọi `sorted(os.walk())` nên `dirs[:]` không cắt được `__pycache__` → băm cả `.pyc`, mã băm khác theo máy. (3) `dist.py` cố định seed nhưng duyệt họ theo thứ tự `Counter` dựng từ set chuỗi — Python đổi thứ tự set chuỗi theo tiến trình (`-I` bỏ PYTHONHASHSEED) → bộ nền mỗi lần một khác. Phát hiện nhờ chạy lại K′ từ index đã lưu: cột sandbox giống hệt, cột nền khác.
**Đã thử:** Lần đầu băm commit sync trên laptop không khớp Ubuntu ở `cli` / `convert` — tưởng file thừa, hoá ra lỗi (2). Sed / heredoc làm hỏng ký tự thoát thêm 2 lần → chuyển hẳn sang Write / Edit.
**Kết luận / bài học:** "Lặp lại được" phải kiểm bằng cách chạy lại thật và so (diff), không chỉ lưu thông số: cả 3 lỗi đều không báo gì. Seed cố định chưa đủ — mọi thứ duyệt trước khi bốc ngẫu nhiên phải có thứ tự sắp xếp. K″: trả DNS đủ thì MIPS `sendto` về đúng dataset (23,7k vs 23,0k) — bỏ DNS (giả "Internet chập chờn") làm mã độc chờ timeout, kìm cả máy quét.
**Câu hỏi mở:** dataset MIPS có pcap RST / ACK 9 % mà `recvfrom` chỉ 256 — RST đó do máy IoT gửi đi chứ không phải nhận về? Cần tách chiều gói trong pcap dataset (chưa làm).

---

## 2026-10-27 — Responder trả lời quá tay; CRLF sửa tận gốc (Quang)

**Bối cảnh:** Sau A/B QEMU, lệch còn lại là phía nhận mạng (CIC ra Internet thật). Thử responder giả trả lời trong gateway, hiệu chỉnh từ bộ đếm sar của dataset.
**Vấn đề / quyết định:** sar dataset cho thấy MIPS nhận ≈ gửi (rx/tx 0,7–1) → đặt ~57 % đích trả lời RST / SYN-ACK. Kết quả K xấu hơn cả không trả lời: scanner Mirai đọc mọi gói về bằng raw `recvfrom` (2.170 vs dataset 256), bận xử lý nên gửi ít hẳn (`sendto` 8,5k vs 23k), strace vốn khớp thì lệch.
**Đã thử:** `statistic` mỗi gói → SYN gửi lại bị chọn lại, tỉ lệ sai → đổi u32 theo IP đích. Kéo features lần đầu lỗi vì danh sách do Python Windows ghi CRLF → `tar` không thấy file; gốc chung với lỗi scp: `core.autocrlf=true` cấp hệ thống, repo không có `.gitattributes`.
**Kết luận / bài học:** Bộ đếm gói nhận ở card (sar) gồm cả gói không phải trả lời cho mã độc → không dùng để hiệu chỉnh tỉ lệ trả lời; số đo gần hành vi nhất là syscall nhận (`recvfrom`) + cờ pcap. KS-D không cho hướng lệch → luôn kèm bảng trung bình (direction.py). Thêm phía nhận ảnh hưởng ngược lên phía gửi (máy giả lập chậm), nên chỉnh từng chút một. CRLF: chặn bằng `.gitattributes` (eol=lf) thay vì nhớ né scp.
**Cập nhật K′:** hiệu chỉnh theo `recvfrom` thì MIPS khớp ngay (320 vs 256) và pcap tốt hơn hẳn — xác nhận số đo đúng là syscall nhận. Nhưng `sendto` vẫn còn một nửa dù trả lời TCP rất ít → yếu tố khác của responder (nghi bỏ DNS 72 %) cũng kìm máy quét. Bài học: mỗi lần chỉ đổi 1 thông số, vì K đổi cùng lúc TCP + DNS + TTL nên giờ phải tách ra đo lại.
**Câu hỏi mở:** CIC nhận ~22 gói/s (MIPS) mà mã độc chỉ đọc ~2 gói/s — đó là gì (ICMP, rác Internet vào IP công cộng, broadcast LAN)? Có cần giả không, hay chỉ cần đúng `recvfrom`?

---

## 2026-10-27 — QEMU 6.2 như CIC: ảnh hưởng nhỏ; KS-D cần nền cố định (Quang)

**Bối cảnh:** Grilling gộp đề xuất; đưa "Ubuntu / QEMU giống dataset" lên ưu tiên 1. CIC chạy QEMU trong container `ubuntu:22.04`, nên giống CIC = userland 22.04, không phải cài lại VM.
**Vấn đề / quyết định:** Dựng `/opt/jammy` bằng debootstrap, QEMU 6.2 chạy qua patchelf + lệnh bọc (worker chạy user thường nên không chroot). A/B cùng 20 hash: 6.2 vs 8.2 lệch rất nhỏ (sar MIPS tốt hơn ~13–15 %); giữ 6.2 vì giống CIC mà không tốn hiệu năng. Lệch chính vẫn là phía nhận mạng → responder (k).
**Đã thử:** patchelf trỏ `/opt/jammy/lib64/ld-linux-x86-64.so.2` → segfault, vì đó là liên kết tuyệt đối về ld.so 24.04 (glibc 2.39 + libc 2.35). Lần đầu `dist.py` bốc bộ nền ngẫu nhiên riêng cho từng nhóm → 2 nhóm A/B so với 2 nền khác nhau, danh sách "lệch nặng" nhảy lung tung; cố định seed theo chip + bộ hash thì ổn. Heredoc lại làm mất `\` trong `
` (lần 2).
**Kết luận / bài học:** Trong rootfs khác bản, mọi liên kết tuyệt đối trỏ ra hệ chủ — kiểm `LD_TRACE_LOADED_OBJECTS`. So A/B bằng nhiễu nền thì nền phải giống hệt cho cả hai nhánh. Patch file Python có `
` → dùng Edit, không heredoc.
**Câu hỏi mở:** sar MIPS `proc` / `cswch` / `paging.fault` vẫn lệch quá nền — do tải máy CIC hay do lưu lượng nhận (ngắt)? Xem lại sau responder.

---

## 2026-10-27 — REA cho dịch ngược mẫu IoT: được ARM / x86, không được MIPS (Quang)

**Bối cảnh:** Cần biết mẫu ra mạng thế nào (C2, DNS, cổng quét) trước khi thiết kế responder giả Internet; thử REA (MCP / CLI dịch ngược cho agent).
**Vấn đề / quyết định:** Chạy REA trong Ubuntu (mẫu không ra khỏi lab), chỉ phân tích tĩnh trên bản sao rồi xoá. Khoá REA 6.4.0 (bản ≥ 2 tuần; repo có số sao / fork bất thường).
**Đã thử:** REA trên mẫu UPX chỉ thấy 2 hàm → phải `upx -d` trước. MIPS / MIPSEL: adapter Ghidra của REA chỉ nhận MIPS32R2, mẫu IoT là MIPS-I → lỗi `architecture_unsupported`, biến `REA_GHIDRA_LANGUAGE_ID` không qua được; `inspect-binary-layout` cần pwntools. Dùng `strings` cho MIPS. DarkNexus nén lạ, chưa gỡ được.
**Kết luận / bài học:** Mã độc IoT nén UPX nhiều (11/33) → bước gỡ nén là bắt buộc. Kết quả tĩnh khớp pcap động (cổng 23 / 2323 / 37215, C2 6969…) và giải thích phần thiếu của sar: C2 là IP ghi cứng, DNS 8.8.8.8 — ở CIC chúng gặp Internet thật.
**Câu hỏi mở:** Có cần Ghidra headless trực tiếp cho MIPS (đọc code, không chỉ chuỗi) không? Gỡ lớp nén DarkNexus?

---

## 2026-10-27 — Dataset CIC có Internet thật; pcap thiếu là thiếu gói trả lời (Quang)

**Bối cảnh:** Sau R1–R3, strace đã khớp nhưng pcap vẫn chỉ ~1/3 số cửa sổ. Thử đọc ngược dataset để biết mạng của CIC.
**Vấn đề / quyết định:** Bảng sar của dataset có bộ đếm mạng trong kernel máy IoT. Gói gửi của mình đã bằng dataset; khác hẳn ở gói nhận: MIPS CIC nhận ~1.500 gói (tường lửa OpenWrt bỏ gần hết), có ICMP time exceeded và TTL 56–63 — chỉ có khi đi qua router thật. Kết luận: máy IoT của CIC ra Internet thật, máy thật trả lời lượt quét.
**Đã thử:** Trước đó nghi INetSim / im lặng / cô lập hay DHCP / ICMP thiếu (đề xuất a, d). Không cái nào bù được phía nhận vì nó đến từ Internet.
**Kết luận / bài học:** Đọc bộ đếm trong sar trước khi đoán từ pcap: sar đo trong kernel máy IoT, tách được gửi / nhận / bị bỏ. Ràng buộc cô lập của mình nghĩa là pcap sẽ không bao giờ khớp hẳn nếu không giả lập phía trả lời.
**Câu hỏi mở:** Có giả lập "Internet trả lời" (trả SYN-ACK / RST / ICMP theo tỉ lệ đo từ dataset, vẫn cô lập) không, hay chấp nhận lệch pcap và ghi vào báo cáo? Hỏi GVHD: dataset có rò Internet thì mô hình học từ pcap có còn đúng với môi trường cô lập không?

---

## 2026-10-27 — R1–R3: lệch strace do INetSim và do tải, không do mẫu (Quang)

**Bối cảnh:** So dataset cho thấy sandbox lệch (thiếu `sendto`, RST / ACK nhiều, MIPS ít syscall). Thử 10 hash / chip thay vì chạy hết.
**Vấn đề / quyết định:** Mạng im lặng và cô lập cho kết quả strace gần trùng dataset (cosine p10 0,99), INetSim thì không → Phần I nên bỏ INetSim. MIPS cần ít máy song song: 1 máy mới đủ số syscall (3 máy còn 0,83, 4 máy 0,30).
**Đã thử:** Giả thuyết (c) "MIPS ít syscall vì mẫu ít việc" sai — cùng mẫu, cùng mạng, bớt máy là số syscall lên đủ. R1 đổi cả mạng lẫn số máy ARM nên chưa tách được phần nào do cái nào.
**Kết luận / bài học:** Mỗi lượt thử nên đổi 1 thứ; 10 hash đã đủ thấy xu hướng rõ (tốn ~1 h thay vì cả đêm). Chạy MIPS 1 máy đắt gấp ~3 lần thời gian.
**Câu hỏi mở:** Chốt mạng im lặng hay cô lập cho Phần I (10 hash ARM không phân biệt được)? MIPS 1 hay 2 máy? pcap vẫn chỉ ~1/3 số cửa sổ và dataset có 5–9 % gói RST / ACK — CIC có gì trả lời mẫu? sar MIPS CIC rớt dòng (88) nhưng syscall bằng lượt 1 máy của mình — vì sao?

---

## 2026-10-26 — Triage gần như không thêm mẫu (Quang)

**Bối cảnh:** Tìm thêm nguồn tải cho các hash dataset chưa có mẫu ở MB / MalShare / URLhaus / YARAify / VirusShare / Hybrid Analysis.
**Vấn đề / quyết định:** Tra 3.738 hash còn thiếu (bỏ Unknown theo D12) trên tria.ge chỉ ra 3 (~0,08 %). Hash nào Triage có thì hầu như đã có ở nguồn khác (Triage nhận nhiều mẫu từ MB). Giữ nguồn trong code nhưng không trông vào nó nữa.
**Đã thử:** Gọi API bằng `urllib` (User-Agent mặc định) thì Cloudflare chặn `403 error code: 1010` dù key đúng; `requests` với UA riêng thì qua. 0/20 lúc thử đầu là thật, không phải lỗi parse (đã kiểm bằng hash chắc chắn có).
**Kết luận / bài học:** Nguồn nào cũng phải thử bằng 1 hash chắc chắn có trước khi tin kết quả "not_found" hàng loạt. Hash thiếu còn lại (~5.400) nhiều khả năng không còn nguồn công khai.
**Câu hỏi mở:** Có cần thử thêm nguồn trả phí / xin trực tiếp nhóm CIC không, hay chấp nhận 5.195 / 10.596 hash có mẫu?

---

## 2026-10-27 — Terminal cài, dashboard chạy; báo hỏng giả khi đang chạy (Quang)

**Bối cảnh:** Lab (terminal) và dashboard lệch nhau: e2e mở dashboard nhưng terminal vẫn hỏi chạy gì; lựa chọn mạng khác nhau, thiếu mạng im lặng / bộ hash cố định; tab Sửa lỗi báo đỏ mục realtime ở Phần I và không có nút sửa.
**Vấn đề / quyết định:** Chốt: terminal lo cài / kiểm / gửi mẫu / bật worker, dashboard lo chọn chạy + chạy + theo dõi + kiểm / sửa phía Ubuntu. Lựa chọn chạy giống nhau ở cả hai nơi. Sửa trên dashboard chỉ là `sandbox check -y` trong Ubuntu, khoá khi đang chạy; phía laptop vẫn `lab doctor`.
**Đã thử:** `sandbox check` lúc đang có lượt báo "kiểm thật cô lập KHÔNG đạt" — thật ra 350 mục đạt, chỉ 2 máy đang chạy mẫu bị bỏ qua và bị tính là hỏng. Ô Tiến độ Phần I trống vì chỉ theo tmux `sbxrun` mà script thí nghiệm dùng tên khác. Dấu venv "hỏng" chỉ vì danh sách gói phụ đổi; gói đủ (pip `--no-index --dry-run`).
**Kết luận / bài học:** "Bỏ qua" khác "hỏng": máy bận đã được kiểm trước lượt của nó. Lượt chạy thí nghiệm cũng phải đi qua đúng tên phiên / đường mà dashboard theo dõi. Sửa script Python bằng heredoc phải tránh `\\`: công cụ làm mất 1 dấu, `\a` thành ký tự BEL trong lab.ps1 (đã bắt và sửa).
**Câu hỏi mở:** Có cần nút "Kéo kết quả về" (lab pull) trên dashboard không?

---

## 2026-10-27 — Chuẩn bị thử 10 mẫu: bỏ DHCP, pcap ít vì mẫu gửi ít (Quang)

**Bối cảnh:** Muốn ít lượt chạy thử, ~10 mẫu / lượt. Gom đề xuất thành R1–R3, mỗi lượt đổi 1 yếu tố.
**Vấn đề / quyết định:** Bỏ đề xuất DHCP: máy IoT đặt IP tĩnh (`analysis.py`), bên CIC nối bridge Docker không có máy chủ DHCP → DHCP của CIC cũng không ai trả lời. pcap ít cửa sổ không phải do bắt gói bị cắt (đủ ~118 s) mà do mẫu gửi ít gói (ARM ~1/5, MIPS ~1/3 dataset) → nghi do cách mạng trả lời, R1 (mạng im lặng) thử đúng điểm này.
**Đã thử:** Đặt `SLOTS_X86` không ăn: `load_conf` dùng regex `[A-Z_]+` bỏ qua khoá có chữ số. Kiểm từng chip sau khi đặt mới thấy.
**Kết luận / bài học:** Kiểm tiền đề của đề xuất bằng code / cấu hình thật của CIC trước khi làm (DHCP). Thêm khoá cấu hình mới thì kiểm giá trị đọc ra cho đủ các chip, không chỉ 1.
**Câu hỏi mở:** 10 mẫu chỉ thấy khác biệt lớn; sar ARM rớt dòng (~11 %) cần thêm phân bố số dòng / steal để kết luận.

---

## 2026-10-27 — ARM rớt dòng sar là do máy IoT thiếu CPU, hạ tầng khác CIC (Quang)

**Bối cảnh:** Thấy ARM hay bị ngắt giữa / không có sar, khác dataset; muốn hạ tầng giống CIC.
**Vấn đề / quyết định:** Số liệu không cho thấy ARM bị ngắt nhiều (thiếu sar hẳn 2,5 % ≈ dataset 2 %). Cái khác thật: dataset ARM không có hash nào 100–118 dòng sar, sandbox ARM 11–37 % (nặng nhất khi có realtime / 4 vCPU) → sar trễ nhịp vì máy IoT thiếu CPU. Hạ tầng còn khác CIC: Ubuntu 24.04 / QEMU 8.2.2 / tshark 4.2.2 (CIC 22.04 / 6.2 / 3.6), 4 máy / 25 s cho mọi chip (CIC ARM 2 máy / 60 s, chip khác 3 / ~25 s). Tài liệu đối chiếu đã ghi "dùng Ubuntu 22.04" nhưng triển khai thành 24.04.
**Đã thử:** Chỉ phân tích, chưa đổi gì; đề xuất (f)–(j) chưa chọn.
**Kết luận / bài học:** "Dấu vân tay" hiệu năng của dataset (số dòng sar theo chip) là thước đo hạ tầng tốt: ARM / x86 phải đủ 119–120 dòng, MIPS / MIPSEL thiếu ~22 dòng. Quyết định trong tài liệu thiết kế phải được kiểm lại khi triển khai.
**Câu hỏi mở:** QEMU 6.2 vs 8.2 lệch bao nhiêu syscall / 120 s? Có cần cả tshark 3.6 không?

---

## 2026-10-27 — Gỡ hẳn chức năng chạy lành tính tự build (Quang)

**Bối cảnh:** Mục tiêu hiện tại là pipeline ra dữ liệu mẫu thật gần dataset nhất; lành tính tự build (LLM viết, build chéo 4 chip) đã tạm dừng từ 26/10 nhưng code, lệnh, dữ liệu vẫn còn.
**Vấn đề / quyết định:** Gỡ hẳn chức năng (code, lệnh, dashboard, tài liệu sandbox, dữ liệu trên Ubuntu). Giữ lớp `Benign` của dataset / mô hình (`src/offline`, nhãn dataset): đó là nhãn huấn luyện, không phải chức năng sandbox. Giữ worklog / journal / README thí nghiệm cũ làm lịch sử. Đồng thời bỏ 200 lượt mẫu thật của các đợt hỏng / quá tải khỏi tập dữ liệu.
**Đã thử:** Xoá hẳn dữ liệu trên Ubuntu bị chặn (không đảo ngược được) → chuyển sang `_xoa_20261027/` và `runs_bo/`, dựng lại `features/` từ features từng lượt (không cần convert lại). Đồng bộ code bằng lab không xoá file đã bỏ trên Ubuntu → phải dọn bản sót `emu/sandbox/benign`.
**Kết luận / bài học:** Bỏ dữ liệu thì chuyển sang thư mục bỏ trước, xoá sau khi người dùng xem. `rebuild` không dọn tập cũ: muốn bỏ tập thì phải dọn `features/` rồi gộp lại. Đồng bộ lab chỉ thêm / ghi đè, không xoá.
**Câu hỏi mở:** Nếu sau này cần lành tính cho huấn luyện lại (Phần II), lấy từ đâu khi đã bỏ bản tự build? `experiments/part1_clean_20261026/run_part1.sh` / `pick_set.py` còn gọi `--benign` (lịch sử, không chạy lại được).

---

## 2026-10-26 — So mọi đợt với dataset: cô lập gần hơn INetSim, còn lệch tốc độ chip (Quang)

**Bối cảnh:** Bỏ chạy lành tính; cần biết pipeline ra đã gần dataset chưa. So 752 lượt mẫu thật, 12 đợt, cùng hash.
**Vấn đề / quyết định:** Đợt cô lập (25/10 sáng) khớp dataset nhất về phân bố syscall và cờ pcap; mọi đợt INetSim lệch theo cùng một kiểu (RST / ACK nhiều, `socket` / `connect` lặp, thiếu `sendto`). Củng cố hướng gateway im lặng. Có 3 lệch không do mạng: pcap ít cửa sổ, strace MIPS / MIPSEL / x86 ít syscall, sar MIPS dataset ít dòng.
**Đã thử:** Script so đọc cả row group strace của dataset (~1 triệu dòng × 123 cột) → laptop hết RAM khi máy ảo giữ 12 GB. Sửa: đọc cột Hash trước, bỏ row group không cần, đọc theo nhóm cột vừa ngân sách RAM dò lúc chạy, RAM thấp thì chờ / dừng. Không cần bật máy ảo để so (dữ liệu kéo về laptop). Suýt convert lại toàn bộ trên Ubuntu trong khi features từng lượt đã có sẵn.
**Kết luận / bài học:** Xử lý file lớn trên laptop phải có giới hạn RAM theo RAM trống thật, không theo kích thước lô cố định. Dùng kết quả có sẵn trước khi chạy lại. Các đợt khác bộ hash nên so giữa đợt chỉ là xu hướng; muốn chốt phải chạy cùng bộ hash (45 ARM) ở cô lập / silent / INetSim.
**Câu hỏi mở:** Vì sao pcap ít cửa sổ cả khi cô lập? MIPS / MIPSEL / x86 chậm hơn CIC (KVM vs TCG lồng)? CIC chạy sar MIPS khác khoảng lấy mẫu?

---

## 2026-10-26 — Gateway "im lặng" thay vì INetSim trả lời mọi thứ (Quang)

**Bối cảnh:** So 45 hash ARM: pcap dataset 79 % SYN / 3 % RST, sandbox 52 % SYN / 22 % RST / 47 % ACK. "Internet thật" của CIC phần lớn là mẫu quét Telnet ra ngoài và không ai trả lời; sandbox thì INetSim dummy nhận mọi cổng (SYN-ACK) và ICMP được DNAT về .1.
**Vấn đề / quyết định:** Thêm chế độ `--silent`, vẫn cô lập hoàn toàn (không lên cloud, không Internet thật): chỉ DNS + cổng dịch vụ INetSim (21, 25, 80, 110, 443, 6667; UDP 69, 123) được trả lời; gói khác không nat nên không tới tiến trình nào, kernel bỏ (ip_forward=0, FORWARD DROP). Gói tới thẳng .1 (tên miền giải ra .1) cũng chỉ vào được đúng các cổng đó, cổng khác DROP chứ không RST. Tách tập convert `silent+…` để không trộn với `inetsim+…` (D7).
**Đã thử:** Thử bằng máy dò netns gắn br0: Telnet / cổng lạ / ping đều timeout, tcpdump không thấy RST nào, HTTP / HTTPS / DNS có trả lời.
**Kết luận / bài học:** DROP "miễn phí" nhờ gateway là ngõ cụt sẵn: chỉ cần bỏ luật REDIRECT dummy, không cần thêm luật chặn mới, nên không mở thêm đường ra nào.
**Câu hỏi mở:** DHCP (dataset 10 %) và ICMP unreachable (2,7 %) chưa giả; chờ kết quả 45 hash ARM rồi mới quyết có cần không. C2 Telnet trên tên miền (giải ra .1, cổng 23) giờ cũng im lặng — đúng với C2 chết nhưng sai nếu C2 của dataset còn sống.

---

## 2026-10-26 — Bộ sạch Phần I so với dataset: lệch chủ yếu ở mạng (Quang)

**Bối cảnh:** Kiểm dữ liệu ra đã "y hệt dataset" chưa. So 45 hash ARM (cùng hash có trong dataset) sau khi chạy với INetSim, 8 vCPU, 4 máy, không realtime.
**Vấn đề / quyết định:** Định dạng đã khớp hoàn toàn (cột, thứ tự cột, cửa sổ, sar 119 dòng). Nội dung lệch ở chỗ mẫu cần mạng: pcap chỉ ~20 % số cửa sổ, nhiều RST / ACK (INetSim / gateway trả RST cổng lạ), thiếu UDP / DHCP / ICMP; strace 12/45 hash ít hơn một nửa syscall (dataset nhiều `sendto`, tức C2 thật trả lời rồi mẫu gửi tiếp / tấn công; sandbox kẹt vòng `socket` / `connect`). CPU máy IoT trong sar bận hơn (usr 3 vs 1 %).
**Đã thử:** Lúc đầu so ra 0 hash chung vì tên thư mục lượt có hậu tố giờ `_YYYYMMDDhhmmss`; parquet dataset đọc cả file thì hết bộ nhớ Arrow → đọc có `filters` theo hash.
**Kết luận / bài học:** Phần cứng / QEMU / sar đã đủ gần (sar khớp, 24/45 hash strace trùng số cửa sổ). Khoảng cách còn lại là mạng: không có Internet thật thì không ra được pcap / strace của pha "C2 trả lời". Muốn gần hơn phải giả C2 / mạng sát hơn (DHCP, ICMP, trả lời TCP thay vì RST), không phải chỉnh phần cứng.
**Câu hỏi mở:** Có được phép giả C2 (phát lại phản hồi C2 từ pcap dataset) không, hay chấp nhận lệch mạng và ghi vào báo cáo? So tiếp MIPS / MIPSEL / x86 khi chạy xong.

---

## 2026-10-26 — Phần I / Phần II, bỏ lành tính, chỉ chạy mẫu thật (Quang)

**Bối cảnh:** Sau tối ưu phần cứng + audit, cần dữ liệu sạch để đưa Tâm.
**Vấn đề / quyết định:**
- Chia **Phần I** (chạy ra dữ liệu y dataset gốc, ưu tiên, chưa đưa vào mô hình) và **Phần II** (realtime + E9, làm sau). Phần I chạy KHÔNG realtime: bộ đọc realtime ăn 40–75 % 1 vCPU / máy, gần ngang QEMU.
- Mạng chuẩn Phần I = INetSim (CIC ra Internet thật, nhóm không được); cô lập chỉ để đối chiếu. Bộ sạch ban đầu 360 hash × 2 mạng (~9,5 h) → bỏ cô lập → rồi bỏ luôn lành tính: chỉ chạy mẫu thật (180 bộ cố định theo tỉ lệ họ dataset, rồi cả hàng đợi).
- Bỏ chạy lành tính khỏi lab / dashboard (lệnh `sandbox run --benign` vẫn còn).
**Kết luận / bài học:** Mục tiêu "gần dataset nhất" quyết định cấu hình: không realtime, 4 máy không quá tải, tách tập theo phần cứng / realtime để không trộn. Lành tính tự build là câu hỏi khác (domain lành tính), để sau.
**Câu hỏi mở:** Khi cần lành tính cho huấn luyện lại (Phần II), dùng lành tính LLM đã chạy (một phần) hay chạy bổ sung cùng cấu hình?

---

## 2026-10-26 — Tối ưu phần cứng: chi phí theo từng chip, đừng kết luận từ 1 lần nhìn (Quang)

**Bối cảnh:** Chọn số máy IoT / chip cho đợt dài (~3.000 mẫu) trên máy ảo 8 vCPU / 12 GB.
**Vấn đề / quyết định:**
- Số đo "110 % 1 vCPU mỗi máy" (25/10) đo lúc 4 vCPU bị chiếm hết → QEMU bị giành CPU, đo thấp. Đo lại lúc 8 vCPU: QEMU muốn gần trọn 1 nhân (trung vị 95–99 %), mỗi máy 141–163 % tuỳ chip; bộ đọc realtime ARM ăn hơn cả QEMU; RAM bộ đọc ≈ RAM máy IoT (MIPSEL / x86 512 MB → ~640 MB). Ghi theo chip, công thức lấy chip nặng nhất.
- 18:00 thấy x86 rảnh 1–5 % → mình báo "x86 quá tải, hạ 3 máy". Tính cả đợt thì x86 rảnh trung bình 17–27 %; chip nào cũng có lúc về 0 % (dồn tải ngắn). Giữ 4 máy cho mọi chip.
- 3 / 4 / 5 máy mỗi cấu hình lấy mẫu khác nhau → thời gian 1 lượt phụ thuộc mẫu hơn số máy; `RUN_GAP` 25 s không thấy khác (giữ vì giống nhịp CIC 24–27 s).
- scp file từ thư mục làm việc Windows (CRLF do git autocrlf) làm `sandbox_env.sh` chết ở `set -o pipefail`.
**Kết luận / bài học:** Chỉ số quá tải lấy trung bình cả đợt + hàng đợi CPU, không lấy 1 lần `top`. So cấu hình thì cố định bộ hash, không thì chỉ so được CPU / trễ, không so thời gian lượt. Code sang Ubuntu luôn qua đồng bộ của lab.
**Câu hỏi mở:** Dồn tải ngắn (rảnh 0 %, hàng đợi 12–31) có làm sar / strace lệch không? Muốn biết phải so số dòng sar / syscall của cùng hash chạy 3 vs 4 máy.

---

## 2026-10-26 — Thông số máy phải tính động, không ngưỡng cố định (Quang)

**Bối cảnh:** Chuẩn bị nâng máy ảo; doctor đề xuất trần 4 vCPU / 8 GB và "≥ 7,6 GB → 4 máy, ≥ 5,6 GB → 2 máy", trong khi laptop 16 luồng / 28 GB.
**Vấn đề / quyết định:** Mọi thứ dựa trên thông số, IP, cần dò tìm đều phải tính động, cả script liên đới. Đổi sang: hằng số chỉ là **số đo** có ngày (CPU / RAM mỗi máy IoT lúc chạy mẫu, gồm bộ đọc realtime mà ngưỡng cũ quên tính), số máy cho phép = min((vCPU − 1) × 100 / 110, (MemTotal − nền) / 1172); RAM laptop tự dùng đo lúc chạy thay `WINDOWS_RESERVE=4096`; dải Host-only mới chọn dải chưa trùng. IP máy ảo / card NAT / user vốn đã dò động (`FindIp`, `VmMacs`, `UserCandidates`).
**Kết luận / bài học:** Ngưỡng cũ cho 4 vCPU chạy 3 máy, công thức từ số đo nói 2 — khớp với việc CPU đầy (rảnh 6 %) ở đợt 3 máy. Ngưỡng cố định giấu đi chi phí mới (bộ đọc realtime ~40 % mỗi máy).
**Câu hỏi mở:** Số đo CPU đo lúc QEMU bị giành CPU nên có thể thấp hơn nhu cầu thật; sau khi lên 8 vCPU nên đo lại. D13 (tối đa 3 máy, theo đợt từng chip) cần nhóm cập nhật nếu chạy > 3 máy. Mặc định `MAX_PARALLEL` khi chưa có conf (lib.sh 4, sandbox.py 4) vẫn là số cố định, `sandbox check` sửa lại theo máy.

---

## 2026-10-26 — Đường realtime về laptop: giữ đường hầm ssh, tự nối lại; nâng máy ảo (Quang)

**Bối cảnh:** Đường hầm `ssh -R 9900` chết 3 lần trong 1 ngày (Ubuntu tải nặng, máy ảo khởi động lại), phải mở tay; CPU Ubuntu đầy (4 vCPU).
**Vấn đề / quyết định:**
- Đã đề xuất A: Ubuntu gửi thẳng `192.168.252.1:9900` (bỏ đường hầm). Kiểm lại: route có, máy IoT không chạm được laptop (netns riêng, `ip_forward=0`, gateway DROP / REDIRECT tại chỗ), nhưng phải mở luật tường lửa và laptop còn Tailscale (Private) + Radmin VPN → sai phạm vi luật là lộ cổng. Thấy nhiều rủi ro → **chọn giữ đường hầm, dashboard chạy nó trong vòng tự nối lại**; bên gửi đã có hàng đợi 20.000 bản tin + thử lại 2 s (~8 phút / máy) nên đứt vài giây không mất bản tin.
- Rủi ro thật nằm ở dashboard, có ở mọi hướng: chuỗi strace do mã độc tạo → chỉ hiện bằng `textContent` (không `innerHTML`); dashboard ở 127.0.0.1 có nút chạy mẫu thật → mọi lệnh cần token + kiểm Origin / Host (chống trang web lạ gọi lén).
- Nâng máy ảo 4 → 8 vCPU, 8 → 12 GB (laptop Ryzen 7 5800H 16 luồng, 28 GB): QEMU giả lập ARM/MIPS bằng phần mềm nên ăn CPU thuần. Làm sau đợt đo ngắn, rồi đo lại để chọn số máy (>3 máy là đổi D13).
**Kết luận / bài học:** Khi so 2 hướng, tách rủi ro "của đường truyền" khỏi rủi ro "của chỗ hiển thị"; phần sau phải chặn dù chọn hướng nào.
**Câu hỏi mở:** Có chạy 4–5 máy IoT sau khi nâng không (D13).

---

## 2026-10-26 — Lab chuyển sang dashboard web Minecraft (Quang)

**Bối cảnh:** lab.ps1 + tmux chia ô hay vỡ (ô bước bị bó, phím mũi tên in rác, đóng cửa sổ là dừng chạy), khó cho người khác dùng.
**Vấn đề / quyết định:** (grilling) Ban đầu tính exe, đổi sang dashboard web localhost cho dễ tiếp cận. Chạy trên laptop (chỉ laptop bật được VMware / NAT, bộ nhận realtime + E9 ở đây), Python FastAPI + HTML/JS thuần, SSE, chỉ 127.0.0.1. `lab.ps1` giữ bước 1 (cài trong terminal) rồi tự mở dashboard; doctor / sửa về sau trên dashboard, y/N vẫn bấm tay, mẫu thật xác nhận lần 2, mạng chưa cô lập thì khoá nút. Lượt chạy trong tmux nên đóng trình duyệt không dừng. Phong cách thuần Minecraft nhưng tự vẽ (canvas sinh texture), không dùng tài sản Mojang. Mẫu giao diện tĩnh trước, duyệt rồi mới nối.
**Đã thử:** Press Start 2P không có dấu tiếng Việt → chỉ dùng cho logo chữ không dấu, còn lại VT323.
**Kết luận / bài học:** Gỡ Wazuh bị kẹt ở script `prerm` của wazuh-manager vì đã xoá `/var/ossec` trước khi purge xong → lần sau purge trước, xoá thư mục sau.
**Câu hỏi mở:** Font cần tải về repo để chạy khi cô lập (mẫu đang dùng Google Fonts). Dashboard thay hẳn lab.ps1 lúc nào.

---

## 2026-10-26 — Đọc kết quả đợt INetSim: bộ đọc realtime ăn 1/3 CPU, hai đợt khác bộ hash (Quang)

**Bối cảnh:** Trả lời câu hỏi phần cứng (A1–A7) và dữ liệu (B1–B3) sau đợt INetSim 25–26/10 (`emu/sandbox/experiments/inetsim_batch_20261025/`).
**Vấn đề / quyết định:**
- Bật `pidstat` theo tiến trình trước đợt mới thấy: QEMU 186 %, bộ đọc realtime 120 % (thang 400 %), ARM thì bộ đọc còn hơn QEMU. Không có pidstat thì chỉ biết "CPU đầy", không biết nên giảm máy hay tối ưu bộ đọc.
- Đếm lại mới thấy **x86 chưa chạy lành tính nào** trong đợt này; trước đó mình đọc "worker x86 dừng" thành "x86 xong 45" nên tưởng x86 đã xong.
- Đợt INetSim và đợt đêm **không chung hash nào**: hàng đợi lấy mẫu chưa chạy. ARM đêm toàn ngoài Mirai, ARM INetSim 39 Mirai → mọi so sánh "có mạng / không mạng" lẫn với đổi mẫu.
- `sar.out` hỏng đi theo mẫu: hash có `in_sar = 0` trong `hash_list.csv` (CIC cũng mất sar) hỏng 4/11 lượt, hash `in_sar = 1` chỉ 5/463. Nhãn Unknown thì đi với `in_strace = 0` (2.647/2.647), không phải `in_sar`.
- HGB của sklearn trên máy này báo "window shape cannot be larger…" — thật ra do giá trị vô cực trong đặc trưng gộp; thay inf → NaN rồi dùng RandomForest.
**Kết luận / bài học:** Báo số đếm thì đếm từ run.json theo chip × loại × trạng thái, đừng suy từ trạng thái worker. So điều kiện chạy (mạng, realtime) phải cố định bộ hash, không thì kết quả là của bộ mẫu. AUC lành/độc ~1 chưa chắc là hành vi: lành và thật chạy khác giờ, khác tải máy.
**Câu hỏi mở:** Giảm CPU bộ đọc (quét 1 s, hay tắt realtime khi thu offline) tăng được bao nhiêu lượt/giờ? Chạy 4 máy có hết RAM không (đã swap ở 3 máy)? Cần đợt đo ngắn 2/3/4 máy × realtime bật/tắt.

---

## 2026-10-26 — Chạy lại đợt hỏng: "bỏ bài đã chạy" không phải "chạy bù" (Quang)

**Bối cảnh:** Chạy lại đợt 20:41 sau khi `sandbox run` chết 22:26 (MIPSEL lành còn thiếu ~24).
**Vấn đề / quyết định:**
- Tưởng lab sẽ "chạy nốt MIPSEL" — sai: `--benign --limit 45` bỏ 148 bài đã đạt rồi lấy 45 bài **mới** mỗi chip (kho lành còn nhiều) → thêm 180 lành, chậm mẫu thật ~3 h. Chọn dừng (Ctrl+C), chạy mẫu thật trước, bù lành MIPSEL sau bằng `--limit 24` chỉ chip đó.
- `sandbox run --realtime mipsel` lỗi tham số (mã 2): `--realtime` có `nargs="?"` nên nuốt từ đứng sau làm giá trị (chỉ nhận ram / agent). Menu lab đặt chip trước nên không dính; lệnh `lab.ps1 run -Realtime <chip>` thì dính → đã đổi thứ tự.
- `pkill -f "[v]mstat 1 2 | tail -1"` qua ssh: `|` trong mẫu là phép "hoặc" của regex → khớp luôn shell ssh của chính lệnh (exit 255). Lần này vô hại (cũng là thứ cần tắt).
**Kết luận / bài học:** Muốn bù chỗ thiếu thì đếm thiếu bao nhiêu rồi `--limit <thiếu> <chip>`, đừng chạy lại cả kế hoạch. Mã lỗi cuối lab sau Ctrl+C phản ánh lượt bị dừng, phải xem `Xong: N đạt, M lỗi/huỷ` từng lượt.
**Câu hỏi mở:** Có nên cho `sandbox run --benign` hiểu `--limit` là "tổng N bài đạt cùng điều kiện mỗi chip" (tự bù) không? Hiện chưa sửa, dùng tay được.

---

## 2026-10-25 — Lab báo hỏng giữa đợt nhưng Ubuntu vẫn chạy: ssh keepalive rớt khi máy tải nặng (Quang)

**Bối cảnh:** Đợt thu dữ liệu 20:41 chế độ tách (lành → làm sạch → thật). 22:10 lab báo "Làm sạch lỗi: không chạy mẫu thật".
**Vấn đề / quyết định:** Ubuntu tải 15 (3 QEMU + 3 bộ đọc realtime, CPU 0 % rảnh), ssh không trả keepalive trong 45 s (`ServerAliveInterval=15`, `ServerAliveCountMax` mặc định 3) → ssh của lab thoát, lab tưởng lượt lành đã xong. `sandbox run --benign` trong Ubuntu vẫn sống (MIPSEL còn ~36 mẫu), nên `sandbox stop` từ chối ("đang chạy mẫu, chờ xong hoặc --force") → lab bỏ lượt mẫu thật. Chọn: nâng `ServerAliveCountMax=40` (chịu 10 phút im lặng) thay vì bỏ keepalive hẳn.
**Đã thử:** Chỉ nâng keepalive là chưa đủ: 22:26 `sandbox run` chết luôn (không dòng lỗi, bộ đọc realtime chết cùng lúc), nhiều khả năng Ubuntu dọn phiên ssh chết từ 22:10 và SIGHUP mọi thứ trong terminal của phiên (sudo log ghi TTY=pts/0). Chưa có dòng log chứng minh trực tiếp.
**Kết luận / bài học:** Lab coi "ssh thoát" là "lệnh xong" — sai khi kết nối rớt. Lệnh chạy hàng giờ không được gắn vào terminal của ssh: giờ lab chạy trong tmux `sbxrun` rồi gắn vào xem, rớt thì gắn lại, mã thoát lấy từ file. Hệ quả: đóng cửa sổ lab không còn dừng `sandbox run` (muốn dừng: Ctrl+C trong màn tmux hoặc `sandbox stop --force`).
**Câu hỏi mở:** Nếu Ubuntu khởi động lại giữa đợt thì tmux cũng mất — chưa xử lý (chưa gặp).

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

**Bối cảnh:** chuẩn bị đợt chạy dài, cần biết vì sao realtime đọc RAM lại trễ hơn forwarder.
**Vấn đề / quyết định:** đo thấy 3 bộ đọc RAM ăn ~100 % CPU mỗi cái, QEMU chỉ còn 9–27 % → máy IoT chạy chậm, tức "không đụng gì trong máy" nhưng vẫn làm lệch dữ liệu. Profile: đọc `/proc/<pid>/mem` 0,36 s + dò strace 0,18 s mỗi giây. Đổi sang `process_vm_readv` (nhanh ~10 lần) + chỉ đọc / dò trang vừa bị ghi (soft-dirty) + `nice 19`. Giữ cách đọc RAM (không đổi gì trong máy) thay vì forwarder (nhanh hơn nhưng lệch sar, phải tập riêng): chốt "nhanh mà dữ liệu bằng hoặc hơn thì áp dụng". Mẫu thật xếp ngoài Mirai trước theo đề xuất phiên slave1.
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
**Vấn đề / quyết định:** Bật `SAMPLE_RUN_APPROVED=yes` (trước đó luật là chỉ bật khi Sab/GVHD đồng ý). Menu Chạy có 2 chế độ: chung 1 lượt (`--with-benign`, nhanh) và tách riêng (lành tính có kết quả trước, dừng / bật lại worker rồi mới chạy mẫu thật). Mỗi mẫu vẫn chạy trên image giải nén mới (`analysis.py` giải nén `image.zip` mỗi lần), nên "làm sạch" ở chế độ 2 là làm sạch worker / mạng giữa 2 lượt, không phải đĩa máy IoT.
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
**Câu hỏi mở:** Có cần tắt Hyper-V không: đo thử 1 lượt mẫu với Hyper-V bật vs tắt (trên máy không dùng Windows Hello) để biết độ lệch số đo. Laptop hiện `Scenarios\WindowsHello`=0, HVCI thật =0, VBS=0 — chưa đặt lại.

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
**Đã thử:** Lần đầu sửa xong thì roll back để xem lại, sau đó làm lại y hệt.
**Kết luận / bài học:** Hold-out cây trước đây dùng mean toàn bộ dữ liệu rồi `fillna(0)` → số liệu cũ hơi lạc quan; khi chạy lại, kết quả có thể giảm nhẹ, đó là số đúng hơn chứ không phải lỗi.
**Quyết định thêm:** Đã thử chạy lại `train_tree_models.py` rồi dừng giữa chừng (lúc đang đọc STRACE, chưa ghi file nào): dự án đang ở mức nghiên cứu, chưa train lại.
**Câu hỏi mở:** Chưa chạy lại pipeline trên dữ liệu thật, số liệu cũ (nếu có) vẫn là số bị rò rỉ. Scaler của LSTM chưa vào contract — cần khi xuất LSTM. Test "C và Python cùng nhãn" chưa viết.
