#!/usr/bin/env python3
"""Bộ thu của forwarder có sẵn trong máy IoT (busybox `tail | nc`), chạy trong netns sbx-<máy> trên IP worker.

Trong máy IoT (worker/service/analysis.py, chỉ khi lượt chạy bật forwarder):
    tail -n +1 -F /strace.log | nc <IP worker> 8012 &
    tail -c +1 -F /sar.out    | nc <IP worker> 8013 &
Bộ thu nhận nguyên byte, ghi nối vào <out>/strace.log và <out>/sar.out (bản sao đang lớn dần của 2 file trong máy),
kèm <out>/arrivals.tsv: giờ Ubuntu nhận, cổng, số byte (để đo trễ và đếm đúng lưu lượng của forwarder theo giây).
Không phân tích gì ở đây: cli/realtime.py đọc 2 file này (cắt cửa sổ strace, giải mã sar bằng sadf ghim bản).

  rt_collect.py --host <IP worker> --out <thư mục> [--strace-port 8012] [--sar-port 8013]
Dừng bằng SIGTERM / SIGINT (sandbox tắt khi lấy xong log của mẫu).
"""
import argparse
import asyncio
import os
import signal
import time


async def serve(host, port, path, arrivals):
    out = open(path, "ab")

    async def handle(reader, writer):
        while True:
            data = await reader.read(65536)
            if not data:
                break
            out.write(data)
            out.flush()
            arrivals.write(f"{time.time():.6f}\t{port}\t{len(data)}\n")
            arrivals.flush()
        writer.close()

    return await asyncio.start_server(handle, host, port, reuse_address=True)


async def main_async(a):
    os.makedirs(a.out, exist_ok=True)
    arrivals = open(os.path.join(a.out, "arrivals.tsv"), "a")
    servers = [await serve(a.host, a.strace_port, os.path.join(a.out, "strace.log"), arrivals),
               await serve(a.host, a.sar_port, os.path.join(a.out, "sar.out"), arrivals)]
    stop = asyncio.Event()
    loop = asyncio.get_running_loop()
    for sig in (signal.SIGTERM, signal.SIGINT):
        loop.add_signal_handler(sig, stop.set)
    print(f"rt_collect: nghe {a.host}:{a.strace_port} (strace), {a.host}:{a.sar_port} (sar) → {a.out}", flush=True)
    await stop.wait()
    for s in servers:
        s.close()


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--host", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--strace-port", type=int, default=8012)
    ap.add_argument("--sar-port", type=int, default=8013)
    asyncio.run(main_async(ap.parse_args()))


if __name__ == "__main__":
    main()
