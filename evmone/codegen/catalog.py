"""Index trusted recipes by fingerprint, retaining full bytecode for equality checks."""
import hashlib
import json
import struct


def fingerprint(code):
    value = 14695981039346656037
    for byte in code:
        value = ((value ^ byte) * 1099511628211) & ((1 << 64) - 1)
    return value


def package(root, base, source):
    assert root['version'] == 1 and root['fork'] == 'Prague'
    codes = {}
    for item in root['codes']:
        code = bytes.fromhex(item['code'].removeprefix('0x'))
        codes.setdefault(code, []).extend(item['regions'])
    entries = []
    with base.with_suffix('.records').open('wb') as dest:
        for code, rows in codes.items():
            payload = code + json.dumps(rows, separators=(',', ':')).encode()
            entries.append((fingerprint(code), len(code), dest.tell(), len(payload)))
            dest.write(payload)
    entries.sort()
    base.with_suffix('.idx').write_bytes(b'HEPHIDX1' + struct.pack('<Q', len(entries)) +
        b''.join(struct.pack('<QQQQ', *entry) for entry in entries))
    with base.with_suffix('.records').open('rb') as data:
        for key, size, offset, length in entries:
            data.seek(offset); payload = data.read(length); code = payload[:size]
            assert fingerprint(code) == key and json.loads(payload[size:]) == codes[code]
    manifest = dict(codes=len(codes), regions=sum(map(len, codes.values())),
                    sourceSHA256=hashlib.sha256(source.read_bytes()).hexdigest())
    for suffix in ('.idx', '.records'):
        with base.with_suffix(suffix).open('rb') as data:
            manifest[suffix[1:]+'SHA256'] = hashlib.file_digest(data, 'sha256').hexdigest()
    base.with_suffix('.json').write_text(json.dumps(manifest, indent=2)+'\n')
