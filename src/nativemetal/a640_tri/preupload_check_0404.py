#!/usr/bin/env python3
import ast, hashlib, os, re, shutil, subprocess, sys, tempfile
ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)
base = '/home/user/nmwork/kpatch'
p0403 = open(os.path.join(base, 'post0403_sweet_gpu.c'), encoding='utf-8').read()
p0404 = open(os.path.join(base, 'post0404_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0404-sweet-gpu-a640-gmem-load-store-stage15.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
ptxt = patch.decode('utf-8')
mat = open(os.path.join(base, '0404_stage15_materialize.sh'), 'rb').read()
chk(len(mat) == 4442, f'materializer size {len(mat)} == 4442')
chk(hashlib.sha256(mat).hexdigest() == '81626dddd500088bc2931b337d5d09135132e2b2b891c6b72d6d3a9e31141d47', 'materializer sha256 matches')
chk(len(p0404.encode()) == 838714, f'post0404 size {len(p0404.encode())} == 838714')
chk(hashlib.sha256(p0404.encode()).hexdigest() == '684d10c2e1563832a41ea80c3e7886197b0de4fd8af2f85eca188bf69c1156a3', 'post0404 sha256 matches')
chk(len(patch) == 18559, f'patch size {len(patch)} == 18559')
chk(hashlib.sha256(patch).hexdigest() == 'd9c3a4035f61b0f0d720b0ed8a5000674502aa2f6a22bd2267ae8b701b9fa09a', 'patch sha256 matches')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
lines = ptxt.splitlines()
hunks = [i for i, l in enumerate(lines) if l.startswith('@@ ')]
chk(len(hunks) == 3, f'patch has 3 hunks (got {len(hunks)})')
old = p0403.split('\n'); out = []; pos = 0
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
chk('\n'.join(out) == p0404, 'patch applies byte-identical to post0404')
# arrays match generator output
gen = open('/home/user/nmwork/a640_pm4/out/kernel_ibs_0404.txt').read()
for name in ['a640_gmem_load_store_ib','a640_gmem_ls_fresh_o0_ib','a640_gmem_ls_fresh_o4000_ib','a640_gmem_clear_store_o4000_ib']:
    def arr(src):
        m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\};', src, re.S); assert m, name
        return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
    a = arr(p0404); b = arr(gen)
    chk(a == b and len(a) > 0, f'{name} matches generated ({len(a)} dwords)')
    # parse pm4
    pkts = []; i = 0
    while i < len(a):
        w = a[i]; t = w >> 28
        if t == 4:
            cnt = w & 0x7f; reg = (w >> 8) & 0x3ffff
            vals = a[i+1:i+1+cnt]; pkts.append((4, reg, cnt, vals)); i += 1 + cnt
        elif t == 7:
            cnt = w & 0x7fff; op = (w >> 16) & 0x7f
            vals = a[i+1:i+1+cnt]; pkts.append((7, op, cnt, vals)); i += 1 + cnt
        else:
            chk(False, f'{name} bad packet type at {i}'); break
    def regs(reg): return [p for p in pkts if p[0] == 4 and p[1] == reg]
    wo = regs(0x88d4)
    chk(len(wo) == 2 and all(p[2] == 1 and p[3][0] == 0 for p in wo), f'{name} explicit window_offset=0 twice')
    ops = [p[3][0] for p in regs(0x88e3)]
    gb = [p[3][0] for p in regs(0x88d6)]
    if 'clear' in name:
        chk(ops == [0xf2, 0], f'{name} ops CLEAR/STORE {[hex(x) for x in ops]}')
        chk(gb == [0x4000, 0x4000], f'{name} gmem base 0x4000 twice {[hex(x) for x in gb]}')
        cc = regs(0x88df)
        chk(len(cc) == 1 and cc[0][2] == 4 and cc[0][3][:4] == [0x55667788,0,0,0], f'{name} clear color 0x55667788')
        si = [p[3] for p in regs(0x88d7) if p[2] == 4]
        chk(len(si) == 1 and si[0] == [0x1800, 0x11c80000, 0, 4], f'{name} store sysinfo dst=0x11c80000 pitch=4')
    else:
        chk(ops == [3, 0], f'{name} ops LOAD/STORE {[hex(x) for x in ops]}')
        if 'load_store_ib' in name and 'fresh' not in name:
            exp_bases, exp_goff = [0x11c00000, 0x11c10000], 0x4000
        elif 'fresh_o0' in name:
            exp_bases, exp_goff = [0x11c40000, 0x11c50000], 0
        else:
            exp_bases, exp_goff = [0x11c60000, 0x11c70000], 0x4000
        chk(gb == [exp_goff, exp_goff], f'{name} gmem base {hex(exp_goff)} twice')
        si = [p[3] for p in regs(0x88d7) if p[2] == 4]
        chk(len(si) == 2 and [x[1] for x in si] == exp_bases and all(x[0] == 0x1800 and x[2] == 0 and x[3] == 4 for x in si), f'{name} sys bases {[hex(x) for x in exp_bases]} pitch=4')
    evs = [p for p in pkts if p[0] == 7 and p[1] == 70]
    chk(sum(1 for p in evs if p[3] == [0x1e]) == 2, f'{name} CCU_RESOLVE twice')
    chk(sum(1 for p in evs if p[3] and p[3][0] == 0x1a) == 2, f'{name} PC_CCU_RESOLVE_TS twice')
    ccu = [p[3][0] for p in regs(0x8e07)]
    chk(ccu == [0x10000000, 0x7c400000, 0x10000000], f'{name} CCU sequence sysmem->gmem->sysmem')
# log lines present and format/arg counts
chk('A640SMOKE: cs%d rc=%d tag=%s' in p0404, 'cs77-cs79 dynamic log template present')
chk('A640SMOKE: cs80 rc=%d bad=%u/4096' in p0404, 'cs80 log template present')
chk('77 + (int)ci' in p0404 and 'ci < 3' in p0404, 'cs77..cs79 loop ids/count present')
chk('Stage 15 cs77-cs80' in p0404 and p0404.count('(Stage15 ')==2, 'Stage15 markers present')
for anchor in ['A640SMOKE: cs%d rc=%d tag=%s', 'A640SMOKE: cs80 rc=%d bad=%u/4096']:
    pos = p0404.index(anchor)
    q = p0404.rfind('a6_log(', 0, pos); i = p0404.index('"', q); j = i + 1
    while True:
        if p0404[j] == '\\': j += 2; continue
        if p0404[j] == '"': break
        j += 1
    fmt = ast.literal_eval(p0404[i:j+1])
    k = j + 1
    while p0404[k] != ',': k += 1
    k += 1; depth = 0; instr = False; esc = False; args = []; cur = ''
    while k < len(p0404):
        ch = p0404[k]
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
    chk(len(specs) == len(args), f'log {anchor[:35]}... specs {len(specs)} == args {len(args)}')
    chk('\\n' not in fmt, 'log format has no literal backslash-n')
with tempfile.TemporaryDirectory() as td:
    pdir = os.path.join(td, 'xnu', 'patches-26'); os.makedirs(pdir)
    shutil.copy(os.path.join(base, '0404_stage15_materialize.sh'), os.path.join(pdir, '0404_stage15_materialize.sh'))
    r = subprocess.run(['sh', os.path.join(pdir, '0404_stage15_materialize.sh')], capture_output=True, text=True)
    chk(r.returncode == 0, f'materializer exit 0 (stderr={r.stderr[:100]!r})')
    outp = os.path.join(pdir, patch_name)
    chk(os.path.exists(outp) and open(outp, 'rb').read() == patch, 'materializer reproduces byte-identical patch')
print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print(' -', e)
    sys.exit(1)
print('ALL_STAGE15_PREUPLOAD_CHECKS_OK')
