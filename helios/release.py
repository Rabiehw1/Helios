"""Create the Arcadia release manifest from the tested Windows archive."""
import hashlib
import json
import re
import sys
from pathlib import Path

def manifest(directory, repository, run):
    """Bind each archive to a single immutable repository tag and platform."""
    meta = json.loads((directory / 'helios-manifest.json').read_text(encoding='utf-8-sig'))
    major, minor, patch = map(int, meta['version'].split('.'))
    if not re.fullmatch(r'[\w.-]+/[\w.-]+', repository) or run < 1:
        raise ValueError("Invalid release identity")
    tag = f'v{major}.{minor}.{patch+run}'
    archive = directory / meta['archive']
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    if meta['sha256'] != digest or meta['size'] != archive.stat().st_size:
        raise ValueError("Unexpected archive")
    platform = meta['package']
    url = f'https://github.com/{repository}/releases/download/{tag}/{archive.name}'
    data = dict(schema=1, tag=tag, version=meta['version'], name=meta['name'],
                assets={platform:dict(name=archive.name,platform=platform,url=url,
                                      size=meta['size'],sha256=digest)})
    (directory/'manifest.json').write_text(json.dumps(data, indent=2)+'\n', encoding='utf8')
    if __name__ == "__main__":
        # The elevated service installer always requires an Arcadia-signed package.
        import os, base64
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
        key = Ed25519PrivateKey.from_private_bytes(base64.b64decode(os.environ["ARCADIA_SIGNING_KEY"], validate=True))
        key_id = hashlib.sha256(key.public_key().public_bytes_raw()).hexdigest()[:16]
        if key_id != "8d61cac763e04fcb":
            raise ValueError("Use the Arcadia release signing key")
        signature = key.sign((directory/'manifest.json').read_bytes())
        record = dict(algorithm="ed25519",key_id=key_id,signature=base64.b64encode(signature).decode("ascii"))
        (directory/"manifest.json.sig").write_text(json.dumps(record),encoding="utf8")
    return tag

if __name__ == '__main__':
    print(manifest(Path(sys.argv[1]), sys.argv[2], int(sys.argv[3])))
