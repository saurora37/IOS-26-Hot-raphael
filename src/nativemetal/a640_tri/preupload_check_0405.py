#!/usr/bin/env python3
"""Stage 16 (0405) preupload integrity checks: arrays, CNTL3/full-bin regs, patch/materializer, byte-identical patch replay."""
import hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0404 = open(os.path.join(base, 'post0404_sweet_gpu.c'), encoding='utf-8').read()
p0405 = open(os.path.join(base, 'post0405_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0405-sweet-gpu-a640-gmem-resolve-bin-stage16.patch'
patch = open(os.path.join(base, patch_name), 'rb').read(); ptxt = patch.decode()
mat = open(os.path.join(base, '0405_stage16_materialize.sh'), 'rb').read()
chk(len(mat) == 4655, f'materializer size {len(mat)} == 4655')
chk(hashlib.sha256(mat).hexdigest() == '311b7bd87e60f8b2ca216e9da9eb8a05f6ed0e0c2c05b21e19ad0fa91af35af9', 'materializer sha256 matches')
chk(len(p0405.encode()) == 846913, f'post0405 size {len(p0405.encode())} == 846913')
chk(hashlib.sha256(p0405.encode()).hexdigest() == '4a5bd05a5fa61b388337d5eb5639aa36f3b0015903d2a66b7d82369f0382838c', 'post0405 sha256 matches')
chk(len(patch) == 24522, f'patch size {len(patch)} == 24522')
chk(hashlib.sha256(patch).hexdigest() == 'b6248dc32ac26e9ba17a73f7054d2908e156749a9af70795096c64def13c294b', 'patch sha256 matches')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
td = tempfile.mkdtemp(); shutil.copy(os.path.join(base, 'post0404_sweet_gpu.c'), os.path.join(td, 'sweet_gpu.c'))
r = subprocess.run(['patch', '-s', os.path.join(td, 'sweet_gpu.c'), '-i', os.path.join(base, patch_name)], capture_output=True, text=True)
chk(r.returncode == 0 and open(os.path.join(td, 'sweet_gpu.c'), encoding='utf-8').read() == p0405, 'patch applies byte-identical to post0404 -> post0405')
shutil.rmtree(td)
gen = open('/home/user/nmwork/a640_pm4/out/kernel_ibs_0405.txt').read()
names = re.findall(r'static const uint32_t (\w+)\[\]', gen)
for name in names:
    gm = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', gen, re.S)
    pm = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', p0405, re.S)
    gv = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', gm.group(1))]
    pv = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', pm.group(1))] if pm else []
    chk(gv == pv and len(gv) > 0, f'{name}: post0405 matches generator ({len(gv)} dwords)')
# headers include parity bits; decode reg bits 8..25 only
def reg_of(h): return (h >> 8) & 0x3ffff
def vals_of(name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', p0405, re.S)
    return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
for name, rc3, cntl in [('a640_gmem_load_store_ib', 0, None), ('a640_gmem_ls_fresh_o4000_ib', 0, None),
                        ('a640_gmem_ls_bin64_c3_o4000_ib', 0x402, None),
                        ('a640_gmem_ls_bin64_full_o4000_ib', 0x402, 0x02000402),
                        ('a640_gmem_ls_bin32x16_full_o4000_ib', 0x101, 0x02000101)]:
    v = vals_of(name); seen = {0x88d3: [], 0x80a1: [], 0x8800: []}
    for i in range(len(v) - 1):
        if 0x40000000 <= v[i] < 0x50000000 and reg_of(v[i]) in seen:
            seen[reg_of(v[i])].append(v[i + 1])
    ok = seen[0x88d3] == [rc3, rc3]
    if cntl is None: ok = ok and not seen[0x80a1] and not seen[0x8800]
    else: ok = ok and seen[0x80a1] == [cntl, cntl] and seen[0x8800] == [cntl, cntl]
    chk(ok, f'{name}: RC3={hex(rc3)} full={cntl} ({seen})')
for bad in ['"base_bin0"', '"bin64_rc3only"', '"bin64_full"', '"bin32x16_full"', 'tag=%s', 'A640SMOKE: map cs%d', 'A640SMOKE: cs%d']:
    chk(bad in p0405, f'post0405 contains {bad}')
print('ERRORS', len(ERR))
sys.exit(1 if ERR else 0)
