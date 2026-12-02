#!/usr/bin/env python3
"""Package build/orbitplay.stripped into the .ipk a TV installs, with LG's
ares-package, and write the release files beside it."""
import hashlib
import json
import os
import shutil
import subprocess
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'build'
STAGE = BUILD / 'package'
OUT = ROOT / 'dist'

APP_FILES = {  # path in the app folder: source
    'appinfo.json': ROOT / 'appinfo.json',
    'icon.png': ROOT / 'assets' / 'icon.png',
    'largeIcon.png': ROOT / 'assets' / 'largeIcon.png',
    'orbitplay': BUILD / 'orbitplay.stripped',  # made by scripts/build.sh
    'assets/PixelifySans.ttf': ROOT / 'assets' / 'PixelifySans.ttf',
    'assets/OFL.txt': ROOT / 'assets' / 'OFL.txt',
    'assets/background.jpg': ROOT / 'assets' / 'background.jpg',
    'assets/wordmark.png': ROOT / 'assets' / 'wordmark.png',
    'assets/mark.png': ROOT / 'assets' / 'mark.png',
    'assets/orbit-play.elf': ROOT / 'assets' / 'orbit-play.elf',
    'LICENSE': ROOT / 'LICENSE',
    'THIRD_PARTY_NOTICES.md': ROOT / 'THIRD_PARTY_NOTICES.md',
}


def main():
    info = json.loads((ROOT / 'appinfo.json').read_text())
    shutil.rmtree(STAGE, ignore_errors=True)
    for rel, source in APP_FILES.items():
        target = STAGE / rel
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, target)
    (STAGE / 'orbitplay').chmod(0o755)
    OUT.mkdir(exist_ok=True)
    for old in OUT.glob('*.ipk'):
        old.unlink()
    subprocess.run(['ares-package', '--no-minify', '-o', str(OUT), str(STAGE)], check=True, stdout=subprocess.DEVNULL)
    ipk = next(OUT.glob('*.ipk'))
    print(f'{ipk} ({ipk.stat().st_size // 1024} KiB)')
    release_files(info, ipk)


def release_files(info, ipk):
    """What a release needs beside the .ipk: its checksum, and the manifest that
    webOS Homebrew Channel and Dev Manager install from. The manifest's links
    follow from ORBIT_REPO_URL: the .ipk of the release tagged with this version,
    and the icon on the main branch."""
    digest = hashlib.sha256(ipk.read_bytes()).hexdigest()
    (OUT / 'SHA256SUMS').write_text(f'{digest}  {ipk.name}\n')
    repo = os.environ.get('ORBIT_REPO_URL', '').rstrip('/')
    raw = repo.replace('https://github.com/', 'https://raw.githubusercontent.com/')
    manifest = {
        'id': info['id'], 'version': info['version'], 'type': info['type'], 'title': info['title'],
        'appDescription': info['appDescription'],
        'iconUri': f'{raw}/main/assets/largeIcon.png' if repo else 'largeIcon.png',
        'sourceUrl': repo, 'rootRequired': False,
        'ipkUrl': f'{repo}/releases/download/{info["version"]}/{ipk.name}' if repo else ipk.name,
        'ipkSize': ipk.stat().st_size, 'ipkHash': {'sha256': digest},
    }
    (OUT / f"{info['id']}.manifest.json").write_text(json.dumps(manifest, indent=2) + '\n')
    print(f'{OUT / "SHA256SUMS"}\n{OUT / (info["id"] + ".manifest.json")}')


if __name__ == '__main__':
    main()
