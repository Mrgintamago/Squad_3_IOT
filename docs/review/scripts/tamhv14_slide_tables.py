"""
Xuất một số bảng của báo cáo (Chương 2) thành ảnh PNG để đặt lên slide Canva (công cụ chỉnh Canva không tạo được bảng
mới trên trang slide). Nội dung đọc thẳng từ docs/review/chuong2_ban_chot.md theo chú thích bảng, nên chữ và số giống
hệt báo cáo; kiểu bảng theo bảng có sẵn trên slide (hàng đầu nền xanh đậm chữ trắng, các hàng kẻ ngang mảnh).

Tệp này thuộc phần rà soát báo cáo (docs/review), KHÔNG phải một bước của pipeline.

Đầu ra docs/review/tamhv14_slide/tamhv14_bang_<số>.png, ảnh rộng gấp đôi bề rộng đặt trên slide (slide 1920 × 1080).

Chạy (từ gốc repo):  python docs/review/scripts/tamhv14_slide_tables.py   (chụp ảnh bằng Playwright của Node.js)
"""
import html
import json
import os
import re
import subprocess
import tempfile

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
MD = os.path.join(ROOT, "docs", "review", "chuong2_ban_chot.md")
OUT = os.path.join(ROOT, "docs", "review", "tamhv14_slide")

# số bảng: (bề rộng trên slide, cỡ chữ trên slide, độ rộng tương đối từng cột hoặc None)
TABLES = {
    "2.7": (1748, 24, None),
    "2.3": (1748, 26, [1.0, 1.2, 1.6, 1.3, 2.6, 2.2]),
    "2.6": (880, 23, [0.8, 0.8, 1.3, 1.4]),
    "2.10": (1748, 18, [1.3, 1.0, 1.2, 0.8, 1.1, 1.0, 1.0, 1.0]),
    "2.14": (1000, 20, [2.3, 1.0, 1.4, 0.9, 0.8, 1.3]),
    "2.16": (860, 24, [0.6, 1.5, 1.7]),
    "2.17": (1748, 22, [1.7, 1.4, 1.9, 0.8, 0.6, 0.8, 2.6]),
}

CSS = """
body { margin: 0; background: #ffffff; }
table { border-collapse: collapse; width: 100%; font-family: 'Inter', sans-serif; font-size: FSpx;
        line-height: 1.25; color: #1b2433; table-layout: fixed; }
th { background: #0f2342; color: #ffffff; font-weight: 700; text-align: left; padding: 0.42em 0.55em;
     vertical-align: bottom; }
td { padding: PADem 0.55em; border-bottom: 1px solid #d5dbe4; vertical-align: top; }
td:first-child { color: #0f2342; }
tr:nth-child(even) td { background: #f6f8fb; }
"""


def md_tables(md: str) -> dict:
    """{'2.7': (chú thích, [hàng]), ...} đọc theo dòng '*Bảng x: ...*' ngay trước bảng."""
    out = {}
    for m in re.finditer(r"^\*Bảng (\d+\.\d+): (.+?)\*\s*\n\s*\n((?:\|.*\n)+)", md, re.M):
        rows = []
        for ln in m.group(3).strip().split("\n"):
            if re.match(r"^\|[\s:|-]+\|$", ln.strip()):
                continue
            rows.append([c.strip() for c in re.split(r"(?<!\\)\|", ln.strip())[1:-1]])
        out[m.group(1)] = (m.group(2), rows)
    return out


def cell(t: str) -> str:
    t = t.replace("\\|", "|").replace("\\*", "*").replace("`", "")
    t = html.escape(t)
    return re.sub(r"\*\*(.+?)\*\*", r"<b>\1</b>", t)


def page_html(rows, fs, widths):
    ncol = len(rows[0])
    widths = widths or [1.0] * ncol
    cols = "".join(f'<col style="width:{100 * w / sum(widths):.2f}%">' for w in widths)
    head = "".join(f"<th>{cell(c)}</th>" for c in rows[0])
    body = "".join("<tr>" + "".join(f"<td>{cell(c)}</td>" for c in r) + "</tr>" for r in rows[1:])
    return (f"<html><head><meta charset='utf-8'><style>{CSS.replace('FS', str(fs)).replace('PAD', '0.24' if fs <= 18 else '0.38')}</style></head><body>"
            f"<table><colgroup>{cols}</colgroup><thead><tr>{head}</tr></thead><tbody>{body}</tbody></table>"
            f"</body></html>")


JS = """
const { chromium } = require('playwright');
const jobs = JSON.parse(process.argv[2]);
(async () => {
  const b = await chromium.launch();
  for (const j of jobs) {
    const pg = await b.newPage({ viewport: { width: j.w, height: 400 }, deviceScaleFactor: 2 });
    await pg.goto('file://' + j.html);
    const t = pg.locator('table');
    await t.screenshot({ path: j.png });
    const box = await t.boundingBox();
    console.log(JSON.stringify({ png: j.png, h: Math.round(box.height) }));
    await pg.close();
  }
  await b.close();
})();
"""


def main():
    tabs = md_tables(open(MD, encoding="utf-8").read())
    os.makedirs(OUT, exist_ok=True)
    tmp, jobs = tempfile.mkdtemp(), []
    for num, (w, fs, widths) in TABLES.items():
        cap, rows = tabs[num]
        h = os.path.join(tmp, f"{num}.html")
        open(h, "w", encoding="utf-8").write(page_html(rows, fs, widths))
        jobs.append({"w": w, "html": h, "png": os.path.join(OUT, f"tamhv14_bang_{num.replace('.', '_')}.png"),
                     "num": num, "cap": cap})
    js = os.path.join(tmp, "shot.js")
    open(js, "w").write(JS)
    env = dict(os.environ, NODE_PATH=subprocess.run(["npm", "root", "-g"], capture_output=True,
                                                     text=True).stdout.strip())
    res = subprocess.run(["node", js, json.dumps(jobs)], capture_output=True, text=True, env=env, check=True)
    for j, line in zip(jobs, res.stdout.strip().split("\n")):
        print(f"[slide] Bảng {j['num']}: {j['cap']} -> {os.path.relpath(j['png'], ROOT)} "
              f"({j['w']} × {json.loads(line)['h']} trên slide)")


if __name__ == "__main__":
    main()
