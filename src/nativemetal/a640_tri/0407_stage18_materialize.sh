#!/bin/sh
set -eu
D="$(cd "$(dirname "$0")" && pwd)"
python3 - "$D" <<'PY'
import base64, gzip, hashlib, os, sys
d = sys.argv[1]
data = """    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"""
raw = gzip.decompress(base64.b64decode(data))
assert hashlib.sha256(raw).hexdigest() == "3bececccad3cc8e6fa3eff30c9be7b3767035ce092ba5ef64bf55481715964f5", "sha mismatch"
name = "0407-sweet-gpu-a640-gmem-rt-triangle-stage18.patch"
cands = [os.path.join(d, "xnu", "patches-26", name), os.path.join(d, "patches-26", name), os.path.join(d, name)]
out = next((p for p in cands if os.path.isdir(os.path.dirname(p))), cands[-1])
open(out, "wb").write(raw)
print("wrote", out, len(raw), hashlib.sha256(raw).hexdigest())
PY
