"""
Tra từng hash trong outputs/results/hash_list.csv trên MalwareBazaar (API get_info)
để biết mẫu nào MalwareBazaar còn giữ, kèm link trang mẫu.
CHỈ LẤY THÔNG TIN, KHÔNG TẢI FILE MẪU.

Key: biến môi trường MB_AUTH_KEY (hoặc file .env ở thư mục gốc, dòng MB_AUTH_KEY=...).
Nếu key được cấu hình dạng "network secret" của môi trường cloud thì proxy tự gắn
header, script vẫn chạy được khi không thấy MB_AUTH_KEY.

Cách chạy:
    python src/mb_check_hashes.py --limit 20        # thử 20 hash
    python src/mb_check_hashes.py                   # toàn bộ hash mã độc (bỏ Benign)
    python src/mb_check_hashes.py --include-benign  # tra cả Benign

Cách nhanh (vài phút thay vì ~3 giờ): đối chiếu với bản export toàn bộ của MalwareBazaar.
Bản export chỉ là bảng thông tin mẫu (không chứa file mẫu), cập nhật hằng ngày:
    curl -H "Auth-Key: $MB_AUTH_KEY" -o mb_full.zip https://bazaar.abuse.ch/export/csv/full/
    python src/mb_check_hashes.py --export mb_full.zip
Export không có file_size, last_seen, tags, downloads nên các cột đó để trống.
Đối chiếu thử 2.152 hash đã tra bằng API: khớp 100% (found và signature).

Cache: outputs/results/mb_lookup.jsonl (mỗi dòng 1 hash, ngắt giữa chừng chạy lại được).
Đầu ra: outputs/results/mb_lookup.csv
"""

import argparse
import csv
import io
import json
import os
import sys
import time
import zipfile

import pandas as pd
import requests

SRC_DIR = os.path.dirname(os.path.abspath(__file__))
PROJECT_ROOT = os.path.dirname(SRC_DIR)
RESULTS_DIR = os.path.join(PROJECT_ROOT, "outputs", "results")
HASH_LIST = os.path.join(RESULTS_DIR, "hash_list.csv")
CACHE_PATH = os.path.join(RESULTS_DIR, "mb_lookup.jsonl")
OUT_PATH = os.path.join(RESULTS_DIR, "mb_lookup.csv")

API_URL = "https://mb-api.abuse.ch/api/v1/"
SAMPLE_URL = "https://bazaar.abuse.ch/sample/{}/"


def load_key():
    key = os.environ.get("MB_AUTH_KEY", "").strip()
    if key:
        return key
    env_file = os.path.join(PROJECT_ROOT, ".env")
    if os.path.exists(env_file):
        with open(env_file, encoding="utf-8") as f:
            for line in f:
                name, _, value = line.strip().partition("=")
                if name.strip() == "MB_AUTH_KEY" and value.strip():
                    return value.strip().strip('"').strip("'")
    return ""


def load_cache():
    done = {}
    if os.path.exists(CACHE_PATH):
        with open(CACHE_PATH, encoding="utf-8") as f:
            for line in f:
                line = line.strip()
                if line:
                    rec = json.loads(line)
                    done[rec["hash"]] = rec
    return done


def query(session, sha256, retries=4):
    """Trả về dict gọn cho 1 hash. Lỗi xác thực thì dừng hẳn script."""
    for attempt in range(retries):
        try:
            r = session.post(API_URL, data={"query": "get_info", "hash": sha256}, timeout=30)
        except requests.RequestException as e:
            wait = 2 ** (attempt + 1)
            print(f"  lỗi mạng ({e.__class__.__name__}), thử lại sau {wait}s")
            time.sleep(wait)
            continue

        if r.status_code in (401, 403):
            sys.exit(f"API trả {r.status_code}: key sai hoặc chưa có key. Dừng.")
        if r.status_code == 429 or r.status_code >= 500:
            wait = 2 ** (attempt + 2)
            print(f"  HTTP {r.status_code}, thử lại sau {wait}s")
            time.sleep(wait)
            continue

        body = r.json()
        status = body.get("query_status", "")
        rec = {"hash": sha256, "mb_status": status}
        if status == "ok" and body.get("data"):
            d = body["data"][0]
            intel = d.get("intelligence") or {}
            downloads = intel.get("downloads")  # API trả dạng chuỗi, vd "95"
            rec.update({
                "mb_found": 1,
                "mb_url": SAMPLE_URL.format(sha256),
                "mb_signature": d.get("signature") or "",
                "mb_file_type": d.get("file_type") or "",
                "mb_file_type_mime": d.get("file_type_mime") or "",
                "mb_file_size": d.get("file_size"),
                "mb_first_seen": d.get("first_seen") or "",
                "mb_last_seen": d.get("last_seen") or "",
                "mb_tags": ";".join(d.get("tags") or []),
                "mb_reporter": d.get("reporter") or "",
                "mb_downloads": int(downloads) if str(downloads).isdigit() else None,
            })
        else:
            rec.update({"mb_found": 0, "mb_url": ""})
        return rec

    return {"hash": sha256, "mb_status": "request_failed", "mb_found": 0, "mb_url": ""}


EXPORT_COLS = ["first_seen_utc", "sha256_hash", "md5_hash", "sha1_hash", "reporter", "file_name",
               "file_type_guess", "mime_type", "signature", "clamav", "vtpercent", "imphash",
               "ssdeep", "tlsh"]


def lookup_export(path, wanted):
    """Đối chiếu danh sách hash với file export CSV (hoặc zip chứa nó) của MalwareBazaar."""
    if zipfile.is_zipfile(path):
        zf = zipfile.ZipFile(path)
        f = io.TextIOWrapper(zf.open(zf.namelist()[0]), encoding="utf-8", errors="replace")
    else:
        f = open(path, encoding="utf-8", errors="replace")

    wanted = set(wanted)
    hits = {}
    with f:
        for row in csv.reader((l for l in f if not l.startswith("#")), skipinitialspace=True):
            if len(row) < len(EXPORT_COLS) or row[1].strip() not in wanted:
                continue
            d = {k: ("" if v.strip() == "n/a" else v.strip()) for k, v in zip(EXPORT_COLS, row)}
            hits[d["sha256_hash"]] = d

    records = []
    for h in wanted:
        d = hits.get(h)
        if d is None:
            # dataset có vài tên kịch bản (vd "scenario1") ở cột Hash, không phải SHA256
            is_sha256 = len(h) == 64 and all(c in "0123456789abcdef" for c in h)
            status = "hash_not_found" if is_sha256 else "not_a_hash"
            records.append({"hash": h, "mb_status": status, "mb_found": 0, "mb_url": ""})
            continue
        records.append({
            "hash": h,
            "mb_status": "ok",
            "mb_found": 1,
            "mb_url": SAMPLE_URL.format(h),
            "mb_signature": d["signature"],
            "mb_file_type": d["file_type_guess"],
            "mb_file_type_mime": d["mime_type"],
            "mb_first_seen": d["first_seen_utc"],
            "mb_reporter": d["reporter"],
            "mb_clamav": d["clamav"],
        })
    return records


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--limit", type=int, default=None, help="chỉ tra N hash chưa có trong cache")
    ap.add_argument("--include-benign", action="store_true", help="tra cả hash Benign")
    ap.add_argument("--sleep", type=float, default=0.3, help="giây nghỉ giữa 2 request")
    ap.add_argument("--export", help="file export CSV/zip của MalwareBazaar, dùng thay cho API")
    args = ap.parse_args()

    hashes = pd.read_csv(HASH_LIST)
    if not args.include_benign:
        hashes = hashes[hashes["MalwareFamily"] != "Benign"]

    if args.export:
        print(f"{len(hashes)} hash cần tra, đối chiếu với {args.export}")
        write_output(hashes, pd.DataFrame(lookup_export(args.export, hashes["Hash"])))
        return

    cache = load_cache()
    todo = [h for h in hashes["Hash"] if h not in cache]
    if args.limit is not None:
        todo = todo[:args.limit]
    n_cached = hashes["Hash"].isin(cache.keys()).sum()
    print(f"{len(hashes)} hash cần tra, {n_cached} đã có trong cache, lần này tra {len(todo)}")

    key = load_key()
    session = requests.Session()
    session.headers["User-Agent"] = "squad3-iot-hash-check"
    if key:
        session.headers["Auth-Key"] = key
    else:
        print("Không thấy MB_AUTH_KEY, thử gọi không key (chỉ chạy được nếu proxy tự gắn key).")

    with open(CACHE_PATH, "a", encoding="utf-8") as cache_f:
        for i, h in enumerate(todo, 1):
            rec = query(session, h)
            cache[h] = rec
            cache_f.write(json.dumps(rec, ensure_ascii=False) + "\n")
            cache_f.flush()
            if i % 100 == 0 or i == len(todo):
                found = sum(1 for x in todo[:i] if cache[x].get("mb_found"))
                print(f"  {i}/{len(todo)}  có trên MB: {found}")
            time.sleep(args.sleep)

    # Ghép kết quả với hash_list (chỉ những hash đã tra)
    write_output(hashes, pd.DataFrame([cache[h] for h in hashes["Hash"] if h in cache]))


def write_output(hashes, res):
    if res.empty:
        print("Chưa có kết quả nào.")
        return
    out = hashes.merge(res, left_on="Hash", right_on="hash", how="inner").drop(columns="hash")
    out.to_csv(OUT_PATH, index=False)
    print(f"\nĐã ghi {OUT_PATH} ({len(out)} dòng)")

    print("\nTrạng thái:")
    print(out["mb_status"].value_counts().to_string())
    print("\nCó trên MalwareBazaar theo họ x chip:")
    print(pd.crosstab(out["MalwareFamily"], out["Arch"], values=out["mb_found"],
                      aggfunc="sum", margins=True).fillna(0).astype(int).to_string())


if __name__ == "__main__":
    main()
