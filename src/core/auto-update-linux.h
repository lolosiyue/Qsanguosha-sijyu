#pragma once
// Embedded so an AppImage can unmount completely before replacement.
static constexpr char linuxHelper[] = R"PY(
import ctypes as c
import fcntl
import hashlib
import os
from pathlib import Path
import shutil
import stat
import subprocess
import time

work = Path.cwd()
root = Path(os.environ.pop("QSAN_TARGET"))
source = Path(os.environ.pop("QSAN_PAYLOAD"))
digest = os.environ.pop("QSAN_DIGEST")
pid = int(os.environ.pop("QSAN_PARENT"))
image = source.suffix.lower() == ".appimage"

def unpack(payload):
    # Use the system tar reader with zstd support. Reject special files,
    # hard links, escaping symlinks and writes through earlier symlinks.
    lib = c.CDLL("libarchive.so.13")
    ptr, string, integer = c.c_void_p, c.c_char_p, c.c_int
    def bind(name, result, *args):
        fn = getattr(lib, "archive_" + name)
        fn.argtypes, fn.restype = args, result
        return fn
    reader = bind("read_new", ptr)()
    def check(result):
        if result != 0:
            raise ValueError("archive error")
    for fmt in ("support_filter_zstd", "support_format_tar"):
        check(bind("read_" + fmt, integer, ptr)(reader))
    check(bind("read_open_filename", integer, ptr, string, c.c_size_t)(reader, os.fsencode(payload), 65536))
    header = bind("read_next_header", integer, ptr, c.POINTER(ptr))
    extract = bind("read_extract", integer, ptr, ptr, integer)
    name = bind("entry_pathname", string, ptr)
    kind = bind("entry_filetype", c.c_uint, ptr)
    size = bind("entry_size", c.c_int64, ptr)
    link = bind("entry_symlink", string, ptr)
    hard = bind("entry_hardlink", string, ptr)
    folder = work / "stage"
    folder.mkdir()
    os.chdir(folder)
    top = None
    total = 0
    entry = ptr()
    try:
        for i in range(200001):
            status = header(reader, c.byref(entry))
            if status == 1:
                break
            check(status)
            path = Path(os.fsdecode(name(entry)))
            if not path.parts or path.is_absolute() or ".." in path.parts or hard(entry):
                raise ValueError("invalid path")
            top = top or path.parts[0]
            if top != path.parts[0] or kind(entry) not in (stat.S_IFDIR, stat.S_IFREG, stat.S_IFLNK):
                raise ValueError("invalid member")
            if kind(entry) == stat.S_IFLNK:
                dest = Path(os.fsdecode(link(entry)))
                if dest.is_absolute() or ".." in dest.parts or len(path.parts) == 1:
                    raise ValueError("unsafe link")
            total += size(entry)
            if size(entry) < 0 or total > 8 * 1024**3 or i >= 200000:
                raise ValueError("oversized bundle")
            # NO_OVERWRITE | SECURE_SYMLINKS | SECURE_NODOTDOT | SECURE_NOABSOLUTEPATHS
            check(extract(reader, entry, 0x8 | 0x100 | 0x200 | 0x10000))
    finally:
        bind("read_free", integer, ptr)(reader)
        os.chdir(work)
    new = folder / top
    for rel in ("QSanguosha", "bin/QSanguosha", "share/qsanguosha/lua/config.lua"):
        file = new / rel
        if not file.is_file() or file.is_symlink() or (rel.endswith("QSanguosha") and not os.access(file, os.X_OK)):
            raise ValueError("incomplete portable bundle")
    return new

def prepare():
    payload = work / "payload"
    shutil.copyfile(source, payload)
    h = hashlib.sha256()
    with payload.open("rb") as stream:
        for block in iter(lambda: stream.read(262144), b""):
            h.update(block)
    if h.hexdigest() != digest:
        raise ValueError("digest changed")
    if image:
        payload.chmod(0o755)
        return payload
    new = unpack(payload)
    payload.unlink()
    return new

def wait_for_exit():
    (work / "ready").touch()
    for _ in range(600):
        if (work / "go").exists():
            try:
                if Path("/proc", str(pid), "stat").read_bytes().split(b") ")[-1].startswith(b"Z "):
                    return True
            except FileNotFoundError:
                return True
        time.sleep(.1)
    return False

def launch():
    for key in ("APPIMAGE", "APPDIR", "ARGV0", "OWD"):
        os.environ.pop(key, None)
    os.environ["QSAN_UPDATE_RESTART"] = str(work)
    command = [root if image else root / "QSanguosha"]
    if os.environ.get("QSAN_MUTE"):
        command.append("--mute")
    return subprocess.Popen(command, cwd=root.parent if image else root)

def replace(new):
    # Atomic exchange retains the entire previous installation at new.
    def swap():
        exchange = c.CDLL(None, use_errno=True).renameat2
        if exchange(-100, os.fsencode(root), -100, os.fsencode(new), 2):
            raise OSError(c.get_errno(), "exchange failed")
    try:
        swap()
    except (AttributeError, OSError):
        launch()
        return
    try:
        child = launch()
        for _ in range(1200):
            if (work / "started").exists():
                return
            if child.poll() is not None:
                break
            time.sleep(.1)
        else:
            return  # Never roll back under a running process.
    except OSError:
        pass
    swap()
    launch()

try:
    lock = os.open(root, os.O_RDONLY)
    fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    new = prepare()
    backup = work / "previous"
    new.rename(backup)
    if wait_for_exit():
        replace(backup)
    else:
        shutil.rmtree(backup) if backup.is_dir() else backup.unlink()
except Exception:
    if not (work / "ready").exists():
        if (work / "payload").exists():
            (work / "payload").unlink()
        shutil.rmtree(work / "stage", ignore_errors=True)
    (work / "failed").touch()
    raise
)PY";
