# Quy trình làm việc chung — Squad_3_IOT

Đọc 1 lần trước khi code hoặc sửa repo. Remote: `https://github.com/Mrgintamago/Squad_3_IOT`

## 1. Setup lần đầu (~10 phút)

```bash
git clone https://github.com/Mrgintamago/Squad_3_IOT.git
cd Squad_3_IOT
python -m venv .venv
# Windows: .venv\Scripts\activate    |  Linux/macOS: source .venv/bin/activate
pip install -r src/requirements.txt   # Python 3.10–3.13
```

Có sẵn trên git, clone về là dùng được:

- `dataset/<arch>/{pcap,sar,strace}.parquet` + `description.xlsx`: dataset CIC-YNU-IoTMal 2026
- `emu/cic_images/<ARCH>/image.zip`: image máy ảo QEMU đúng của CIC (ARM, MIPS, MIPSEL, x86). Cách chạy: `emu/README.md`

Không có trên git (xem `.gitignore`), tự sinh khi chạy:

- `outputs/models/`: model `.joblib`/`.keras`, sinh khi chạy `src/`
- `emu/edge_openwrt/vm/`, `emu/edge_openwrt/pkgs/`, `emu/edge_openwrt/run/`: sinh khi chạy `bash emu/edge_openwrt/setup_env.sh`

## 2. Mỗi lần bắt đầu làm việc

```bash
git checkout main
git pull
git checkout -b <loai>/<ten-ngan>      # vd: feat/lstm-tuning, docs/report-ch3
```

Tiền tố nhánh:

| Tiền tố | Dùng khi |
|---------|----------|
| `feat/` | thêm code / tính năng |
| `fix/` | sửa lỗi |
| `docs/` | báo cáo, research_notes, README |
| `exp/` | thí nghiệm, có thể bỏ |

**Không commit thẳng lên `main`.**

## 3. Trong khi làm

- Code Python đặt trong `src/`. Hằng số, đường dẫn để trong `src/config.py`, không hard-code.
- Thêm thư viện mới → thêm vào `src/requirements.txt` trong cùng commit.
- Kết quả sinh ra ghi vào `outputs/`. `outputs/results/` và `outputs/figures/` có trên git; `outputs/models/` bị ignore, không commit.
- Ghi chú nghiên cứu: `docs/research_notes/<chủ đề>/`. Báo cáo chính thức: `reports/`. Giả lập thiết bị: `emu/`.
- Tên file mới: không dấu, `snake_case` (vd `tom_tat_nghien_cuu.md`).

## 4. Commit

```bash
git status                 # kiểm tra file nào bị đổi
git add <file cụ thể>      # tránh `git add .` khi chưa xem status
git commit -m "<loai>: <mô tả ngắn>"
```

Ví dụ message:

```
feat: thêm train LightGBM cho MIPS
fix: sửa lỗi đọc parquet thiếu cột strace
docs: cập nhật chương 3 báo cáo kiến trúc
```

Commit nhỏ, mỗi commit 1 ý. Chạy lại script liên quan trước khi commit để chắc nó không vỡ.

## 5. Đẩy lên và mở Pull Request

```bash
git pull --rebase origin main    # lấy thay đổi mới của nhóm trước
git push -u origin <ten-nhanh>
```

Rồi lên GitHub → **Compare & pull request** → base `main`. Trong mô tả PR ghi:

1. Đã làm gì
2. Cách kiểm tra (lệnh nào chạy, kết quả ra sao)
3. Có ảnh hưởng file nào của người khác không

Cần **1 người review** approve rồi mới merge. Merge xong xóa nhánh.

## 6. Cuối buổi làm

1. Thêm 1 dòng vào `docs/worklog/<tên>.md` (file của mình, việc đã làm + link PR/commit + giờ).
2. Có vấn đề / bài học → entry trong `docs/journal/<tên>.md`.
3. Quyết định ảnh hưởng cả nhóm → thêm 1 dòng `docs/DECISIONS.md` (qua PR, 1 người review).
4. Cuối tuần: người tổng hợp (luân phiên) viết mục tuần trong `docs/WORKLOG.md`.
5. Chỉ sửa file worklog/journal của **chính mình** → không bị merge conflict.

## 7. Gặp sự cố

| Tình huống | Cách xử lý |
|------------|-----------|
| Conflict khi `pull --rebase` | Sửa file conflict → `git add <file>` → `git rebase --continue` |
| Lỡ commit lên `main` local | `git branch <nhanh-moi>` → `git reset --hard origin/main` → `git checkout <nhanh-moi>` |
| Lỡ commit file lớn / bí mật | **Không push.** Báo nhóm trước khi xử lý |
| Không chắc | Hỏi trong nhóm trước khi `push --force` hoặc xóa gì |
