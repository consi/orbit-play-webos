#!/usr/bin/env python3
"""Package build/orbitplay into an .ipk the TV installs (same layout as ares-package).

An .ipk is an ar archive of debian-binary, control.tar.gz and data.tar.gz; the
app lives under usr/palm/applications/<id>/ inside data.tar.gz.
"""
import hashlib
import io
import json
import os
import tarfile
import time
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
BUILD = ROOT / 'build'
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


def tar_gz(entries):
    """entries: list of (archive path, bytes or None for a directory, mode)."""
    buf = io.BytesIO()
    now = int(time.time())
    with tarfile.open(fileobj=buf, mode='w:gz', format=tarfile.GNU_FORMAT) as tar:
        for name, data, mode in entries:
            info = tarfile.TarInfo(name)
            info.mtime, info.uid, info.gid, info.uname, info.gname = now, 0, 0, 'root', 'root'
            info.mode = mode
            if data is None:
                info.type = tarfile.DIRTYPE
                tar.addfile(info)
            else:
                info.size = len(data)
                tar.addfile(info, io.BytesIO(data))
    return buf.getvalue()


def ar(members):
    out = io.BytesIO()
    out.write(b'!<arch>\n')
    now = int(time.time())
    for name, data in members:
        header = (name.encode().ljust(16) + str(now).encode().ljust(12) + b'0'.ljust(6) + b'0'.ljust(6)
                  + b'100644'.ljust(8) + str(len(data)).encode().ljust(10) + b'`\n')
        assert len(header) == 60
        out.write(header)
        out.write(data)
        if len(data) % 2:
            out.write(b'\n')
    return out.getvalue()


def main():
    info = json.loads((ROOT / 'appinfo.json').read_text())
    app_id, version = info['id'], info['version']
    data_files = dict(APP_FILES)

    base = f'usr/palm/applications/{app_id}'
    entries, dirs = [], set()
    for rel in sorted(data_files):
        parts = f'{base}/{rel}'.split('/')
        for i in range(1, len(parts)):
            d = '/'.join(parts[:i])
            if d not in dirs:
                dirs.add(d)
                entries.append((f'./{d}/', None, 0o755))
        mode = 0o755 if rel == 'orbitplay' else 0o644
        entries.append((f'./{base}/{rel}', Path(data_files[rel]).read_bytes(), mode))
    # The package record that webOS tools (ares-package, the Homebrew verifier) expect beside the app.
    package_dir = f'usr/palm/packages/{app_id}'
    package_info = {'id': app_id, 'version': version, 'app': app_id, 'loc_name': info['title'],
                    'vendor': info['vendor'], 'package_format_version': 2}
    entries += [(f'./usr/palm/packages/', None, 0o755), (f'./{package_dir}/', None, 0o755),
                (f'./{package_dir}/packageinfo.json', (json.dumps(package_info, indent=2) + '\n').encode(), 0o644)]
    data = tar_gz(entries)
    size = sum(len(e[1]) for e in entries if e[1] is not None)
    control = (f'Package: {app_id}\nVersion: {version}\nSection: misc\nPriority: optional\nArchitecture: arm\n'
               f'Installed-Size: {size // 1024}\nMaintainer: Orbit Play LG port\n'
               f'Description: {info["title"]}\nwebOS-Package-Format-Version: 2\nwebOSPackager: orbit-lg\n')
    control_tar = tar_gz([('./control', control.encode(), 0o644)])
    OUT.mkdir(exist_ok=True)
    ipk = OUT / f'{app_id}_{version}_arm.ipk'
    ipk.write_bytes(ar([('debian-binary', b'2.0\n'), ('control.tar.gz', control_tar), ('data.tar.gz', data)]))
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
