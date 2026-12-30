"""Makes the release's zip from a finished build: python deluxe/package.py <build folder> <folder with licenses and
GameInputRedist.msi and the pipeline list> <output folder>

Only the files named here go in: no game files, no settings, no saves.
"""
import hashlib
import pathlib
import re
import sys
import zipfile

repo = pathlib.Path(__file__).resolve().parent.parent
build, extras, out = (pathlib.Path(p) for p in sys.argv[1:4])
version = re.search(r'RECOMP_VERSION_STR "(.+)"', (repo / 'res/version.h').read_text(encoding='utf8'))[1]
name = f'RB2Recomp-v{version}-win64'

files = {f: build / f for f in ('RB2Recomp.exe', 'Rock Band 2 Launcher.exe', 'rexruntime.dll', 'rexgpu-xenos.dll')}
files['import_songs.exe'] = build / 'tools/import_songs.exe'
files |= {f: extras / f for f in ('GameInputRedist.msi', '45410869.pipelines.list')}
files |= {'licenses/' + f.name: f for f in sorted((extras / 'licenses').iterdir())}
files |= {f'licenses/{n}-COPYING.txt': repo / 'thirdparty' / n / 'COPYING' for n in ('libogg', 'libvorbis')}
files |= {'LICENSE.txt': repo / 'LICENSE', 'THIRD_PARTY_NOTICES.md': repo / 'THIRD_PARTY_NOTICES.md'}
data = {n: p.read_bytes() for n, p in files.items()}


def text(s):
    return s.replace('\r\n', '\n').replace('\n', '\r\n').encode('utf8')


data['README.txt'] = text((repo / 'deluxe/release-readme.txt').read_text(encoding='utf8').replace('@VERSION@', version))
data['assets/README.txt'] = text('The game\'s files go here. "Rock Band 2 Launcher.exe" puts them here from your ISO and Deluxe\'s zip.\n')
# The folder makes the launcher and the game keep the profiles and saves here (recomp_launcher/profile_store.cpp).
data['userdata/store/README.txt'] = text('Your profiles and saves are kept in this folder. Without it they go to %APPDATA%\\ElGuslml Recomps.\n')

out.mkdir(parents=True, exist_ok=True)
target = out / (name + '.zip')
with zipfile.ZipFile(target, 'w', zipfile.ZIP_DEFLATED, compresslevel=9) as z:
    for n in sorted(data, key=str.lower):
        z.writestr(f'{name}/{n}', data[n])
digest = hashlib.sha256(target.read_bytes()).hexdigest()
(out / (name + '.zip.sha256')).write_text(f'{digest}  {name}.zip\n', encoding='ascii', newline='\n')
print(target, target.stat().st_size, digest)
