#!/usr/bin/env python3
"""Stage 19 (0408) preupload checks: A640 GMEM 4x MSAA render-to-texture IB/block/patch replay."""
import base64, gzip, hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0407 = open(os.path.join(base, 'post0407_sweet_gpu.c'), encoding='utf-8').read()
p0408 = open(os.path.join(base, 'post0408_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0408-sweet-gpu-a640-gmem-msaa4-rt-triangle-stage19.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
mat = open(os.path.join(base, '0408_stage19_materialize.sh'), encoding='utf-8').read()
chk(len(patch) == 12877, f'patch size {len(patch)} == 12877')
chk(hashlib.sha256(patch).hexdigest() == 'd240c5bb781bb8d56540f275db39607d71b90aa2d77ae3a59b2766a9c4a43491', 'patch sha256 matches')
chk(len(p0408.encode()) == 883385, f'post0408 size {len(p0408.encode())} == 883385')
chk(hashlib.sha256(p0408.encode()).hexdigest() == 'cc465c178bb095312a688bf38037b4e419777bbde6086b9b0fe3bfc326248c57', 'post0408 sha256 matches')
chk(patch.decode().startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
# materializer embedded payload must decode to the exact patch
m = re.search(r'data = """\\\n(.*?)"""', mat, re.S)
chk(m is not None, 'materializer has embedded payload')
if m:
    embedded = gzip.decompress(base64.b64decode(''.join(m.group(1).split())))
    chk(embedded == patch, 'materializer payload decodes byte-identical to patch')
td = tempfile.mkdtemp(); shutil.copy(os.path.join(base, 'post0407_sweet_gpu.c'), os.path.join(td, 'sweet_gpu.c'))
r = subprocess.run(['patch', '-s', os.path.join(td, 'sweet_gpu.c'), '-i', os.path.join(base, patch_name)], capture_output=True, text=True)
chk(r.returncode == 0 and open(os.path.join(td, 'sweet_gpu.c'), encoding='utf-8').read() == p0408, 'patch applies byte-identical to post0407 -> post0408')
shutil.rmtree(td)
gen = open('/home/user/nmwork/a640_pm4/out/kernel_ibs_0408.txt').read()
names = re.findall(r'static const uint32_t (\w+)\[\]', gen)
chk(names == ['a640_gmem_s19_msaa4_ib'], f'1 Stage19 array {names}')
def vals_of(text, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\n\};', text, re.S)
    return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))] if m else []
gv = vals_of(gen, 'a640_gmem_s19_msaa4_ib'); pv = vals_of(p0408, 'a640_gmem_s19_msaa4_ib')
chk(gv == pv and len(gv) == 760, f'array matches generator ({len(gv)} dwords == 760)')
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
chk([x[1] for x in reg_vals(0x8825)] == [[0x11d28000, 0]], 'RB_MRT_BASE -> dst 0x11d28000')
chk([x[1] for x in reg_vals(0x8827)] == [[0x4000]], 'RB_MRT_BASE_GMEM -> 0x4000')
chk([x[1] for x in reg_vals(0x80a2)] == [[2]], 'GRAS_SC_RAS_MSAA_CNTL samples=FOUR')
chk([x[1] for x in reg_vals(0x80a3)] == [[2]], 'GRAS_SC_DEST_MSAA_CNTL samples=FOUR, disable=0')
chk([x[1] for x in reg_vals(0x8802)] == [[2]], 'RB_RAS_MSAA_CNTL samples=FOUR')
chk([x[1] for x in reg_vals(0x8803)] == [[2]], 'RB_DEST_MSAA_CNTL samples=FOUR, disable=0')
b300 = [v for _, v in reg_vals(0xb300)]; b301 = [v for _, v in reg_vals(0xb301)]
chk(b300[-1] == [2] and b301[-1] == [2], 'TPL1 RAS/DEST MSAA_CNTL samples=FOUR before draw')
chk([x[1] for x in reg_vals(0x80a4)] == [[0]], 'GRAS_SC_MSAA_SAMPLE_POS_CNTL default')
chk([x[1] for x in reg_vals(0x8804)] == [[0]], 'RB_MSAA_SAMPLE_POS_CNTL default')
chk([x[1] for x in reg_vals(0xb304)] == [[0]], 'TPL1_MSAA_SAMPLE_POS_CNTL default')
chk([x[1] for x in reg_vals(0x88d5)] == [[0x10], [0x10]], 'RB_RESOLVE_GMEM_BUFFER_INFO samples=FOUR (CLEAR+STORE)')
chk([x[1] for x in reg_vals(0x88d7)][0] == [0x1800], 'CLEAR system buffer info MSAA_ONE RGBA8')
chk([x[1] for x in reg_vals(0x88d7)][1] == [0x1800, 0x11d28000, 0, 4], 'STORE system buffer info dst 1x RGBA8')
chk([x[1] for x in reg_vals(0x88e3)] == [[0xf2], [0x0]], 'CLEAR operation 0xf2 then STORE 0x0')
chk([x[1] for x in reg_vals(0x88d6)] == [[0x4000], [0x4000]], 'GMEM base 0x4000 for CLEAR+STORE')
chk([x[1] for x in reg_vals(0x88df)] == [[0xFF000000, 0, 0, 0]], 'CLEAR color DW0..3 = 0xFF000000')
chk([x[1] for x in reg_vals(0x8e07)] == [[0x10000000], [0x10000000], [0x7c400000], [0x10000000]], 'RB_CCU_CNTL sysmem -> gmem -> sysmem')
markers = [(p[0], p[3]) for p in pk if p[1] == 'p7' and p[2] == 0x65]
chk(markers == [(143, [0x1]), (648, [0x14]), (694, [0x16]), (738, [0x7])], f'CP_SET_MARKER sequence {markers}')
draws = [p for p in pk if p[1] == 'p7' and p[2] == 0x38]
chk(len(draws) == 1 and draws[0][3] == [0x184, 1, 3], 'exactly one CP_DRAW_INDX_2 (0x184, 1, 3)')
ccu_ev = [p[0] for p in pk if p[1] == 'p7' and p[2] == 0x46 and p[3] and p[3][0] == 0x1e]
chk(len(ccu_ev) == 2, '2 CCU_RESOLVE events (CLEAR + STORE)')
chk(648 < ccu_ev[0] < draws[0][0] < 694 < ccu_ev[1] < 738 < len(gv), 'order: marker start->CLEAR->DRAW->marker resolve->STORE->marker end')
chk('src' not in p0408[p0408.index('Stage 19 cs90'):p0408.index('static void\ngpu_thread', p0408.index('Stage 19 cs90'))], 'Stage19 block does not touch Stage18 src buffer')
for needle in ['A640_SMOKE_S19_DST_OFF\t0x1D28000ULL', 'a640_gmem_s19_msaa4_ib', 'tag=gmem_msaa4_tri',
               'A640SMOKE: cs90', 'A640SMOKE: map cs90', '0xFF000000u', '0xFF00FF00u',
               'v & 0xFFFF00FFu', 'partial >= 16', 'green >= 200 && green < 880']:
    chk(needle in p0408, f'post0408 contains {needle}')
blk = p0408[p0408.index('Stage 19 cs90'):p0408.index('static void\ngpu_thread', p0408.index('Stage 19 cs90'))]
chk('A640_SMOKE_S19_DST_OFF' in blk, 'block references S19 dst offset')
chk('a640_gmem_s19_msaa4_ib' in blk and 'sizeof(a640_gmem_s19_msaa4_ib)' in blk, 'block submits Stage19 IB')
print('ERRORS', len(ERR))
sys.exit(1 if ERR else 0)
