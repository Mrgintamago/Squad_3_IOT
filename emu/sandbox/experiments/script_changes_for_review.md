# Sửa script vĩnh viễn — chờ duyệt (sau kết quả cuối của QEMU 6.2 / responder / số máy)

Sửa script khi có kết quả cuối, không sửa dần. Danh sách gom từ các thí nghiệm 27/10.
**Duyệt 27/10 16:00:** các mục ok, TRỪ 7 (gom công cụ) và 8 (bộ 300) — chưa đưa vào script, bộ 300 chưa đủ
chắc là lặp lại được → viết bản đánh giá bộ 300 để duyệt lại (`set300_20261027/README.md`).
Cột "phụ thuộc" = kết quả còn chờ.

| # | Sửa | Chỗ | Lý do | Phụ thuộc |
|---|---|---|---|---|
| 1 | Tên tập convert ghi bản QEMU và responder, vd `silent+resp+q62+hw8x3` | `convert/runs.py` `subset()` (đọc `provenance.qemu`, `fake_net.responder`) | Hiện A1 (QEMU 6.2) và R1 (8.2) chung tập `silent+hw8x2`; K và A chung tập → bảng gộp trộn điều kiện | Không — nên làm sớm |
| 2 | ~~`fake_net` trong `run.json` ghi thông số responder~~ — **đã có** (`fake_net.redirect.responder`, kiểm 27/10); thêm 27/10: `provenance.code_sync` + `code_sha256` (đã sửa, đồng bộ sau K″) | `cli/sandbox.py`, `lab.ps1` / `lab.sh` SyncCode | Truy được thông số + bản code từng lượt | Không |
| 3 | Mặc định mạng = im lặng (+ responder nếu giữ), INetSim thành lựa chọn đối chiếu | `lab.ps1` Bước 4/5 (dòng ~1219: đang "INetSim (chuẩn hiện tại)"), `lab.sh` tương ứng, `dashboard/app.py` `body.get("net", "inetsim")`, `index.html` | Grilling 27/10 bỏ INetSim (lệch strace) | Responder giữ hay bỏ (K′) |
| 4 | ✅ (27/10 18:00: `setup/jammy_qemu.sh`, mục kiểm "QEMU / tshark như CIC") Đưa QEMU / tshark của Ubuntu 22.04 vào cài đặt: chuyển `qemu62_20261027/dung_jammy.sh` (đã viết, ghim phiên bản 396 gói Debian của /opt/jammy qua snapshot.ubuntu.com + kiểm sha256) vào `setup/`, `sandbox_env.sh install` gọi; `sandbox check` kiểm bản 6.2 / 3.6 | `setup/`, `sandbox check` | Hiện chỉ có trên máy ảo này | Không (A/B đã chốt giữ 6.2) |
| 5 | `responder.conf` vào repo làm mặc định (`setup/` chép sang `$SBX_VAR`), responder trong `sandbox_net.sh` bỏ nhãn thử nghiệm | `net/sandbox_net.sh`, `setup/` | Đang opt-in, conf chỉ nằm ở `$SBX_VAR` | Tỉ lệ cuối (K′ và lặp sau) |
| 6 | `SLOTS_<CHIP>` / `RUN_GAP_<CHIP>` mặc định theo kết quả số máy | `sandbox.conf` mặc định trong `setup/` | MIPS cần ít máy mới đủ syscall | Lượt số máy trên bộ 300 |
| 7 | ⏸ (hoãn) Gộp công cụ so dataset (`export_runs.py`, `compare.py`, `dist.py`, `direction.py`, `analyze.sh`) vào `convert/` hoặc `tools/` | `experiments/dataset_compare_20261026`, `responder_20261027` | Dùng lại mỗi lượt, đang nằm trong thư mục thí nghiệm | Không |
| 8 | ⏸ (hoãn, có bản đánh giá để duyệt) `hashes300.txt` (bộ 300 phân tầng) làm bộ cố định Phần I | `experiments/set300_20261027/` | Mẫu đại diện, so phân phối (luật local) | Không |
| 9 | Commit toàn bộ (code responder, convert nhiều hash, code_sync, .gitattributes, thí nghiệm 27/10) để bản code của từng lượt truy được bằng git | cả repo | Đang chưa commit: K / K′ chạy trên cây code chưa commit; từ nay `refs/sync/*` giữ được nhưng chỉ ở laptop | tự quyết lúc commit |
