#!/usr/bin/env python3
import ast, hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0402 = open(os.path.join(base, 'post0402_sweet_gpu.c'), encoding='utf-8').read()
p0403 = open(os.path.join(base, 'post0403_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0403-sweet-gpu-a640-gmem-load-store-smoke.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
ptxt = patch.decode('utf-8')
mat = open(os.path.join(base, '0403_stage14_materialize.sh'), 'rb').read()
chk(len(mat) == 2648, f'materializer size {len(mat)} == 2648')
chk(hashlib.sha256(mat).hexdigest() == 'd36506deed2ec538bec7effe8dd895a7b7ee6ea734d9228f5c5cdcf61f8ec0fd', 'materializer sha256 matches')
chk(len(p0403.encode()) == 827361, f'post0403 size {len(p0403.encode())} == 827361')
chk(hashlib.sha256(p0403.encode()).hexdigest() == 'e18a73c8973ac00982bf0f3b039bec3b061ac157db3b710d383f78022e3fca15', 'post0403 sha256 matches')
chk(len(patch) == 5195, f'patch size {len(patch)} == 5195')
chk(hashlib.sha256(patch).hexdigest() == '01cf1630a18e63302f810e2ec4c5ddcd71fe8efc2c8c8c0caaae95ac1c0c1908', 'patch sha256 matches')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
lines = ptxt.splitlines()
hunks = [i for i, l in enumerate(lines) if l.startswith('@@ ')]
chk(len(hunks) == 2, f'patch has 2 hunks (got {len(hunks)})')
minus = [l for l in lines if l.startswith('-') and not l.startswith('---')]
plus = [l for l in lines if l.startswith('+') and not l.startswith('+++')]
chk(len(minus) == 0, f'patch pure addition, removed lines={len(minus)}')
chk(len(plus) == 70, f'patch adds 70 lines (got {len(plus)})')
old = p0402.split('\n'); out = []; pos = 0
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
chk('\n'.join(out) == p0403, 'patch applies byte-identical to post0403')
chk(p0402.count('a640_gmem_load_store_ib') == 0, 'post0402 has no gmem load/store IB')
chk(p0403.count('static const uint32_t a640_gmem_load_store_ib[]') == 1, 'a640_gmem_load_store_ib defined once')
chk(p0403.index('static const uint32_t a640_gmem_load_store_ib[]') < p0403.index('static void\na640_smoke_run(void)'), 'load/store IB injected before smoke run')
chk(p0402.count('A640SMOKE: cs77 ') == 0, 'post0402 has no cs77')
chk(p0403.count('A640SMOKE: cs77 ') == 1, 'cs77 log anchor exactly once')
m = re.search(r'static const uint32_t a640_gmem_load_store_ib\[\] = \{(.*?)\};', p0403, re.S)
arr = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
src_ib = open('/home/user/nmwork/a640_pm4/out/a640_gmem_load_store_kernel.c').read()
arr_src = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', src_ib)]
chk(arr == arr_src, 'kernel load/store IB matches kernel-layout generator output dword-for-dword')
chk(len(arr) == 227, f'gmem load/store IB 227 dwords (got {len(arr)})')
# Parse PM4 packets to verify load/store resolve sequence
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
chk([p[4][0] for p in op] == [3, 0], f'RB_RESOLVE_OPERATION LOAD=3 then STORE=0 got {[hex(p[4][0]) for p in op]}')
gb = regs(0x88d6)
chk(len(gb) == 2 and all(p[4][0] == 0x4000 for p in gb), 'RB_RESOLVE_GMEM_BUFFER_BASE uses non-zero offset 0x4000 (twice)')
si = [p for p in regs(0x88d7) if p[3] == 4]
chk(len(si) == 2 and si[0][4] == [0x1800, 0x11c00000, 0, 4] and si[1][4] == [0x1800, 0x11c10000, 0, 4], f'SYSTEM_BUFFER_INFO src/dst blocks expected got {[p[4] for p in si]}')
sf = regs(0x88dc)
chk(len(sf) == 2 and all(p[3] == 3 and p[4] == [0,0,0] for p in sf), 'SYSTEM_FLAG_BUFFER_BASE 3 zero dwords (twice)')
coords = regs(0x88d1)
chk(len(coords) == 2 and all(p[3] == 2 and p[4] == [0, 0x003f003f] for p in coords), 'RB_RESOLVE_CNTL_1/2 = 0..63 twice')
chk(len(regs(0x88df)) == 0, 'no CLEAR_COLOR in load/store IB')
# log specifier counts
pos = p0403.index('A640SMOKE: cs77 ')
q = p0403.rfind('a6_log(', 0, pos); i = p0403.index('"', q); j = i + 1
while True:
    if p0403[j] == '\\': j += 2; continue
    if p0403[j] == '"': break
    j += 1
fmt = ast.literal_eval(p0403[i:j+1])
k = j + 1
while p0403[k] != ',': k += 1
k += 1; depth = 0; instr = False; esc = False; args = []; cur = ''
while k < len(p0403):
    ch = p0403[k]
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
chk(len(specs) == len(args), f'cs77 format specs {len(specs)} == args {len(args)}')
chk('Stage14' in fmt and '\\n' not in fmt, 'cs77 log description sane')
with tempfile.TemporaryDirectory() as td:
    pdir = os.path.join(td, 'xnu', 'patches-26'); os.makedirs(pdir)
    shutil.copy(os.path.join(base, '0403_stage14_materialize.sh'), os.path.join(pdir, '0403_stage14_materialize.sh'))
    r = subprocess.run(['sh', os.path.join(pdir, '0403_stage14_materialize.sh')], capture_output=True, text=True)
    chk(r.returncode == 0, f'materializer exit 0 (stderr={r.stderr[:100]!r})')
    outp = os.path.join(pdir, patch_name)
    chk(os.path.exists(outp) and open(outp, 'rb').read() == patch, 'materializer reproduces byte-identical patch')
print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print(' -', e)
    sys.exit(1)
print('ALL_STAGE14_PREUPLOAD_CHECKS_OK')