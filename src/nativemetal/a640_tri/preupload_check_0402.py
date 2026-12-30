#!/usr/bin/env python3
import ast, hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0401 = open(os.path.join(base, 'post0401_sweet_gpu.c'), encoding='utf-8').read()
p0402 = open(os.path.join(base, 'post0402_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0402-sweet-gpu-a640-gmem-clear-store-smoke.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
ptxt = patch.decode('utf-8')
mat = open(os.path.join(base, '0402_stage13_materialize.sh'), 'rb').read()
import hashlib as _h
chk(len(mat) == 2557, f'materializer size {len(mat)} == 2557')
chk(_h.sha256(mat).hexdigest() == 'b6bf09b837a44c7e72235a89ef3911fa81695685bad9a6da5097eb9b7acae93d', 'materializer sha256 matches')
chk(len(p0402.encode()) == 822427, f'post0402 size {len(p0402.encode())} == 822427')
import hashlib as _h; chk(len(mat) == 2557, f'materializer size {len(mat)} == 2557'); chk(_h.sha256(p0402.encode()).hexdigest() == '4edc07224d34533ed04efc56f2cd2ca6db5911cb8ace82229b26c42d8a59b521', 'post0402 sha256 matches')
chk(len(patch) == 4901, f'patch size {len(patch)} == 4901')
chk(hashlib.sha256(patch).hexdigest() == '13cb9758a77c38388cf08ad73ab00e40601104e559d6fd619bd76e52715ce4e1', 'patch sha256 matches')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
lines = ptxt.splitlines()
hunks = [i for i, l in enumerate(lines) if l.startswith('@@ ')]
chk(len(hunks) == 2, f'patch has 2 hunks (got {len(hunks)})')
minus = [l for l in lines if l.startswith('-') and not l.startswith('---')]
plus = [l for l in lines if l.startswith('+') and not l.startswith('+++')]
chk(len(minus) == 0, f'patch pure addition, removed lines={len(minus)}')
chk(len(plus) == 64, f'patch adds 64 lines (got {len(plus)})')
old = p0401.split('\n'); out = []; pos = 0
for hi in hunks:
    h = lines[hi]
    m = re.match(r'@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@', h); assert m, h
    os_, oc = int(m.group(1)), int(m.group(2) or 1); idx = os_ - 1
    chk(idx >= pos, 'hunk order valid'); out.extend(old[pos:idx]); pos = idx
    seen_old = 0; j = hi + 1
    while j < len(lines):
        l = lines[j]
        if l.startswith('@@ ') or l.startswith('diff --git'): break
        if l.startswith(' '):
            chk(pos < len(old) and old[pos] == l[1:], f'context matches at old {pos+1}')
            out.append(old[pos]); pos += 1; seen_old += 1
        elif l.startswith('+'): out.append(l[1:])
        elif l.startswith('-'): pos += 1; seen_old += 1
        elif l == '': pass
        else: chk(False, f'unexpected diff line {l[:50]!r}')
        j += 1
    chk(seen_old == oc, f'hunk old count {seen_old} == {oc}')
out.extend(old[pos:])
chk('\n'.join(out) == p0402, 'patch applies byte-identical to post0402')
chk(p0401.count('a640_gmem_clear_store_ib') == 0, 'post0401 has no gmem clear/store IB')
chk(p0402.count('static const uint32_t a640_gmem_clear_store_ib[]') == 1, 'a640_gmem_clear_store_ib defined once')
chk(p0402.index('static const uint32_t a640_gmem_clear_store_ib[]') < p0402.index('static void\na640_smoke_run(void)'), 'gmem IB injected before smoke run')
chk(p0401.count('A640SMOKE: cs76 ') == 0, 'post0401 has no cs76')
chk(p0402.count('A640SMOKE: cs76 ') == 1, 'cs76 log anchor exactly once')
m = re.search(r'static const uint32_t a640_gmem_clear_store_ib\[\] = \{(.*?)\};', p0402, re.S)
arr = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
src_ib = open('/home/user/nmwork/a640_pm4/out/a640_gmem_clear_store_kernel.c').read()
arr_src = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', src_ib)]
chk(arr == arr_src, 'kernel gmem IB matches kernel-layout generator output dword-for-dword')
chk(len(arr) == 225, f'gmem clear/store IB 225 dwords (got {len(arr)})')
# Parse PM4 packets to verify resolve sequence
pkts = []; i = 0
while i < len(arr):
    w = arr[i]; t = w >> 28
    if t == 4:
        cnt = w & 0x7f; reg = (w >> 8) & 0x3ffff
        vals = arr[i+1:i+1+cnt]; pkts.append((i, 4, reg, cnt, vals)); i += 1 + cnt
    elif t == 7:
        cnt = w & 0x7fff; op = (w >> 16) & 0x7f
        vals = arr[i+1:i+1+cnt]; pkts.append((i, 7, op, cnt, vals)); i += 1 + cnt
    else:
        pkts.append((i, t, 0, 0, [])); i += 1
def regs(reg): return [p for p in pkts if p[1] == 4 and p[2] == reg]
def evs(ev): return [p for p in pkts if p[1] == 7 and p[2] == 70 and p[3] in (0,1,4) and p[4] and p[4][0] == ev]
chk(len(evs(0x1e)) == 2, 'CCU_RESOLVE(0x1e) emitted twice')
chk(len(evs(0x1a)) == 2, 'PC_CCU_RESOLVE_TS(0x1a) emitted twice')
chk(len(evs(0x04)) == 2, 'CACHE_FLUSH_TS(0x04) emitted after both resolves')
ccu = regs(0x8e07)
chk([p[4][0] for p in ccu] == [0x10000000, 0x7c400000, 0x10000000], 'RB_CCU_CNTL order sysmem init -> gmem -> sysmem')
op = regs(0x88e3)
chk([p[4][0] for p in op] == [0xf2, 0], f'RB_RESOLVE_OPERATION clear 0xf2 then store 0 got {[hex(p[4][0]) for p in op]}')
gb = regs(0x88d6)
chk(len(gb) == 2 and all(p[4][0] == 0 for p in gb), 'RB_RESOLVE_GMEM_BUFFER_BASE uses relative offset 0 (twice)')
cc = regs(0x88df)
chk(len(cc) == 1 and cc[0][3] == 4 and cc[0][4] == [0x44332211,0,0,0], 'RB_RESOLVE_CLEAR_COLOR_DW0..3 = 0x44332211,0,0,0')
si = [p for p in regs(0x88d7) if p[3] == 4]
chk(len(si) == 1 and si[0][4] == [0x1800, 0x11c10000, 0, 4], f'SYSTEM_BUFFER_INFO/BASE/PITCH block expected got {si[0][4] if si else None}')
sf = regs(0x88dc)
chk(len(sf) == 1 and sf[0][3] == 3 and sf[0][4] == [0,0,0], 'SYSTEM_FLAG_BUFFER_BASE 3 zero dwords')
coords = regs(0x88de) if False else regs(0x88d1)
chk(len(coords) == 2 and all(p[3] == 2 and p[4] == [0, 0x003f003f] for p in coords), 'RB_RESOLVE_CNTL_1/2 = 0..63 twice')
# log specifier counts
pos = p0402.index('A640SMOKE: cs76 ')
q = p0402.rfind('a6_log(', 0, pos); i = p0402.index('"', q); j = i + 1
while True:
    if p0402[j] == '\\': j += 2; continue
    if p0402[j] == '"': break
    j += 1
fmt = ast.literal_eval(p0402[i:j+1])
k = j + 1
while p0402[k] != ',': k += 1
k += 1; depth = 0; instr = False; esc = False; args = []; cur = ''
while k < len(p0402):
    ch = p0402[k]
    if instr:
        cur += ch
        if esc: esc = False
        elif ch == '\\': esc = True
        elif ch == '"': instr = False
    else:
        if ch == '"': instr = True; cur += ch
        elif ch in '([': depth += 1; cur += ch
        elif ch in ')]':
            if ch == ')' and depth == 0:
                if cur.strip(): args.append(cur.strip())
                break
            depth -= 1; cur += ch
        elif ch == ',' and depth == 0: args.append(cur.strip()); cur = ''
        else: cur += ch
    k += 1
specs = re.findall(r'%[-#0-9.*]*[diuxXpfsc]', fmt.replace('%%', ''))
chk(len(specs) == len(args), f'cs76 format specs {len(specs)} == args {len(args)}')
chk('Stage13' in fmt and '\\n' not in fmt, 'cs76 log description sane')
with tempfile.TemporaryDirectory() as td:
    pdir = os.path.join(td, 'xnu', 'patches-26'); os.makedirs(pdir)
    shutil.copy(os.path.join(base, '0402_stage13_materialize.sh'), os.path.join(pdir, '0402_stage13_materialize.sh'))
    r = subprocess.run(['sh', os.path.join(pdir, '0402_stage13_materialize.sh')], capture_output=True, text=True)
    chk(r.returncode == 0, f'materializer exit 0 (stderr={r.stderr[:100]!r})')
    outp = os.path.join(pdir, patch_name)
    chk(os.path.exists(outp) and open(outp, 'rb').read() == patch, 'materializer reproduces byte-identical patch')
print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print(' -', e)
    sys.exit(1)
print('ALL_STAGE13_PREUPLOAD_CHECKS_OK')
