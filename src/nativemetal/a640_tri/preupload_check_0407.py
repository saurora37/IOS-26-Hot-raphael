#!/usr/bin/env python3
"""Stage 18 (0407) preupload checks: A640 GMEM render-to-texture triangle IB/block/patch replay."""
import hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0406 = open(os.path.join(base, 'post0406_sweet_gpu.c'), encoding='utf-8').read()
p0407 = open(os.path.join(base, 'post0407_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0407-sweet-gpu-a640-gmem-rt-triangle-stage18.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
mat = open(os.path.join(base, '0407_stage18_materialize.sh'), 'rb').read()
chk(len(patch) == 12719, f'patch size {len(patch)} == 12719')
chk(hashlib.sha256(patch).hexdigest() == '3bececccad3cc8e6fa3eff30c9be7b3767035ce092ba5ef64bf55481715964f5', 'patch sha256 matches')
chk(len(p0407.encode()) == 871230, f'post0407 size {len(p0407.encode())} == 871230')
chk(hashlib.sha256(p0407.encode()).hexdigest() == 'a260fafdd1c260b9931e611ef4b0b790c03bbe76113abf6c463854007b23c523', 'post0407 sha256 matches')
chk(patch.decode().startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
td = tempfile.mkdtemp(); shutil.copy(os.path.join(base, 'post0406_sweet_gpu.c'), os.path.join(td, 'sweet_gpu.c'))
r = subprocess.run(['patch', '-s', os.path.join(td, 'sweet_gpu.c'), '-i', os.path.join(base, patch_name)], capture_output=True, text=True)
chk(r.returncode == 0 and open(os.path.join(td, 'sweet_gpu.c'), encoding='utf-8').read() == p0407, 'patch applies byte-identical to post0406 -> post0407')
shutil.rmtree(td)
gen = open('/home/user/nmwork/a640_pm4/out/kernel_ibs_0407.txt').read()
names = re.findall(r'static const uint32_t (\w+)\[\]', gen)
chk(names == ['a640_gmem_s18_tri_ib'], f'1 Stage18 array {names}')
def vals_of(text, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', text, re.S)
    return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))] if m else []
gv = vals_of(gen, 'a640_gmem_s18_tri_ib'); pv = vals_of(p0407, 'a640_gmem_s18_tri_ib')
chk(gv == pv and len(gv) == 752, f'array matches generator ({len(gv)} dwords == 752)')
# Parse PM4 packets.
pk = []; i = 0
while i < len(gv):
    h = gv[i]; t = h >> 28
    if t == 4:
        c = h & 0x7f; pk.append((i, 'reg', (h >> 8) & 0x3ffff, gv[i+1:i+1+c])); i += 1 + c
    elif t == 7:
        c = h & 0x3fff; pk.append((i, 'p7', (h >> 16) & 0x7f, gv[i+1:i+1+c])); i += 1 + c
    else:
        chk(False, f'bad packet at {i:#x}'); break
chk(i == len(gv), 'all dwords parsed as pkt4/pkt7')
def reg_vals(reg): return [(p[0], p[3]) for p in pk if p[1] == 'reg' and p[2] == reg]
chk([x[1] for x in reg_vals(0x80a1)] == [[0x02000402]]*3, 'GRAS_SC_BIN_CNTL 64x64 fullbin lrz2 x3')
chk([x[1] for x in reg_vals(0x8800)] == [[0x02000402]]*3, 'RB_CNTL 64x64 fullbin lrz2 x3')
chk([x[1] for x in reg_vals(0x88d3)] == [[0x402]]*3, 'RB_RESOLVE_CNTL_3 0x402 x3')
chk([x[1] for x in reg_vals(0x8825)] == [[0x11d24000, 0]], 'RB_MRT_BASE -> dst 0x11d24000')
chk([x[1] for x in reg_vals(0x8827)] == [[0x4000]], 'RB_MRT_BASE_GMEM -> 0x4000')
chk([x[1] for x in reg_vals(0x8e07)] == [[0x10000000], [0x10000000], [0x7c400000], [0x10000000]], 'RB_CCU_CNTL sysmem -> gmem -> sysmem')
markers = [(p[0], p[3]) for p in pk if p[1] == 'p7' and p[2] == 0x65]
chk(markers == [(143, [0x1]), (638, [0x14]), (686, [0x16]), (730, [0x7])], f'CP_SET_MARKER sequence {markers}')
draws = [p for p in pk if p[1] == 'p7' and p[2] == 0x38]
chk(len(draws) == 1 and draws[0][3] == [0x184, 1, 3], 'exactly one CP_DRAW_INDX_2 (0x184, 1, 3)')
ccu_ev = [p[0] for p in pk if p[1] == 'p7' and p[2] == 0x46 and p[3] and p[3][0] == 0x1e]
chk(len(ccu_ev) == 2, '2 CCU_RESOLVE events (LOAD + STORE)')
sysbuf = [gv[j:j+4] for j in range(len(gv)-3) if gv[j] == 0x1800]
chk(sysbuf == [[0x1800, 0x11d20000, 0, 4], [0x1800, 0x11d24000, 0, 4]], f'sysbuf src/dst {sysbuf}')
chk(638 < ccu_ev[0] < draws[0][0] < 686 < ccu_ev[1] < 730 < len(gv), 'order: marker start->LOAD->DRAW->marker resolve->STORE->marker end')
for needle in ['A640_SMOKE_S18_SRC_OFF\t0x1D20000ULL', 'A640_SMOKE_S18_DST_OFF\t0x1D24000ULL',
               'a640_gmem_s18_tri_ib', 'tag=gmem_rt_tri', 'A640SMOKE: cs89', 'A640SMOKE: map cs89',
               '0xFF000000u | (y << 16) | (x << 8) | 0x5Au', 'green >= 400 && green <= 1400']:
    chk(needle in p0407, f'post0407 contains {needle}')
blk = p0407[p0407.index('Stage 18 cs89'):p0407.index('static void\ngpu_thread', p0407.index('Stage 18 cs89'))]
chk('A640_SMOKE_S18_SRC_OFF' in blk and 'A640_SMOKE_S18_DST_OFF' in blk, 'block references S18 offsets')
chk('a640_gmem_s18_tri_ib' in blk and 'sizeof(a640_gmem_s18_tri_ib)' in blk, 'block submits Stage18 IB')
print('ERRORS', len(ERR))
sys.exit(1 if ERR else 0)
