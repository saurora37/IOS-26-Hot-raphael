# -*- coding: utf-8 -*-
import hashlib, os, re
tri = '/home/user/nmwork/a640_tri'
pp = '/home/user/nmwork/kpatch/0398-sweet-gpu-a640-srgb-border-swizzle.patch'
ms = '/home/user/nmwork/kpatch/0398_stage9_materialize.sh'
errs = []
def chk(c, m):
    print(('OK   ' if c else 'FAIL ') + m)
    if not c: errs.append(m)
raw = open(pp, 'rb').read(); pt = raw.decode('utf-8')
added = '\n'.join(l[1:] for l in pt.splitlines() if l.startswith('+') and not l.startswith('+++'))
chk(len(raw) == 37283 and hashlib.sha256(raw).hexdigest() == 'fec23042133fbc13a9df3d7f229f1269db15f42847571411046a6644963c3bbc', 'patch size/sha256 match')
chk(len([l for l in pt.splitlines() if l.startswith('-') and not l.startswith('---')]) == 0, 'patch pure addition')
chk(pt.count('@@ ') == 2, 'patch has exactly 2 hunks')
for cs in ['cs58','cs59','cs60','cs61']:
    chk(added.count('A640SMOKE: ' + cs) == 1, 'patch adds ' + cs + ' once')
for cs in ['cs54','cs55','cs56','cs57']:
    chk(added.count('A640SMOKE: ' + cs) == 0, 'patch does not duplicate ' + cs)
# materializer decodes exactly the patch bytes
import base64, gzip
ms_txt = open(ms).read()
m = re.search(r'data = """(.*?)"""', ms_txt, re.S)
dec = gzip.decompress(base64.b64decode(m.group(1)))
chk(dec == raw, 'materializer payload decodes to patch bytes')
chk(hashlib.sha256(raw).hexdigest() in ms_txt, 'materializer checks patch sha256')
chk('0398-sweet-gpu-a640-srgb-border-swizzle.patch' in ms_txt, 'materializer writes 0398 patch name')

def arr(s, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\};', s, re.S)
    if not m: return None
    return [int(x[:-1], 16) if x.lower().startswith('0x') else int(x[:-1]) for x in re.findall(r'0x[0-9a-fA-F]+u|\b\d+u\b', m.group(1))]
hdr = open(os.path.join(tri, 'a640_ib9_data.h')).read()
for nm in ['a640_ib9_desc_srgb', 'a640_ib9_desc_swz', 'a640_ib9_desc_bwhite', 'a640_ib9_desc_bblack']:
    hv, av = arr(hdr, nm), arr(added, nm)
    chk(hv is not None and hv == av and len(hv) == 512, nm + ': header == patch, 512 dwords')
    if hv is None: continue
    if nm.endswith('srgb'):
        exp = [[0x00060920,0x40],[0x0c006884,0x00040008,0x20002000,1,0x11c6c000,0x20000,0],[0x20806880,0x00080010,0x20008000,1,0x11c6d000,0x20000,0]]
    elif nm.endswith('swz'):
        exp = [[0x00060920,0x40],[0x20800530,0x00040008,0x20004000,1,0x11c6c000,0x20000,0],[0x20806880,0x00080010,0x20008000,1,0x11c6d000,0x20000,0]]
    elif nm.endswith('bwhite'):
        exp = [[0x00061b60,0x40,0x1c],[0x20806880,0x00040008,0x20004000,1,0x11c98000,0x20000,0],[0x20806880,0x00080010,0x20008000,1,0x11ca0000,0x20000,0]]
    else:
        exp = [[0x00061b60,0x40,0x10],[0x20806880,0x00040008,0x20004000,1,0x11c98000,0x20000,0],[0x20806880,0x00080010,0x20008000,1,0x11ca0000,0x20000,0]]
    for si, s in enumerate(exp):
        off = si * 16
        chk(hv[off:off+len(s)] == s and hv[off+len(s):off+16] == [0]*(16-len(s)), nm + ' slot%d exact' % si)
    chk(hv[48:] == [0]*(512-48), nm + ' unused slots zero')
P = chr(37)
std = (P+'d bad='+P+'u/1024 '+P+'u first='+P+'u got=0x'+P+'08x want=0x'+P+'08x out0=0x'+P+'08x,0x'+P+'08x,0x'+P+'08x,0x'+P+'08x out_end=0x'+P+'08x,0x'+P+'08x,0x'+P+'08x,0x'+P+'08x')
for tok in ['A640SMOKE: cs58 rc=%d bad=%u/1024 maxerr_u=%u first=%u', 'A640SMOKE: cs59 rc=%d bad=%u/1024 first=%u', 'A640SMOKE: cs60 rc=%d bad=%u/1024 first=%u', 'A640SMOKE: cs61 rc=%d bad=%u/1024 first=%u']:
    chk(tok in pt, 'kernel format token present: ' + tok[:24])
for i in range(4):
    base = 'A640SMOKE: cs%d rc=' % (58+i)
    seg = pt[pt.index(base):pt.index(base)+500]
    chk('out_end=0x%08x,0x%08x,0x%08x,0x%08x' in seg and '%s (Stage9' in seg, 'cs%d format tail complete' % (58+i))
for tok in ['Stage9 sRGB decode', 'Stage9 sampler CLAMP_TO_BORDER', 'Stage9 sampler SWIZ=WZYX']:
    chk(tok in pt and tok in added, 'description token present: ' + tok)
chk('0x08x' not in added and '0x0x' not in added and '0x08%x' not in added, 'no malformed format placeholder')
# verify all placeholder counts equal args roughly via no leftover odd tokens
full = open('/home/user/nmwork/kpatch/post0398_sweet_gpu.c').read()
for nm in ['a640_ib9_desc_srgb','a640_ib9_desc_swz','a640_ib9_desc_bwhite','a640_ib9_desc_bblack']:
    chk(full.count('static const uint32_t %s[]' % nm) == 1, 'post0398 defines %s once' % nm)
for base in ['A640SMOKE: cs58', 'A640SMOKE: cs59', 'A640SMOKE: cs60', 'A640SMOKE: cs61']:
    chk(full.count(base) == 1, 'post0398 contains %s once' % base)
print('ERRORS:', len(errs))
raise SystemExit(1 if errs else 0)