"""Relink the Linux Ninja GUI with a local-only network and two game versions."""
import os
from pathlib import Path
import shutil
import shlex
import subprocess as sp
import sys

repo = Path(__file__).resolve().parents[2]
build, out = [Path(p).resolve() for p in sys.argv[1:]]
if shlex.quote(str(out)) != str(out):
    raise SystemExit("Choose a simple temporary path without shell metacharacters")
out.mkdir(parents=True, exist_ok=True)
if any(out.iterdir()):
    raise SystemExit("Choose an empty fixture directory")
os.chdir(build)
commands = sp.check_output(['ninja', '-t', 'commands', 'QSanguosha'], text=True).splitlines()
cmake = next(x.split('=', 1)[1] for x in (build / 'CMakeCache.txt').read_text().splitlines()
             if x.startswith('CMAKE_COMMAND:INTERNAL='))
# Private temporary repository for the identity generator. Only the updater
# and fixture sources are snapshotted. No changes to the developer's index.
snapshot = out / 'snapshot'
snapshot.mkdir()
for path in [*(repo / 'src/core').glob('auto-update*'), *(repo / 'src/core').glob('update-*'),
             repo / 'src/dialog/mainwindow.cpp', repo / 'src/core/version.h', Path(__file__).with_name('fixture.h')]:
    shutil.copy(path, snapshot)
def git(*args):
    sp.run(['git', '-C', snapshot, *args], check=True)
git('init', '-q')
for version in ['20251231', '20261231']:
    header = snapshot / 'version.h'
    header.write_text(header.read_text().replace('20251231', version))
    git('add', '--', *(p.name for p in snapshot.glob('*') if p.is_file()))
    git('-c', 'user.name=lolosijyu', '-c', 'user.email=a31602603@yahoo.com.hk',
        'commit', '-qm', 'Test fixture ' + version)
    sp.run([cmake, '-DROOT=' + str(snapshot), '-DOUTPUT=' + str(out / 'update-build.h'),
            '-P', repo / 'cmake/UpdateBuildIdentity.cmake'], check=True)
    identity = (out / 'update-build.h').read_text()
    print(version, identity, flush=True)
    assert 'CLEAN_BUILD 1' in identity
    if ' -o QSanguosha ' not in commands[-1]:
        raise SystemExit('Unexpected Ninja link command')
    link = commands[-1].replace(' -o QSanguosha ', f' -o {out}/{version} ').replace(
        'CMakeFiles/QSanguosha.dir/link.d', str(out / 'link.d'))
    if version == '20261231':
        lib = out / 'engine.a'
        shutil.copyfile('libqsanguosha_engine.a', lib)
        sp.run(['ar', 'd', lib, 'engine.cpp.o', 'asset-manifest.cpp.o', 'work-scenario.cpp.o'], check=True)
        link = link.replace('libqsanguosha_engine.a', str(lib))
    for unit in ['auto-update', 'mainwindow'] + (['engine', 'asset-manifest', 'work-scenario',
                                                  'replay-diagnostic-exporter'] if version != '20251231' else []):
        cmd = next(x for x in commands if x.endswith('/' + unit + '.cpp'))
        obj = cmd.split(' -o ')[1].split()[0]
        dest = str(out / (unit + '.o'))
        cmd = cmd.split(' -MD ')[0] + f' -include {header} -o {dest} -c ' + cmd.split(' -c ')[1]
        cmd = cmd.replace(' ', f' -I{out} -I{snapshot} -DQSAN_UPDATE_TEST_FIXTURE ', 1)
        sp.run(cmd, shell=True, check=True)
        if obj in link:
            link = link.replace(obj, dest)
        else:
            link = link.replace(' -o ', f' {dest} -o ', 1)
    sp.run(link, shell=True, check=True)
    sp.run(['strip', out / version], check=True)
