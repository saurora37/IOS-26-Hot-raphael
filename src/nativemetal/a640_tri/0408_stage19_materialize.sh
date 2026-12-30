#!/bin/sh
set -eu
D="$(cd "$(dirname "$0")" && pwd)"
python3 - "$D" <<'PY'
import base64, gzip, hashlib, os, sys
d = sys.argv[1]
data = """\
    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
    FIBs82ybX9v//gdZtaeITTIAAA=="""
raw = gzip.decompress(base64.b64decode(data))
assert hashlib.sha256(raw).hexdigest() == "d240c5bb781bb8d56540f275db39607d71b90aa2d77ae3a59b2766a9c4a43491", "sha mismatch"
name = "0408-sweet-gpu-a640-gmem-msaa4-rt-triangle-stage19.patch"
cands = [os.path.join(d, "xnu", "patches-26", name), os.path.join(d, "patches-26", name), os.path.join(d, name)]
out = next((p for p in cands if os.path.isdir(os.path.dirname(p))), cands[-1])
open(out, "wb").write(raw)
print("wrote", out, len(raw), hashlib.sha256(raw).hexdigest())
PY
