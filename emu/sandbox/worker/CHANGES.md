# worker/ — code worker của CIC

Chép nguyên từ [UNBCIC/CIC-YNU-IoTMal-Sandbox](https://github.com/UNBCIC/CIC-YNU-IoTMal-Sandbox), commit `0ce8796`,
thư mục `sandbox-worker/` (Apache-2.0, xem `LICENSE`). Không chép `Dockerfile` (thay bằng
`../setup/sandbox_env.sh`) và `*/image.zip` (dùng `emu/cic_images/`, cùng SHA-256).

## Các chỗ đã sửa so với CIC

Chưa sửa dòng nào. Mọi chỗ sửa về sau phải ghi vào bảng này (file, dòng, lý do, ảnh hưởng tới số đo hay không).

| File | Sửa gì | Lý do | Ảnh hưởng số đo? |
|---|---|---|---|

## Chạy khác CIC ở đâu (không sửa code)

| Bên CIC | Ở đây | Ghi chú |
|---|---|---|
| Mỗi worker 1 container `privileged` | Mỗi chip 1 network namespace `sbx-<chip>` (tạo bởi `sandbox_env.sh net-up`) | Trong namespace có `eth0`, `tap0`, `br0` giống hệt trạng thái sau `run.sh` |
| `run.sh` tạo `tap0`, `br0` | `sandbox_env.sh net-up` làm sẵn, không chạy `run.sh` | `run.sh` giữ lại để đối chiếu |
| Gateway `.1` là bridge Docker, ra Internet qua NAT | Gateway `.1` là đầu `veth` phía Ubuntu, **không** chuyển tiếp đi đâu | Giống `ALLOW_VM_INTERNET=false`; thêm chặn ở phía Ubuntu |
| File khoá `/tmp/sandbox_worker.lock` riêng từng container | 4 worker chạy chung 1 Ubuntu nên phải tách `/tmp` (mount namespace riêng) khi chạy | Việc của bước chạy worker (`cli/`), chưa làm |
| `ANALYSIS_DURATION=30` | Đặt trong `.env` của từng worker | Phải hiệu chỉnh (~120 s sar), xem `../README.md` mục 4 |
