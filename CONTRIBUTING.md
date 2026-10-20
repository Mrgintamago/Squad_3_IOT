# Quy trình làm việc chung — Squad_3_IOC

Đọc 1 lần trước khi code hoặc sửa repo. Remote: `https://github.com/Mrgintamago/Squad_3_IOC`

## 1. Setup lần đầu (~10 phút)

```bash
git clone https://github.com/Mrgintamago/Squad_3_IOC.git
cd Squad_3_IOC
python -m venv .venv
# Windows: .venv\Scripts\activate    |  Linux/macOS: source .venv/bin/activate
pip install -r src/requirements.txt
```

Dataset `dataset/<arch>/{pcap,sar,strace}.parquet` (CIC-YNU-IoTMal 2026) và `description.xlsx`
**đã có sẵn trên git**, clone về là dùng được.

Ảnh QEMU **không có trên git** (xem `.gitignore`), xin từ nhóm:

- `emu/*.img`, `emu/*.elf` — ảnh OpenWrt Malta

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
- Ghi chú nghiên cứu: `research_notes/<chủ đề>/`. Báo cáo chính thức: `reports/`.
- Tên file mới: không dấu, `snake_case` (vd `tom_tat_nghien_cuu.md`).
- File > 50 MB (ảnh, model) **không đưa lên git** (dataset hiện có là ngoại lệ, mỗi file < 50 MB). Thêm vào `.gitignore` nếu cần.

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

1. Thêm 1 dòng vào `docs/WORKLOG.md` (làm gì, link PR/commit, mấy giờ).
2. Nếu có quyết định / vấn đề / bài học → thêm entry vào `docs/JOURNAL.md`.
3. Commit 2 file này chung với PR của buổi đó.

## 7. Gặp sự cố

| Tình huống | Cách xử lý |
|------------|-----------|
| Conflict khi `pull --rebase` | Sửa file conflict → `git add <file>` → `git rebase --continue` |
| Lỡ commit lên `main` local | `git branch <nhanh-moi>` → `git reset --hard origin/main` → `git checkout <nhanh-moi>` |
| Lỡ commit file lớn / bí mật | **Không push.** Báo nhóm trước khi xử lý |
| Không chắc | Hỏi trong nhóm trước khi `push --force` hoặc xóa gì |
