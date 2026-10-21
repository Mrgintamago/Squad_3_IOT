# Worklog — Squad_3_IOT

> **Ghi gì:** việc đã làm, ngắn gọn, có link commit/file. Mỗi buổi làm việc 1 dòng.
> **Không ghi:** suy nghĩ, lý do, bài học → để vào `docs/JOURNAL.md`.
> Mục mới nhất ở **trên cùng**.

## Mẫu

```
| YYYY-MM-DD | Tên | Việc đã làm | Kết quả / link | Giờ |
```

---

## Tuần 2 (2026-10-19 → 2026-10-25)

| Ngày | Người | Việc đã làm | Kết quả / link | Giờ |
|------|-------|-------------|----------------|-----|
| 2026-10-21 | Claude | Nhánh `feature/realtime`: 1 lệnh mỗi OS (`emu/sandbox/lab.sh` Linux cả laptop lẫn trong Ubuntu, `lab.ps1` Windows), menu/help theo nhóm; forwarder realtime phía Ubuntu → JSONL / Wazuh (syslog) / Splunk (HEC), VM SIEM riêng headless; tuỳ chọn hạ ghi đĩa; đo 4 chip | `cli/realtime.py`, `lab.sh`, `lab.ps1`, `analysis.py` (móc tuỳ chọn, `worker/CHANGES.md`), `rt_measure.py` + `ket_qua_2026-10-21.md`: replay journal cần cho MIPS/MIPSEL/x86, trễ keep 9–16 s (tối đa 24–37), dirty 0,7–2,9 s (tối đa 2–6), dirty lệch `disk.tps` +0,4…+2,3 SD và `memory.dirty` −0,4…−0,9 SD; follow đầu-cuối ARM + MIPS khớp từng byte; handoff mục 8 | 3h |
| 2026-10-21 | Claude (theo handoff của Quang) | Nhánh `feature/realtime`: làm mục 4 của handoff — lệnh `sandbox` theo máy, `run` theo đợt từng chip, `run/selftest --inetsim`, `sandbox_env.sh` cài/tắt INetSim, `lab run --inetsim`, `console <máy>`, tài liệu | `cli/sandbox.py`, `setup/sandbox_env.sh`, `net/sandbox_net.sh` (`sim-info`), `host/lab.sh`, `host/lab.ps1`, `README.md`, `worker/CHANGES.md`; shellcheck sạch; container: verify + probe 3 máy đạt, logic dispatch đạt bằng bài thử giả lập; **chưa** chạy worker + QEMU thật qua mạng mới (handoff mục 7) | 2h |
| 2026-10-21 | Quang | Nhánh `feature/realtime` (dở): mạng theo máy (nhiều máy mỗi chip), netns gateway + mạng giả INetSim/dnsmasq bật lúc chạy; thử đọc strace/sar thời gian thực từ image | `sandbox_net.sh` viết lại (`sim-up`/`sim-down`), `lib.sh` khái niệm máy + `SLOTS_PER_CHIP`, `sandbox_worker.sh` theo máy; đã thử trong container: verify/probe đạt, mạng giả trả lời đúng, máy khác vẫn cô lập. Đọc image từ Ubuntu: trễ 26/53 s (giữ nguyên) hoặc 1,3/2,4 s (hạ `dirty_expire`, lệch `sar_disk_*`). Việc còn lại + kết quả: `docs/handoff_2026-10-21_realtime.md` | 3h |
| 2026-10-20 | Quang | `emu/run_vm.sh` thêm `up`/`push`/`restart`/`ssh`/`down`; thiết bị biên tự chạy `detector.py` khi bật | `prepare-edge` mở cổng 22 và 9000, thêm `/root/edge-ctl.sh` + `/etc/rc.local` (tự đặt IP, tự cài Python lần đầu, tự chạy `/root/edge/detector.py`); `up` chạy nền, console ra `emu/run/<ARCH>/console.log`; `push` chép code qua SSH `127.0.0.1:2222` không cần tắt máy; `setup_env.sh` cài thêm `openssh-client`. Đã chạy thử trọn vòng trên ARM và MIPSEL (`0302cfe`) | 0,5h |
| 2026-10-20 | Quang | Ghi phần môi trường thực nghiệm vào `intent.md`, `spec.md`, `plan.md` mới; báo cáo tổng hợp và `REVIEW.md` bỏ C | `docs/200lab/system-design/`: thiết bị biên ARM giả lập chạy Python của OpenWrt (chỉ thư viện chuẩn), MIPSEL/MIPS/x86 là mở rộng; các lệnh `run_vm.sh` dùng ở bước demo; số đo trong máy ảo (thời gian nạp mô hình, RAM đỉnh, số khung từ chối) về máy chủ qua khung chào để Linux và WSL2 làm giống nhau; giới hạn đo trong máy ảo. Phần pipeline (mô hình, `detector.py`/`replay_feeder.py`) thuộc Tâm, môi trường chỉ phải chạy được nó (`aa6579c`, `6e91f7f`, `abe9545`) | 1h |
| 2026-10-20 | Quang | Thiết bị biên giả lập chạy được Python (thay C theo GVHD); chọn máy ảo khi cài | `setup_env.sh` hỏi máy ảo (ARM mặc định; MIPSEL, MIPS, x86 tuỳ chọn), thêm `--archs`, bỏ toolchain C, tải gói Python OpenWrt (ghim SHA-256) vào `emu/pkgs/`; `run_vm.sh`: `prepare`, `prepare-edge`, `qemu`, `tap`; `emu/README.md`, `README.md` mục 6 viết lại. Kiểm môi trường bằng mô hình thử: 20/20 kết quả khớp LightGBM trên ARM và MIPSEL (`581ed78`) | 1h |
| 2026-10-20 | Quang | Đổi vai máy ảo QEMU thành máy biên (gateway) theo đề xuất của Tâm; thêm `emu/run_vm.sh` | `spec.md` thêm mục "Phạm vi triển khai" (máy ảo là máy biên, thiết bị IoT ngoài phạm vi); `run_vm.sh <ARCH> <prepare\|tap\|dump>` (bản sao đĩa, `e2fsck`, lệnh QEMU của CIC, chuyển cổng 9000); mở cổng 9000 trên firewall OpenWrt (iptables ARM 18.06, nft các image còn lại); bỏ kiểm tra "mạng cô lập"; README mục 6 và báo cáo cập nhật. Thử ARM, MIPSEL: laptop gửi/nhận qua `127.0.0.1:9000` (`060f0ff`, `9f11aaf`, `0f41e8c`) | 0,5h |
| 2026-10-20 | Quang | Script cài môi trường giả lập: `emu/setup_env.sh` (Linux/WSL2) và `emu/setup_windows.ps1`; bỏ `run_malta.cmd` | `setup_env.sh`: menu, hỏi trước mỗi lưu ý, xin sudo, cài QEMU + image CIC, Docker tuỳ chọn, sinh `emu/setup_summary.md` + `emu/setup_env.log`; Windows tự cài WSL2 + Ubuntu 24.04; mạng giống CIC (`tap0` + NAT, bắt gói `tshark -i tap0`); `emu/README.md` gọn lại, chi tiết kỹ thuật chuyển sang `docs/research_notes/.../iot_emulation_kiem_chung.md` (`369e6da`, `95ed8cd`, `a891fed`, `d33f31a`, `4127194`) | 1h |
| 2026-10-20 | Quang | Thay `README.md` bằng bản dịch mới; đổi `src/README.md` → `src/WALKTHROUGH.md`; sửa tài liệu cho khớp repo; đổi tên còn sót IOC → IOT | README: mục 4 ghi số liệu cũ (chưa train lại), cây thư mục đúng file trên git; WALKTHROUGH: đủ 10 bước chạy và file output; JOURNAL/WORKLOG/REVIEW đổi tên `Squad_3_IOT`; comment `config.py` bỏ `data/raw`; `ioc_infer` → `iot_infer` | 0,5h |
| 2026-10-20 | Quang | Boot thử 4 image CIC; dựng toolchain soft-float cho MIPS/MIPSEL; thử đường Docker | `emu/README.md` mục 2.5–2.6: boot 7–15 s, `strace`/`sar`/pcap (`filter-dump`) chạy được cả 4 kiến trúc; MIPS/MIPSEL báo `Illegal instruction` với gcc Ubuntu → toolchain OpenWrt 24.10.8 (musl, soft-float) chạy được, softmax khớp từng bit với x86; Docker `--privileged` + `tap0` boot được MIPSEL (`27921c3`, `1bf20fa`) | 0,5h |
| 2026-10-20 | Quang | Đưa image QEMU của CIC vào repo, rà soát 6 Q giả lập theo Windows/WSL2/Docker/Linux | `emu/cic_images/` (4 kiến trúc, Apache-2.0); `emu/README.md`: phiên bản OpenWrt/kernel, lệnh QEMU, quy trình 2 pha của CIC, bảng Q1–Q6 theo môi trường, lý do bỏ Q4, việc còn thiếu cho script. Đã thử biên dịch chéo 4 kiến trúc + qemu-user; chưa boot được image | 1h |
| 2026-10-20 | Quang | Đưa dataset CIC-YNU-IoTMal 2026 và `outputs/` (results, figures) lên repo | `dataset/<arch>/{sar,pcap,strace}.parquet` cho ARM, MIPS, MIPSEL, x86 + `description.xlsx`, lấy từ `LamThuyenNguyen/CIC2026` (master); `outputs/models/` vẫn ignore; cập nhật `.gitignore`, README, CONTRIBUTING (`0c6a279`) | 0,2h |
| 2026-10-20 | Quang | Sửa tiếp `src/` theo REVIEW lần 2 (#2, #4, SHAP, docstring, test) | `split.json` chia theo Hash dùng chung cho cây + LSTM, bảng so sánh có `split_id`/`n_test`; `models.py` gom `build_*` + `select_best_model`; SHAP luôn lấy mô hình cây tốt nhất; `test_preprocess.py` thêm test chia Hash, OK; README cập nhật. Chưa train lại | 1h |
| 2026-10-20 | Quang | Cập nhật `README.md` + `src/README.md` khớp code sau khi sửa theo REVIEW | Mục 3 (bước 1–8) mô tả `fit_transform`/contract, cache `tabular_raw_*`; mục 5 đánh dấu #1–#3 đã sửa; `src/README.md` sửa đường dẫn `dataset/`, `requirements.txt`, thêm `test_preprocess.py` | 0,2h |
| 2026-10-20 | Quang | Sửa kiến trúc trong báo cáo tổng hợp cho khớp đủ các cản trở Tâm nêu | `reports/Báo cáo tổng hợp - Kiến trúc phát hiện mã độc IoT.md`: bảng cản trở → cách xử lý (mục 2), sơ đồ B1 host-assisted/B2 chỉ PCAP + vòng phản hồi, E3/E4 thành phải làm, mục 5a/5b, độ trễ toàn đường, bước 2b; sơ đồ render OK bằng mmdc | 0,5h |
| 2026-10-20 | Quang | Sửa `src/` theo `docs/200lab/code-architecture/REVIEW.md` (#1–#4 + lỗi tên thư mục kiến trúc) | `preprocess.fit_transform/transform` + `feature_contract.json`; đường dẫn, `TREE_MODEL_FILES` vào `config.py`; test `src/test_preprocess.py` OK (chưa commit, chưa chạy lại trên dữ liệu thật) | 1h |

## Tuần 1 (2026-10-12 → 2026-10-18)

| Ngày | Người | Việc đã làm | Kết quả / link | Giờ |
|------|-------|-------------|----------------|-----|
| | | | | |
