#!/usr/bin/env python3
"""Sinh nguồn C lành tính theo bài báo CIC (tr. 8) và lưu đủ để tái lập: prompt, câu trả lời gốc, tên mô hình.

Không gắn với nhà cung cấp nào: mô hình được gọi qua một LỆNH ngoài (`--cmd`) nhận prompt ở stdin, in câu trả lời ra
stdout. Bài báo dùng GPT-4.1-mini; dùng mô hình khác thì `--model` ghi đúng tên đó (meta.json, manifest) để biết đây
là khác biệt so với bài báo.

  generate.py prompts --model gpt-4.1-mini --n 20          # chỉ dựng prompt: src/<model>/<id>.prompt.txt
  generate.py fill    --model gpt-4.1-mini --cmd '<lệnh>'  # gọi lệnh cho mọi prompt chưa có .c
  generate.py add     --model llm-handwritten a.c b.c      # nhập nguồn viết tay / sinh ở nơi khác (không có prompt)
  generate.py list                                         # đếm theo mô hình

Ví dụ lệnh: `llm -m gpt-4.1-mini` (gói llm), CLI khác ... — lệnh nào cũng được, miễn đọc stdin in stdout.
Đầu ra:  benign/src/<model>/<id>.c, <id>.prompt.txt, <id>.raw.txt (câu trả lời nguyên văn), meta.json.
Build:   bash benign/build.sh benign/src/<model>     (ra ELF động cho 4 chip + manifest.tsv)
"""
import argparse
import datetime
import hashlib
import json
import os
import re
import subprocess
from concurrent.futures import ThreadPoolExecutor
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "src")
PROMPT_MD = os.path.join(HERE, "prompt.md")


def slug(model):
    return re.sub(r"[^A-Za-z0-9._-]+", "-", model).strip("-") or "model"


def load_prompt_md(path=PROMPT_MD):
    """(mẫu prompt, danh sách tác vụ) đọc từ prompt.md: khối ```text đầu tiên + danh sách gạch đầu dòng mục Tác vụ."""
    s = open(path, encoding="utf-8").read()
    m = re.search(r"```text\n(.*?)```", s, re.S)
    if not m:
        raise SystemExit(f"{path}: không thấy khối ```text chứa prompt")
    tasks = []
    if "## Tác vụ" in s:
        tasks = [x[2:].strip() for x in s.split("## Tác vụ", 1)[1].splitlines() if x.startswith("- ")]
    return m.group(1).strip() + "\n", tasks or ["a generic benign IoT device task"]


def model_dir(model):
    d = os.path.join(SRC, slug(model))
    os.makedirs(d, exist_ok=True)
    return d


def meta_path(model):
    return os.path.join(model_dir(model), "meta.json")


def load_meta(model):
    p = meta_path(model)
    if os.path.isfile(p):
        return json.load(open(p, encoding="utf-8"))
    return {"model": model, "same_as_paper": model.lower() == "gpt-4.1-mini", "programs": {}}


def save_meta(model, meta):
    with open(meta_path(model), "w", encoding="utf-8") as f:
        json.dump(meta, f, ensure_ascii=False, indent=1, sort_keys=True)
        f.write("\n")


def sha(b):
    return hashlib.sha256(b if isinstance(b, bytes) else b.encode()).hexdigest()


def now():
    return datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def extract_c(text):
    """Lấy mã C từ câu trả lời: khối ``` đầu tiên có main(), không có khối thì cả câu trả lời nếu trông như C."""
    for m in re.finditer(r"```[A-Za-z+]*\n(.*?)```", text, re.S):
        if "main" in m.group(1):
            return m.group(1).strip() + "\n"
    if "#include" in text and "main" in text:
        return text.strip() + "\n"
    return None


def cmd_prompts(a):
    tpl, tasks = load_prompt_md(a.prompt_file or PROMPT_MD)
    meta = load_meta(a.model)
    meta["prompt_source"] = os.path.relpath(a.prompt_file or PROMPT_MD, HERE)
    meta["prompt_template_sha256"] = sha(tpl)
    meta["prompt_is_verbatim"] = bool(a.prompt_file)     # mặc định: prompt dựng lại, KHÔNG phải nguyên văn bài báo
    d = model_dir(a.model)
    made = 0
    for k in range(a.start, a.start + a.n):
        pid = f"{slug(a.model)}_{k:04d}"
        p = os.path.join(d, pid + ".prompt.txt")
        if os.path.exists(p):
            continue
        seed = sha(f"{a.model}:{k}")[:12]
        text = tpl.replace("{task}", tasks[k % len(tasks)]).replace("{seed}", seed)
        open(p, "w", encoding="utf-8").write(text)
        meta["programs"].setdefault(pid, {})["prompt_sha256"] = sha(text)
        made += 1
    save_meta(a.model, meta)
    print(f"{made} prompt mới → {d}")


def cmd_fill(a):
    meta = load_meta(a.model)
    meta["cmd"] = a.cmd
    d = model_dir(a.model)
    todo = sorted(f[:-len(".prompt.txt")] for f in os.listdir(d)
                  if f.endswith(".prompt.txt") and not os.path.exists(os.path.join(d, f[:-11] + ".c")))
    if a.limit:
        todo = todo[:a.limit]
    ok = bad = 0

    def ask(pid):
        prompt = open(os.path.join(d, pid + ".prompt.txt"), encoding="utf-8").read()
        try:
            return pid, subprocess.run(a.cmd, shell=True, input=prompt, capture_output=True, text=True,
                                       encoding="utf-8", timeout=a.timeout)
        except subprocess.TimeoutExpired:
            return pid, None

    # --jobs N: N lệnh cùng lúc (mô hình qua mạng chủ yếu là chờ); ghi file / meta ở luồng chính
    with ThreadPoolExecutor(max(1, a.jobs)) as ex:
        for pid, r in ex.map(ask, todo):
            if r is None:
                print(f"{pid}: quá {a.timeout} s"); bad += 1
                continue
            open(os.path.join(d, pid + ".raw.txt"), "w", encoding="utf-8").write(r.stdout)
            code = extract_c(r.stdout) if r.returncode == 0 else None
            info = meta["programs"].setdefault(pid, {})
            info.update(generated=now(), returncode=r.returncode)
            if code is None:
                info["status"] = "no_code"
                print(f"{pid}: không lấy được mã C (mã thoát {r.returncode}) — xem {pid}.raw.txt"); bad += 1
                continue
            open(os.path.join(d, pid + ".c"), "w", encoding="utf-8").write(code)
            info.update(status="ok", src_sha256=sha(code))
            ok += 1
            save_meta(a.model, meta)
    save_meta(a.model, meta)
    print(f"{ok} chương trình mới, {bad} lỗi → {d}")


def cmd_add(a):
    meta = load_meta(a.model)
    meta.setdefault("note", a.note or "")
    d = model_dir(a.model)
    for f in a.files:
        code = open(f, encoding="utf-8").read()
        base = os.path.splitext(os.path.basename(f))[0]
        pid = base if base.startswith(slug(a.model) + "_") else f"{slug(a.model)}_{base}"
        dst = os.path.join(d, pid + ".c")
        if os.path.abspath(f) != os.path.abspath(dst):
            open(dst, "w", encoding="utf-8").write(code)
        meta["programs"].setdefault(pid, {}).update(status="ok", src_sha256=sha(code), added=now(), prompt_sha256=None)
        print(f"{pid}.c")
    save_meta(a.model, meta)


def cmd_list(_a):
    if not os.path.isdir(SRC):
        print("chưa có nguồn")
        return
    for m in sorted(os.listdir(SRC)):
        p = os.path.join(SRC, m, "meta.json")
        if not os.path.isfile(p):
            continue
        meta = json.load(open(p, encoding="utf-8"))
        n = sum(1 for v in meta["programs"].values() if v.get("status") == "ok")
        print(f"{meta['model']:<24} {n:>5} nguồn  {'(như bài báo)' if meta.get('same_as_paper') else '(KHÁC bài báo)'}")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    sp = ap.add_subparsers(dest="cmd_name", required=True)
    p = sp.add_parser("prompts", help="dựng prompt")
    p.add_argument("--model", default="gpt-4.1-mini")
    p.add_argument("--n", type=int, default=10)
    p.add_argument("--start", type=int, default=0)
    p.add_argument("--prompt-file", help="file chứa prompt (vd nguyên văn bài báo) thay cho prompt.md")
    p.set_defaults(fn=cmd_prompts)
    p = sp.add_parser("fill", help="gọi mô hình qua lệnh ngoài")
    p.add_argument("--model", default="gpt-4.1-mini")
    p.add_argument("--cmd", required=True, help="lệnh shell: prompt vào stdin, câu trả lời ra stdout")
    p.add_argument("--limit", type=int, default=0)
    p.add_argument("--timeout", type=int, default=300)
    p.add_argument("--jobs", type=int, default=1, help="số lệnh chạy cùng lúc")
    p.set_defaults(fn=cmd_fill)
    p = sp.add_parser("add", help="nhập nguồn có sẵn")
    p.add_argument("--model", required=True, help="ai/cái gì viết (vd llm-handwritten)")
    p.add_argument("--note", default="")
    p.add_argument("files", nargs="+")
    p.set_defaults(fn=cmd_add)
    sp.add_parser("list", help="đếm theo mô hình").set_defaults(fn=cmd_list)
    a = ap.parse_args(argv)
    a.fn(a)


if __name__ == "__main__":
    sys.exit(main())
