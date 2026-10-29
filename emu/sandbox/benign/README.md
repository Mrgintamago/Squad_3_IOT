# benign/ — chương trình lành tính

Sinh, build, chạy chương trình lành tính kiểu CIC (bài báo tr. 8) qua sandbox. Nguồn, prompt, tên mô hình nằm trong
git; ELF, log, kết quả chạy thì không (ở `~/sandbox_var/`).

## Các bước

```bash
bash emu/sandbox/benign/toolchains.sh                      # 1 lần: SDK OpenWrt 4 chip (ghim SHA-256)
python3 emu/sandbox/benign/generate.py prompts --model gpt-4.1-mini --n 20
python3 emu/sandbox/benign/generate.py fill --model gpt-4.1-mini --cmd 'llm -m gpt-4.1-mini'
bash emu/sandbox/benign/build.sh        # mọi thư mục con của src/ (hoặc 1 thư mục: build.sh <thư mục>); thiếu toolchain thì tự tải
sandbox run --benign --silent --only <danh sách sha256> [chip...]   # Phần I: cùng cấu hình với đợt mã độc đem so
sandbox convert <sha256...>             # nhãn Benign + tập model-<mô hình> lấy từ run.json (kind benign, note)
```

`--cmd` là lệnh bất kỳ đọc prompt ở stdin, in câu trả lời ra stdout (gói `llm`, CLI của nhà cung cấp mô hình, script riêng...).
generate.py không gắn với nhà cung cấp nào và không giữ khoá API.
`sandbox run --benign` chỉ chạy file có trong `manifest.tsv` đúng sha256 (nguồn nằm trong git) nên không cần
`SAMPLE_RUN_APPROVED`; vẫn qua kiểm cô lập như mọi lượt. `run.json` ghi `kind: benign`, `note: benign <mô hình>/<tên>`
→ biết hash nào là chương trình nào kể cả khi `manifest.tsv` mất.

Lịch sử: gỡ 27/10 (Phần I chỉ mẫu thật), dựng lại 29/10 để chạy lành tính dưới cấu hình Phần I theo yêu cầu của Tâm
(báo nhầm E9). Lượt 24–26/10 (QEMU 8.2, 4 máy / chip, có realtime) chỉ còn features ở
`outputs/results/sandbox/20261027/benign/`. Build lại 29/10 ra **đúng sha256 cũ 257/257** → ghép cặp theo hash được
(`emu/sandbox/experiments/benign_part1_20261029/`, dữ liệu xuất ở `outputs/results/sandbox/20261029/`).

## Lưu gì

`src/<mô hình>/`: `<id>.prompt.txt` (prompt đã điền tác vụ + seed), `<id>.raw.txt` (câu trả lời nguyên văn), `<id>.c`,
`meta.json` (tên mô hình, lệnh đã gọi, sha256 prompt / nguồn, `same_as_paper`, `prompt_is_verbatim`).

- **Prompt**: `prompt.md` là bản **dựng lại** từ mô tả của bài báo, chưa có nguyên văn. Có nguyên văn thì
  `generate.py prompts --prompt-file <file>`; meta.json ghi `prompt_is_verbatim: true`.
- **Mô hình**: bài báo dùng GPT-4.1-mini. Mô hình khác → `--model` ghi đúng tên, `generate.py list` đánh dấu
  "KHÁC bài báo".
- `src/llm-handwritten/`: 4 chương trình viết tay bằng LLM ngoài generate.py, theo đúng yêu cầu của prompt, không
  qua GPT-4.1-mini. **Khác bài báo**, chỉ để chạy thử luồng build → sandbox → convert. build.sh ghi cột `model`
  (= tên thư mục nguồn) vào manifest.tsv; convert để mọi mô hình khác `gpt-4.1-mini` ở tập riêng
  `features/_model-<mô hình>/<chip>/`, không trộn vào `features/<chip>/`.

## Tĩnh hay động

Đã kiểm file lành tính trong dataset: **động**, musl, NEEDED `libgcc_s.so.1` + `libc.so` (mặc định của gcc OpenWrt).
12 syscall đầu giống nhau ở mọi mẫu (bộ nạp musl):

- ARM: `execve set_tls set_tid_address open open fcntl64 fstat64 read mmap2 mmap2 close mprotect`
- mips / mipsel / x86: `execve set_thread_area set_tid_address brk brk mmap2 open open fcntl64 statx read mmap2`

Nên build.sh build động (`-O2 -Wall`, không `-static`). Image: ARM OpenWrt 18.06.1 armvirt/32; mips / mipsel snapshot
malta be/le; x86 snapshot x86/generic. toolchains.sh lấy SDK khớp từng image.

Worker CIC nhận chip bằng lệnh `file` → mẫu phải là ELF, script shell bị bỏ.
