# Prompt sinh chương trình lành tính

Bài báo CIC (Information Systems 140 (2026) 102722, tr. 8): GPT-4.1-mini sinh chương trình C thuần chạy trên
OpenWrt, biên dịch bằng toolchain OpenWrt của từng chip, hơn 3.000 chương trình mỗi chip. Prompt bắt chương trình gửi
lưu lượng tới IP nội bộ (172.50.0.1, 172.50.0.2, 192.168.1.1) và tên miền ngoài (www.google.com, www.bing.com,
example.com), có hoạt động đĩa, chỉ dùng gói có sẵn trong firmware. Mục đích: lành tính cũng tốn tài nguyên và có
mạng, để mô hình không phân biệt chỉ bằng độ lớn lưu lượng hay CPU.

**Lưu ý:** repo chưa có nguyên văn prompt của bài báo (`theory_background.md` Q1 chỉ tóm tắt). Prompt dưới đây
**dựng lại theo mô tả đó**, không phải nguyên văn. Có PDF thì chép nguyên văn vào mục "Nguyên văn" và cho
`generate.py --prompt-file` dùng bản đó; ghi rõ trong `src/<mô hình>/meta.json` đã dùng prompt nào.

## Nguyên văn (chưa có)

_(dán prompt nguyên văn của bài báo vào đây nếu có)_

## Prompt dựng lại (generate.py dùng mặc định)

Phần `{task}` và `{seed}` do `generate.py` điền để mỗi chương trình một kiểu tác vụ IoT khác nhau.

```text
Write one complete, self-contained C program for an embedded Linux device running OpenWrt (musl libc).

Requirements:
- Plain C (C99), only the C standard library and POSIX headers available on OpenWrt (sys/socket.h, netdb.h,
  arpa/inet.h, fcntl.h, unistd.h, time.h, ...). No external libraries, no shell commands, no system()/popen().
- It must behave like a benign IoT device task: {task}
- Network activity: send traffic to these internal addresses: 172.50.0.1, 172.50.0.2, 192.168.1.1 (e.g. UDP
  telemetry, a TCP connection attempt, a simple HTTP request) and resolve and contact these external hosts:
  www.google.com, www.bing.com, example.com (DNS lookup then an HTTP GET on port 80).
  Handle failures quietly (no network may be available): use short timeouts, never block forever.
- Disk activity: create, append to and read back files under /tmp (logs, readings, a small state file),
  and occasionally rotate or delete them.
- Some CPU work typical of the task (parsing, checksums, simple statistics).
- Run for about 120 seconds in total, with sleeps between iterations, then exit with status 0.
- Never harm the system: no deleting files outside /tmp, no fork bombs, no privilege changes, no scanning.
- Output only the C source code, no explanation. Variation seed: {seed}
```

## Tác vụ IoT (`{task}`, generate.py chọn lần lượt theo số thứ tự chương trình)

- read simulated sensors (temperature, humidity) and send telemetry
- write a device log and periodically sync it to a server
- check for a firmware update by downloading only a manifest (never overwrite anything)
- buffer MQTT-like messages and send them in batches
- act as a CoAP-like gateway polling the status of child devices
- measure network latency periodically with HTTP requests and record statistics
- rotate log files by size and age
- compute checksums of sensor data before sending it
- send heartbeats to a controller and track missed replies
- synchronize a configuration file (read, modify, write back) with a server
