import hashlib
from pathlib import Path
import struct
from zipfile import ZIP_DEFLATED, ZipFile


work = Path(__file__).parent
dll_path = work / 'EncoreFH3Characters-packed.dll'
bundle_path = work.parent / 'outputs' / 'Encore-FH3-Characters-v1.0.0.zip'
staged_path = bundle_path.with_suffix('.zip.tmp')
member = 'fh3-mods/EncoreFH3Characters.dll'

with dll_path.open('rb') as binary:
    header = binary.read(1_000_000)
    assert header.startswith(b'MZ') and b'1.0.0\0' in header and b'Encore FH3 Characters\0' in header
    binary.seek(-24, 2)
    marker, table_offset, count = struct.unpack('<8sQQ', binary.read(24))
    assert marker == b'FH3ENCR1'
    binary.seek(table_offset)
    paths = set()
    for _ in range(count):
        length, start, size = struct.unpack('<HQQ', binary.read(18))
        paths.add(binary.read(length).decode('ascii'))
        assert 0 < size and 0 < start < start + size <= table_offset
    assert len(paths) == count

assert 'drivers/Drivers.xml' in paths
driver_folders = ('drivers',)
cinematic_folders = ('Cinematic_Assets',)
if 'Drivers_Mountain/encore001.zip' in paths:
    driver_folders += ('Drivers_Mountain',)
    cinematic_folders += ('Cinematic_Assets_Mountain',)
for ordinal in range(1, 101):
    avatar = f'encore{ordinal:03}'
    actor = f'Driver{ordinal + 15}'
    for folder in driver_folders:
        for stem in (avatar, f'{avatar}_ai'):
            assert f'{folder}/{stem}.zip' in paths
            assert f'{folder}/{stem}/driver.modelbin' in paths
    for folder in cinematic_folders:
        for extension in ('gr2', 'modelbin'):
            assert f'{folder}/{actor}/{actor}.{extension}' in paths
    for size in ('Small', 'Large'):
        assert (f'UI/Textures/Anthem/CharacterCustomisation/CharacterHeadshots/'
                f'{size}/{avatar}.swatchbin') in paths

bundle_path.parent.mkdir(parents=True, exist_ok=True)
with ZipFile(staged_path, 'w', compression=ZIP_DEFLATED, compresslevel=3) as bundle:
    bundle.write(dll_path, member)

with ZipFile(staged_path) as bundle, dll_path.open('rb') as binary:
    assert bundle.namelist() == [member]
    with bundle.open(member) as packed:
        digest = hashlib.file_digest(packed, 'sha256').hexdigest()
        assert digest == hashlib.file_digest(binary, 'sha256').hexdigest()

staged_path.replace(bundle_path)
print(f'Verified {count} embedded paths and {member} ({bundle_path.stat().st_size / 2**20:.1f} MiB ZIP).')
print(f'DLL SHA-256 {digest}')
