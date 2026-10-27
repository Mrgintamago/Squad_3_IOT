#!/usr/bin/env bash
# Dịch ngược TĨNH bộ mẫu đại diện bằng REA 6.4.0 + Ghidra 12.1.4 (Ubuntu, không mạng). KHÔNG chạy mẫu: chép bản sao
# quyền 400 vào thư mục tạm, upx -d (chỉ giải nén dữ liệu), REA lấy chuỗi + tên hàm (JSON có evidence), xoá thư mục
# tạm ngay sau mỗi mẫu. Kho mẫu gốc chỉ đọc; mã băm trước / sau ghi ở out/_sha_{truoc,sau}.txt.
#   tmux new -d -s sbxre 'bash run_re.sh re_set.txt'
set -u
export PATH=~/opt/rea/bin:~/opt/node/bin:$PATH GHIDRA_INSTALL_DIR=~/opt/ghidra_12.1.4_PUBLIC
SET=$1; OUT=~/rea_work/out; P=${RE_PAR:-3}
mkdir -p "$OUT"
src() { echo ~/sandbox_var/samples/$3/$1/$4; }
while read -r c f d h; do sha256sum "$(src $c $f $d $h)"; done < "$SET" > "$OUT/_sha_truoc.txt"

one() {
  c=$1 f=$2 d=$3 h=$4; o=$OUT/${c}_${f}_${h:0:8}; [ -s "$o/str.json" ] && return
  W=$(mktemp -d ~/rea_work/tmp_XXXX); trap 'rm -rf "$W"' RETURN
  mkdir -p "$o"; cp ~/sandbox_var/samples/$d/$c/$h "$W/p"; chmod 400 "$W/p"; t="$W/p"; up=khong_nen
  if grep -qa 'UPX!' "$W/p"; then
    if upx -q -d -o "$W/u" "$W/p" >/dev/null 2>&1; then chmod 400 "$W/u"; t="$W/u"; up=upx_go_duoc; else up=upx_loi; fi
  elif file -b "$W/p" | grep -q 'no section header'; then up=nen_la
  fi
  { echo "chip=$c ho=$f kho=$d sha256=$h nen=$up"; file -b "$t"; stat -c 'size=%s' "$t"; } > "$o/meta.txt"
  rea search "$t" --mode regex --pattern='.' --format json > "$o/str.json" 2> "$o/str.err"
  rea search "$t" --kind procedures --mode regex --pattern='.' --format json > "$o/proc.json" 2> "$o/proc.err"
  echo "$(date +%T) xong $c $f ${h:0:8} $up"
}
export -f one src; export OUT
xargs -P "$P" -L 1 bash -c 'one "$@"' _ < "$SET"
while read -r c f d h; do sha256sum "$(src $c $f $d $h)"; done < "$SET" > "$OUT/_sha_sau.txt"
cmp -s "$OUT/_sha_truoc.txt" "$OUT/_sha_sau.txt" && echo "Mẫu gốc không đổi" || echo "CẢNH BÁO: mã băm mẫu gốc khác"
ls -d ~/rea_work/tmp_* 2>/dev/null && echo "CẢNH BÁO: còn thư mục tạm" || echo "Không còn bản sao mẫu"
echo "=== XONG $(date '+%F %T')"
