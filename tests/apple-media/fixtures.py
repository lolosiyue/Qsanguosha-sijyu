"""Generate tiny ZIPs in the CTest build directory."""
from pathlib import Path
import subprocess
import sys
import zipfile

root = Path("source")
for name in ["image/system/card-back.png", "audio/system/button-down.ogg", "font/test.ttf"]:
    path = root / name
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_bytes(b"fixture-" + name.encode())
tool = Path(__file__).resolve().parents[2] / "tools/android/create-media-package.py"
subprocess.run([sys.executable, tool, root, "valid.zip"], check=True)
data = Path("valid.zip").read_bytes()
Path("corrupt.zip").write_bytes(data.replace(b"fixture-", b"broken!-", 1))
for name, extra in [("escape", "../escape"), ("lua", "lua/config.lua"),
                    ("duplicate", "Image/system/card-back.png")]:
    with zipfile.ZipFile("valid.zip") as src, zipfile.ZipFile(name + ".zip", "w") as dest:
        for item in src.namelist():
            dest.writestr(item, src.read(item))
        dest.writestr(extra, b"invalid")
