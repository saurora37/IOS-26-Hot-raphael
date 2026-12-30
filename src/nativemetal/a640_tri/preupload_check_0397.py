# -*- coding: utf-8 -*-
import hashlib, os, re
tri = '/home/user/nmwork/a640_tri'
pp = '/home/user/nmwork/kpatch/0397-sweet-gpu-a640-maxlod-bias-cubearray.patch'
errs = []
def chk(c, m):
    print(('OK   ' if c else 'FAIL ') + m)
    if not c: errs.append(m)
raw = open(pp, 'rb').read(); pt = raw.decode('utf-8')
added = '\n'.join(l[1:] for l in pt.splitlines() if l.startswith('+') and not l.startswith('+++'))
chk(len(raw) == 22356 and hashlib.sha256(raw).hexdigest() == '7f7e4aa84a2ca4ee0ea6449db56146e6f33780018f15df242e4649331aee094d', 'patch size/sha256 match')
chk(len([l for l in pt.splitlines() if l.startswith('-') and not l.startswith('---')]) == 0, 'patch pure addition')
chk(pt.count('@@ ') == 2, 'patch has exactly 2 hunks')
for cs in ['cs54','cs55','cs56','cs57']:
    chk(added.count('A640SMOKE: ' + cs) == 1, 'patch adds ' + cs + ' once')
for cs in ['cs50','cs51','cs52','cs53']:
    chk(added.count('A640SMOKE: ' + cs) == 0, 'patch does not duplicate ' + cs)
def arr(s, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\};', s, re.S)
    if not m: return None
    return [int(x[:-1], 16) if x.lower().startswith('0x') else int(x[:-1]) for x in re.findall(r'0x[0-9a-fA-F]+u|\b\d+u\b', m.group(1))]
def macro(s, name):
    m = re.search(r'#define\s+' + name + r'\s+(\S+)', s)
    return m.group(1) if m else None
# ib4y (cube array) header/patch consistency and macro checks
hdr = open(os.path.join(tri, 'a640_ib4y_ib_data.h')).read()
meta = open(os.path.join(tri, 'a640_ib4y_meta.h')).read()
ex = {'BIN_DWORDS':'64u','INSTRLEN':'2u','CONSTLEN':'4u','MAX_REG':'5','BRANCHSTACK':'0u','IMM_COUNT':'4u','NUAV':'1u','NUM_SAMP':'0','BINDLESS_TEX':'1','BINDLESS_SAMP':'1','BINDLESS_IBO':'1','BINDLESS_UBO':'0','SHARED_SIZE':'4352u','IMM_BASE_VEC4':'0u','LOCAL_ID_REGID':'0x00u','WGID_REGID':'0xfcu'}
for field, val in ex.items():
    nm = 'A640_IB4Y_' + field
    vals = [macro(hdr,nm), macro(meta,nm), macro(added,nm)]
    chk(vals == [val]*3, 'ib4y %s == %s (%s)' % (field,val,vals))
for nm, val in [('A640_IB4Y_IN_OFF','0x1cb0000ULL'),('A640_IB4Y_OUT_OFF','0x1ca0000ULL'),('A640_IB4Y_DESC_OFF','0x1ca1000ULL'),('A640_IB4Y_BIN_OFF','0x1ca2000ULL'),('A640_IB4Y_IN_IOVA','0x11cb0000ULL')]:
    chk(macro(hdr,nm) == val and macro(added,nm) == val, '%s == %s' % (nm,val))
dname = 'a640_ib4y_desc'; hv, av = arr(hdr,dname), arr(added,dname)
chk(hv is not None and hv == av and len(hv) == 512, dname + ': header == patch, 512 dwords')
exp = [[0x00060920,0x00000040],[0x20806880,0x00040008,0x40004000,1,0x11cb0000,0x00040000,0],[0x20806880,0x00080010,0x20008000,1,0x11ca0000,0x00020000,0]]
for si, s in enumerate(exp):
    off = si*16
    chk(hv[off:off+len(s)] == s and hv[off+len(s):off+16] == [0]*(16-len(s)), 'a640_ib4y_desc slot%d exact' % si)
chk(hv[len(exp)*16:] == [0]*(512-len(exp)*16), 'a640_ib4y_desc unused slots zero')
bh, bm, ba = arr(hdr,'a640_ib4y_bin'), arr(meta,'a640_ib4y_bin'), arr(added,'a640_ib4y_bin')
chk(bh is not None and bh == bm == ba and len(bh) == 64, 'a640_ib4y_bin header == meta == patch, 64 dwords')
ih, ia = arr(hdr,'a640_ib4y_ib'), arr(added,'a640_ib4y_ib')
chk(ih is not None and ih == ia and len(ih) == 101, 'a640_ib4y_ib header == patch, 101 dwords')
imh, imm, ima = arr(hdr,'a640_ib4y_imm'), arr(meta,'a640_ib4y_imm'), arr(added,'a640_ib4y_imm')
chk(imh is not None and imh == imm == ima and len(imh) == 4, 'a640_ib4y_imm header == meta == patch, 4 words')
P = chr(37)
std = (P+'d bad='+P+'u/1024 first='+P+'u got=0x'+P+'08x want=0x'+P+'08x out0=0x'+P+'08x,0x'+P+'08x,0x'+P+'08x,0x'+P+'08x out_end=0x'+P+'08x,0x'+P+'08x,0x'+P+'08x,0x'+P+'08x')
for i in range(4):
    tok = 'A640SMOKE: cs%d rc=' % (54+i) + std
    chk(tok in pt, 'kernel format token cs%d present' % (54+i))
for tok in ['Stage8 corrected cs48 oracle', 'Stage8 sampler MAX_LOD clamp', 'Stage8 sampler LOD_BIAS=-1.0', 'Stage8 AIR sample_texture_cube_array.v4f32']:
    chk(tok in pt, 'description token present: '+tok)
    chk(tok in added, 'description token in added: '+tok)
# no stale typo in cs55/56 format
chk('0x08x' not in added, 'no malformed format placeholder')
full = open('/home/user/nmwork/kpatch/post0397_sweet_gpu.c').read()
for tag in ['ib4y']:
    for sfx in ['desc','bin','ib']:
        chk(full.count('static const uint32_t a640_%s_%s[]' % (tag,sfx)) == 1, 'post0397 defines a640_%s_%s once' % (tag,sfx))
print('ERRORS:', len(errs))
raise SystemExit(1 if errs else 0)
