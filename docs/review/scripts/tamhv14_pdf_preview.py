"""
Xuất PDF xem trước của báo cáo sau khi CẬP NHẬT mục lục và các danh mục bảng / sơ đồ / hình (trường TOC của Word).
Bản docx không bị sửa: Word tự cập nhật các trường này khi mở tệp (cờ updateFields do tamhv14_docx_build.py đặt); script
này chỉ để bản PDF xem trước có mục lục, danh mục và số trang đúng.

Thuộc phần rà soát báo cáo (docs/review), không phải pipeline.

Chạy (từ gốc repo, cần LibreOffice):
    python docs/review/scripts/tamhv14_pdf_preview.py <báo cáo.docx> <bản xem trước.pdf>
"""
import os
import subprocess
import sys
import tempfile
import time

import uno
from com.sun.star.beans import PropertyValue

SKILL_OFFICE = os.environ.get("TAMHV14_SOFFICE_HELPER", "")


def _prop(name, value):
    p = PropertyValue()
    p.Name, p.Value = name, value
    return p


def _env():
    if SKILL_OFFICE:
        sys.path.insert(0, SKILL_OFFICE)
        from soffice import get_soffice_env  # noqa: E402
        return get_soffice_env()
    env = os.environ.copy()
    env["SAL_USE_VCLPLUGIN"] = "svp"
    return env


def main(src, dst):
    profile = tempfile.mkdtemp()
    pipe = f"tamhv14_{os.getpid()}"
    proc = subprocess.Popen(["soffice", "--headless", "--norestore", "--nologo",
                             f"-env:UserInstallation=file://{profile}",
                             f"--accept=pipe,name={pipe};urp;StarOffice.ComponentContext"],
                            env=_env(), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        local = uno.getComponentContext()
        resolver = local.ServiceManager.createInstanceWithContext("com.sun.star.bridge.UnoUrlResolver", local)
        for _ in range(60):
            try:
                ctx = resolver.resolve(f"uno:pipe,name={pipe};urp;StarOffice.ComponentContext")
                break
            except Exception:
                time.sleep(1)
        else:
            raise SystemExit("không kết nối được LibreOffice")
        desktop = ctx.ServiceManager.createInstanceWithContext("com.sun.star.frame.Desktop", ctx)
        doc = desktop.loadComponentFromURL(uno.systemPathToFileUrl(os.path.abspath(src)), "_blank", 0,
                                           (_prop("Hidden", True),))
        idx = doc.getDocumentIndexes()
        for _ in range(2):                         # lần 2: số trang ổn định sau khi mục lục đổi độ dài
            for i in range(idx.getCount()):
                idx.getByIndex(i).update()
        n = idx.getCount()
        doc.storeToURL(uno.systemPathToFileUrl(os.path.abspath(dst)), (_prop("FilterName", "writer_pdf_Export"),))
        doc.close(True)
        print(f"[pdf] {dst}: cập nhật {n} mục lục / danh mục")
    finally:
        proc.terminate()


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
