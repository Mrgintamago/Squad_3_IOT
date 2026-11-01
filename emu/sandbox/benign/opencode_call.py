#!/usr/bin/env python3
"""Lệnh ngoài cho generate.py --cmd: prompt vào stdin, câu trả lời ra stdout, gọi GPT qua opencode (Responses API).

Đọc OPENCODE_API_KEY / OPENCODE_BASE_URL / OPENCODE_MODEL trong .env ở gốc repo (hoặc biến môi trường).
Tài liệu: https://opencode.ai/docs/go/ (GPT: POST <base>/responses, header Authorization: Bearer <key> và
x-opencode-session: mã phiên ổn định cho mỗi hội thoại; User-Agent riêng của client).
  python benign/generate.py fill --model gpt-5.4-mini --jobs 4 --cmd "python emu/sandbox/benign/opencode_call.py"
Thêm --instructions <file> để gửi kèm hướng dẫn hệ thống (vd system_context.txt) nếu mô hình từ chối prompt.
"""
import argparse
import json
import os
import sys
import time
import urllib.error
import urllib.request
import uuid

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__)))))


def env():
    out = {}
    p = os.path.join(REPO, ".env")
    if os.path.isfile(p):
        for line in open(p, encoding="utf-8"):
            if "=" in line and not line.lstrip().startswith("#"):
                k, v = line.rstrip("\n").split("=", 1)
                out[k.strip()] = v.strip().strip('"')
    for k in ("OPENCODE_API_KEY", "OPENCODE_BASE_URL", "OPENCODE_MODEL"):
        out[k] = os.environ.get(k) or out.get(k, "")
    return out


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("--instructions", help="file hướng dẫn hệ thống gửi kèm")
    ap.add_argument("--retries", type=int, default=3)
    a = ap.parse_args()
    e = env()
    if not (e["OPENCODE_API_KEY"] and e["OPENCODE_BASE_URL"] and e["OPENCODE_MODEL"]):
        sys.exit("Thiếu OPENCODE_API_KEY / OPENCODE_BASE_URL / OPENCODE_MODEL trong .env")
    body = {"model": e["OPENCODE_MODEL"], "input": sys.stdin.read()}
    if a.instructions:
        body["instructions"] = open(a.instructions, encoding="utf-8").read()
    req = urllib.request.Request(e["OPENCODE_BASE_URL"].rstrip("/") + "/responses", data=json.dumps(body).encode(),
                                 headers={"Authorization": "Bearer " + e["OPENCODE_API_KEY"],
                                          "Content-Type": "application/json", "User-Agent": "iot-sandbox-benign/1",
                                          # gói Go bắt buộc: mã phiên ổn định cho mỗi hội thoại (mỗi bài 1 hội thoại)
                                          "x-opencode-session": str(uuid.uuid4())})
    for attempt in range(a.retries):
        try:
            r = json.load(urllib.request.urlopen(req, timeout=300))
            break
        except urllib.error.HTTPError as err:
            msg = err.read()[:300].decode("utf-8", "replace")
            if err.code in (429, 500, 502, 503) and attempt + 1 < a.retries:
                time.sleep(10 * (attempt + 1))
                continue
            sys.exit(f"HTTP {err.code}: {msg}")
    text = r.get("output_text") or "".join(
        c.get("text", "") for o in r.get("output", []) for c in (o.get("content") or []) if c.get("type") == "output_text")
    sys.stdout.write(text)


if __name__ == "__main__":
    main()
