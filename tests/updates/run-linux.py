"""Run the two fixture GUI builds offscreen without any live service."""
import ctypes as c
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tarfile
import time

repo = Path(__file__).resolve().parents[2]
base = Path(sys.argv[1]).resolve()
old, new = base / '20251231', base / '20261231'
launcher = repo / 'packaging/linux/qsanguosha-launcher.sh'

def digest(path):
    return hashlib.sha256(path.read_bytes()).hexdigest()

def bundle(broken):
    raw = io.BytesIO()
    with tarfile.open(fileobj=raw, mode='w') as tar:
        for file, name in [(launcher, 'QSanguosha'), ('/bin/false' if broken else new, 'bin/QSanguosha'),
                           (repo / 'lua/config.lua', 'share/qsanguosha/lua/config.lua')]:
            tar.add(file, arcname='QSanguosha-20261231-linux-x86_64/' + name)
    zstd = c.CDLL('libzstd.so.1')
    buf = c.create_string_buffer(zstd.ZSTD_compressBound(raw.tell()))
    n = zstd.ZSTD_compress(buf, len(buf), raw.getvalue(), raw.tell(), 1)
    assert n > 0
    return buf.raw[:n]

def run(case):
    folder = base / case
    root = folder / 'portable game'
    exe = root / 'bin/QSanguosha'
    exe.parent.mkdir(parents=True)
    shutil.copy(old, exe)
    payload = bundle(case == 'rollback')
    shutil.copy(launcher, root / 'QSanguosha')
    (root / 'QSanguosha').chmod(0o755)
    config = root / 'share/qsanguosha/lua/config.lua'
    config.parent.mkdir(parents=True)
    shutil.copy(repo / 'lua/config.lua', config)
    start = root / 'QSanguosha'
    name = 'QSanguosha-20261231-linux-x86_64.tar.zst'
    if case == 'image':
        # Simulate the AppImage runtime environment with a launcher and a
        # standalone ELF GUI. No FUSE mount or production runtime required.
        (folder / 'usr').symlink_to(root)
        start = exe = folder / 'game.AppImage'
        start.write_text('#!/bin/sh\nexport APPIMAGE="$0" APPDIR="$FIXTURE"\nexec "$APPDIR/usr/bin/QSanguosha" "$@"\n')
        start.chmod(0o755)
        payload = new.read_bytes()
        name = 'QSanguosha-20261231-x86_64.AppImage'
    sha = hashlib.sha256(payload).hexdigest()
    (folder / 'asset').write_bytes(payload)
    url = 'https://github.com/lolosiyue/Qsanguosha-sijyu/releases/'
    asset = dict(name=name, size=len(payload), digest='sha256:' + ('0'*64 if case == 'bad' else sha),
                 browser_download_url=url + 'download/20261231/' + name)
    release = dict(tag_name='20261231', draft=False, prerelease=False, html_url=url+'tag/20261231', assets=[asset])
    (folder / 'catalog').write_text('429' if case == 'limited' else json.dumps([release]))
    (folder / 'compare').write_text(json.dumps(dict(status='behind' if case == 'behind' else 'ahead', ahead_by=1)))
    env = dict(os.environ, QT_QPA_PLATFORM=os.environ.get('QT_QPA_PLATFORM', 'offscreen'), PULSE_SERVER='unix:/nonexistent',
               QSAN_ASSET_ROOT=str(repo), QSAN_USER_DATA_ROOT=str(folder / 'profile'),
               HOME=str(folder), FIXTURE=str(folder))
    log = folder / 'gui.log'
    boots = folder / 'boots'
    print(case, folder, 'asset SHA256', sha, flush=True)
    with log.open('w') as stream:
        proc = subprocess.Popen([start, '--mute'], env=env, cwd=root, stdout=stream, stderr=stream)
    try:
        for _ in range(400):
            time.sleep(.1)
            lines = boots.read_text().splitlines() if boots.exists() else []
            if proc.poll() not in (None, 0): break
            if case in ('good', 'rollback', 'image'):
                if len(lines) == 2:
                    time.sleep(2)
                    break
            elif lines and ('Update skipped:' in log.read_text() or
                            (case == 'behind' and '/compare/' in log.read_text())):
                time.sleep(1)
                break
        print(lines, 'installed SHA256', digest(exe), flush=True)
        assert '20251231' in lines[0]
        if case in ('good', 'rollback', 'image'):
            assert proc.wait(timeout=2) == 0 and len(lines) == 2
            pid = int(lines[1].split()[0])
            assert Path(f'/proc/{pid}/exe').resolve() == exe
            assert ('20261231' if case in ('good', 'image') else '20251231') in lines[1]
            assert next(folder.glob('.qsan-update-*/started')).is_file()
            if case == 'good':
                assert digest(next(folder.glob('.qsan-update-*/previous/bin/QSanguosha'))) == digest(old)
        else:
            assert proc.poll() is None and len(lines) == 1
            if case == 'bad':
                assert 'SHA-256' in log.read_text()
                assert not list((folder / 'profile').rglob('*.part'))
            elif case == 'cancel':
                assert 'Update skipped:' in log.read_text() and 'releases/download' in log.read_text()
                assert not list(folder.glob('.qsan-update-*'))
            else:
                assert 'releases/download' not in log.read_text()
                assert ('/compare/' if case == 'behind' else 'Update skipped:') in log.read_text()
        assert digest(exe) == digest(new if case in ('good', 'image') else old)
        print('PASS', case, flush=True)
    finally:
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()

for case in sys.argv[2:] or ['good', 'bad', 'rollback', 'limited', 'behind', 'cancel', 'image']:
    run(case)
