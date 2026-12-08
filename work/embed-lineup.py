from io import BytesIO
from pathlib import Path
import re
import shutil
import struct
import sys
from zipfile import ZIP_STORED, ZipFile


work = Path(__file__).parent
assets = Path(sys.argv[1]) if len(sys.argv) > 1 else work / 'with-cinematic-skin'
portraits_source = Path(sys.argv[2]) if len(sys.argv) > 2 else assets
compiler_output = work / 'EncoreFH3Characters.dll'
destination = Path(sys.argv[3]) if len(sys.argv) > 3 else work / 'EncoreFH3Characters-packed.dll'
staged = destination.with_suffix('.dll.tmp')
entries = {}
entry_format = struct.Struct('<HQQ')
footer_format = struct.Struct('<8sQQ')
registry = (assets / 'Drivers.xml').read_bytes()
assert (portraits_source / 'Drivers.xml').read_bytes() == registry, 'The portraits and models belong to different lineups.'

with staged.open('w+b') as dll:
    with compiler_output.open('rb') as binary:
        shutil.copyfileobj(binary, dll)

    def append(path, payload):
        assert path not in entries and payload, path
        entries[path] = (dll.tell(), len(payload))
        dll.write(payload)

    def append_driver(path, source_path):
        with BytesIO() as stored:
            with ZipFile(source_path) as source, ZipFile(stored, 'w', compression=ZIP_STORED) as plain:
                assert source.testzip() is None, source_path
                for member in source.namelist():
                    assert re.fullmatch(r'driver\.(?:modelbin|gr2|gsf)|Textures/[\w-]+\.swatchbin', member), member
                    plain.writestr(member, source.read(member))
            with stored.getbuffer() as payload, ZipFile(stored) as plain:
                append(path + '.zip', payload)
                archive_offset = entries[path + '.zip'][0]
                for item in plain.infolist():
                    # The loose lookup can use the bytes already in the stored ZIP.
                    name_length, extra_length = struct.unpack_from('<HH', payload, item.header_offset + 26)
                    offset = item.header_offset + 30 + name_length + extra_length
                    assert item.file_size and offset + item.file_size <= len(payload)
                    entries[f'{path}/{item.filename}'] = (archive_offset + offset, item.file_size)

    append('drivers/Drivers.xml', registry)
    for ordinal in range(1, 101):
        avatar = f'encore{ordinal:03}'
        for stem in (avatar, f'{avatar}_ai'):
            append_driver(f'drivers/{stem}', assets / f'{stem}.zip')
            mountain = assets / f'{stem}_mountain.zip'
            if mountain.is_file():
                append_driver(f'Drivers_Mountain/{stem}', mountain)

        actor = f'Driver{ordinal + 15}'
        for folder, suffix in (('Cinematic_Assets', 'cinematic'), ('Cinematic_Assets_Mountain', 'mountain_cinematic')):
            source = assets / f'{avatar}_{suffix}.zip'
            if suffix == 'mountain_cinematic' and not source.is_file():
                continue
            with ZipFile(source) as archive:
                assert archive.testzip() is None, actor
                for extension in ('.gr2', '.modelbin'):
                    append(f'{folder}/{actor}/{actor}{extension}', archive.read('driver' + extension))

        portraits = 'UI/Textures/Anthem/CharacterCustomisation/CharacterHeadshots'
        for size in ('Small', 'Large'):
            append(f'{portraits}/{size}/{avatar}.swatchbin', (portraits_source / f'{avatar}_{size.lower()}.swatchbin').read_bytes())

    table_offset = dll.tell()
    for path, (offset, size) in entries.items():
        encoded = path.encode('ascii')
        dll.write(entry_format.pack(len(encoded), offset, size))
        dll.write(encoded)
    dll.write(footer_format.pack(b'FH3ENCR1', table_offset, len(entries)))

# Check both the portable index and all aliases from the completed DLL.
with staged.open('rb') as dll:
    dll.seek(-footer_format.size, 2)
    marker, table_offset, count = footer_format.unpack(dll.read(footer_format.size))
    assert marker == b'FH3ENCR1' and count == len(entries)
    dll.seek(table_offset)
    for expected_name, expected_range in entries.items():
        length, offset, size = entry_format.unpack(dll.read(entry_format.size))
        assert dll.read(length).decode('ascii') == expected_name
        assert (offset, size) == expected_range and offset + size <= table_offset
    for name in ('encore001', 'encore016', 'encore100', 'encore100_ai'):
        offset, size = entries[f'drivers/{name}.zip']
        dll.seek(offset)
        with ZipFile(BytesIO(dll.read(size))) as archive:
            assert archive.testzip() is None
            for member in archive.namelist():
                offset, size = entries[f'drivers/{name}/{member}']
                dll.seek(offset)
                assert dll.read(size) == archive.read(member)

staged.replace(destination)
print(f'Packed {len(entries)} assets into a single {destination.stat().st_size / (1024**2):.0f} MiB DLL.')
