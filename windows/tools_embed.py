# Erzeugt build/ui_html.h aus ui/index.html (Favicon wird eingebettet)
import base64, io, sys
from pathlib import Path
root = Path(__file__).parent
html = (root / "ui" / "index.html").read_text(encoding="utf-8")
try:
    from PIL import Image
    im = Image.open(root / "src" / "icon.ico").convert("RGBA").resize((32, 32))
    b = io.BytesIO(); im.save(b, "PNG"); fav = base64.b64encode(b.getvalue()).decode()
except Exception:
    fav = ""
html = html.replace("__FAVICON__", fav)
assert ")PXUI\"" not in html
out = root / "build" / "ui_html.h"
out.parent.mkdir(exist_ok=True)
# in Stuecke < 16 KB teilen (Kompilergrenzen fuer Literale)
parts = [html[i:i + 12000] for i in range(0, len(html), 12000)]
with open(out, "w", encoding="utf-8") as f:
    f.write("#pragma once\n// automatisch erzeugt aus ui/index.html\nstatic const char* const kUiHtmlParts[] = {\n")
    for p in parts:
        f.write('R"PXUI(' + p + ')PXUI",\n')
    f.write("};\n#include <string>\nstatic const std::string kUiHtml = [] { std::string s; for (auto p : kUiHtmlParts) s += p; return s; }();\n")
print(out, len(html), "Bytes")
