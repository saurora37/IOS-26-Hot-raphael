#!/usr/bin/env python3
"""Stage 17 (0406) preupload checks: arrays/address pair consistency, lrz raw, patch replay, block constants."""
import hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0405 = open(os.path.join(base, 'post0405_sweet_gpu.c'), encoding='utf-8').read()
p0406 = open(os.path.join(base, 'post0406_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0406-sweet-gpu-a640-gmem-resolve-bin-stage17-fixoff.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
mat = open(os.path.join(base, '0406_stage17_materialize.sh'), 'rb').read()
chk(len(mat) == 3822, f'materializer size {len(mat)} == 3822')
chk(hashlib.sha256(mat).hexdigest() == 'f968a53207f2d654458edd36a168a0fe88f7b6428ccb5fce5818592e193e6d1b', 'materializer sha256 matches')
chk(len(p0406.encode()) == 859192, f'post0406 size {len(p0406.encode())} == 859192')
chk(hashlib.sha256(p0406.encode()).hexdigest() == 'c9f87f35b6276285c9b13f73eac1b86e86a3a5ae13c976e3432ea0d07f99f4f4', 'post0406 sha256 matches')
chk(len(patch) == 17869, f'patch size {len(patch)} == 17869')
chk(hashlib.sha256(patch).hexdigest() == '26ba194e26e9b865c461bc5809c1eef341db13cd9bcb36e319e495b4ec097581', 'patch sha256 matches')
chk(patch.decode().startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
td = tempfile.mkdtemp(); shutil.copy(os.path.join(base, 'post0405_sweet_gpu.c'), os.path.join(td, 'sweet_gpu.c'))
r = subprocess.run(['patch', '-s', os.path.join(td, 'sweet_gpu.c'), '-i', os.path.join(base, patch_name)], capture_output=True, text=True)
chk(r.returncode == 0 and open(os.path.join(td, 'sweet_gpu.c'), encoding='utf-8').read() == p0406, 'patch applies byte-identical to post0405 -> post0406')
shutil.rmtree(td)
gen = open('/home/user/nmwork/a640_pm4/out/kernel_ibs_0406.txt').read()
names = re.findall(r'static const uint32_t (\w+)\[\]', gen)
chk(names == ['a640_gmem_s17_ctrl_bin0_ib','a640_gmem_s17_rc3_64_ib','a640_gmem_s17_full64_lrz2_ib','a640_gmem_s17_full64_lrz0_ib'], f'4 Stage17 arrays {names}')
def vals_of(text, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', text, re.S)
    return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))] if m else []
cases = [
    ('a640_gmem_s17_ctrl_bin0_ib',     0x11D00000, 0x11D04000, 0, 0, 235),
    ('a640_gmem_s17_rc3_64_ib',        0x11D08000, 0x11D0C000, 0x402, 0, 235),
    ('a640_gmem_s17_full64_lrz2_ib',   0x11D10000, 0x11D14000, 0x402, 0x02000402, 243),
    ('a640_gmem_s17_full64_lrz0_ib',   0x11D18000, 0x11D1C000, 0x402, 0x00000402, 243),
]
for name, src, dst, rc3, cntl, n in cases:
    gv = vals_of(gen, name); pv = vals_of(p0406, name)
    chk(gv == pv and len(gv) == n, f'{name}: post0406 matches generator ({len(gv)} dwords == {n})')
    # RB_RESOLVE_SYSTEM_BUFFER_INFO block: [0x1800, base_lo, base_hi, pitch_raw]
    i_src = next((i for i in range(len(gv)-3) if gv[i:i+4] == [0x1800, src, 0, 4]), -1)
    i_dst = next((i for i in range(len(gv)-3) if gv[i:i+4] == [0x1800, dst, 0, 4]), -1)
    chk(i_src > 0 and i_dst > i_src, f'{name}: IB uses src={src:#x} then dst={dst:#x} with pitch_raw=4 (LOAD idx {i_src}, STORE idx {i_dst})')
    chk(rc3 in gv, f'{name}: expected RC3 value present')
    # count register payloads by exact immediate values in expected slots (header 0x4088d301/0x4888d301 etc)
    r3_vals = [gv[i+1] for i in range(len(gv)-1) if (gv[i] & 0xffff) == 0xd301 and ((gv[i] >> 28) & 0xf) == 4]
    c_vals = [gv[i+1] for i in range(len(gv)-1) if (gv[i] & 0xffff) == 0xa101 and ((gv[i] >> 28) & 0xf) == 4]
    chk(r3_vals == [rc3, rc3], f'{name}: RC3 reg writes {[hex(x) for x in r3_vals]} == {[hex(rc3)]*2}')
    if cntl:
        b_vals = [gv[i+1] for i in range(len(gv)-1) if (gv[i] & 0xffff) == 0x0001 and ((gv[i] >> 28) & 0xf) == 4 and ((gv[i]>>8)&0x3ffff) == 0x8800]
        chk(c_vals == [cntl, cntl] and b_vals == [cntl, cntl], f'{name}: GRAS_SC/RB_CNTL {[hex(x) for x in c_vals]} / {[hex(x) for x in b_vals]} == {[hex(cntl)]*2}')
    else:
        chk(c_vals == [], f'{name}: no GRAS_SC_BIN_CNTL in control')
for needle in ['A640_SMOKE_S17_SRC0_OFF\t0x1D00000ULL', 'A640_SMOKE_S17_DST3_OFF\t0x1D1C000ULL',
               'a640_gmem_s17_ctrl_bin0_ib', 'a640_gmem_s17_full64_lrz0_ib',
               'tag=%s', 'A640SMOKE: map cs%d', 'A640SMOKE: cs%d']:
    chk(needle in p0406, f'post0406 contains {needle}')
# block table constants vs array order
blk = p0406[p0406.index('Stage 17 cs85-cs88'):p0406.index('static void\ngpu_thread', p0406.index('Stage 17 cs85-cs88'))]
order = [x for i, x in enumerate(re.findall(r'a640_gmem_s17_\w+_ib', blk)) if i % 2 == 0]
chk(order == [c[0] for c in cases], f'block case array order matches {order}')
chk(all(f'A640_SMOKE_S17_SRC{i}_OFF' in blk and f'A640_SMOKE_S17_DST{i}_OFF' in blk for i in range(4)), 'block references S17 offset macros')
chk('cs%d' in blk and '85 + (int)ci' in blk, 'block logs cs85..cs88')
print('ERRORS', len(ERR))
sys.exit(1 if ERR else 0)
