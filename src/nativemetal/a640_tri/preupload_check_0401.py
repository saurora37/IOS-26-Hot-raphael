#!/usr/bin/env python3
import ast, hashlib, os, re, shutil, subprocess, sys, tempfile

ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)

base = '/home/user/nmwork/kpatch'
p0400 = open(os.path.join(base, 'post0400_sweet_gpu.c'), encoding='utf-8').read()
p0401 = open(os.path.join(base, 'post0401_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0401-sweet-gpu-a640-ccu-transition-smoke.patch'
patch = open(os.path.join(base, patch_name), 'rb').read()
ptxt = patch.decode('utf-8')
mat = open(os.path.join(base, '0401_stage12_materialize.sh'), 'rb').read()

chk(len(p0401.encode()) == 817888, f'post0401 size {len(p0401.encode())} == 817888')
chk(hashlib.sha256(p0401.encode()).hexdigest() == 'a29e26e5fa3e1695c4417c86cababc0b20d370eb7b02080f3e4675e31e7d2069', 'post0401 sha256 matches')
chk(len(patch) == 5141, f'patch size {len(patch)} == 5141')
chk(hashlib.sha256(patch).hexdigest() == '742c30df3e90b42d532d1cf326ce3e955ccd9d0dc4203d86b7367c3ee48193e1', 'patch sha256 matches')
chk(len(mat) == 2495, f'materializer size {len(mat)} == 2495')
chk(hashlib.sha256(mat).hexdigest() == '53dbc89d9c7d74610000a2ff654a4913d93061808be5c66cd867f75ba511a393', 'materializer sha256 matches')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths correct')
lines = ptxt.splitlines()
hunks = [i for i,l in enumerate(lines) if l.startswith('@@ ')]
chk(len(hunks) == 2, f'patch has 2 hunks (got {len(hunks)})')
minus = [l for l in lines if l.startswith('-') and not l.startswith('---')]
plus = [l for l in lines if l.startswith('+') and not l.startswith('+++')]
chk(len(minus) == 0, f'patch pure addition, removed lines={len(minus)}')
chk(len(plus) == 84, f'patch adds 84 lines (got {len(plus)})')

# Apply unified diff strictly to p0400 in memory.
old = p0400.split('\n')
out = []
pos = 0
for hi in hunks:
    h = lines[hi]
    m = re.match(r'@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@', h)
    assert m, h
    os_, oc = int(m.group(1)), int(m.group(2) or 1)
    idx = os_ - 1
    chk(idx >= pos, 'hunk order valid')
    out.extend(old[pos:idx]); pos = idx
    seen_old = 0
    j = hi + 1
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
chk('\n'.join(out) == p0401, 'patch applies byte-identical to post0401')

chk(p0400.count('a640_ccu_toggle_ib') == 0, 'post0400 has no ccu toggle IB')
chk(p0401.count('static const uint32_t a640_ccu_toggle_ib[]') == 1, 'a640_ccu_toggle_ib defined once')
chk(p0401.index('static const uint32_t a640_ccu_toggle_ib[]') < p0401.index('static void\na640_smoke_run(void)'), 'ccu IB injected before smoke run')
for cs in ['cs74', 'cs75']:
    chk(p0400.count('A640SMOKE: ' + cs + ' ') == 0, f'post0400 has no {cs}')
    chk(p0401.count('A640SMOKE: ' + cs + ' ') == 1, f'{cs} log anchor exactly once')

# Validate 38-dword toggle IB sequence.
m = re.search(r'static const uint32_t a640_ccu_toggle_ib\[\] = \{(.*?)\};', p0401, re.S)
arr = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
src_ib = open('/home/user/nmwork/a640_pm4/out/a640_ccu_toggle.c').read()
arr_src = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', src_ib)]
chk(arr == arr_src, 'kernel ccu IB matches a640_pm4 generated output dword-for-dword')
chk(len(arr) == 38, f'ccu toggle IB 38 dwords (got {len(arr)})')
want = [
  0x70460004,0x1d,0x11c20100,0,0, 0x70460004,0x1c,0x11c20100,0,0, 0x70460001,0x19, 0x70460001,0x18,
  0x70928000, 0x70268000, 0x408e0701,0x7c400000, 0x70268000,
  0x70460004,0x1d,0x11c20100,0,0, 0x70460004,0x1c,0x11c20100,0,0, 0x70460001,0x19, 0x70460001,0x18,
  0x70928000, 0x70268000, 0x408e0701,0x10000000, 0x70268000,
]
chk(arr == want, 'ccu IB exact transition sequence: flush C/D -> inv C/D -> WAIT_MEM_WRITES -> WFI -> RB_CCU_CNTL -> WFI x2')
chk(arr.count(0x7c400000) == 1 and arr.count(0x10000000) == 1, 'gmem/sysmem RB_CCU_CNTL values present once each')
chk(arr.index(0x1d) < arr.index(0x19) < arr.index(0x70928000) < arr.index(0x408e0701), 'clean before invalidate before wait before CCU write ordering')

# Validate log format specifier counts.
def parse_log(text, cs):
    pos = text.index('A640SMOKE: ' + cs + ' ')
    q = text.rfind('a6_log(', 0, pos)
    i = text.index('"', q); j = i + 1
    while True:
        if text[j] == '\\': j += 2; continue
        if text[j] == '"': break
        j += 1
    fmt = ast.literal_eval(text[i:j+1])
    k = j + 1
    while text[k] != ',': k += 1
    k += 1
    depth = 0; instr = False; esc = False; args = []; cur = ''
    while k < len(text):
        ch = text[k]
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
            elif ch == ',' and depth == 0:
                args.append(cur.strip()); cur = ''
            else: cur += ch
        k += 1
    specs = re.findall(r'%[-#0-9.*]*[diuxXpfsc]', fmt.replace('%%', ''))
    return fmt, specs, args

for cs in ['cs74', 'cs75']:
    fmt, specs, args = parse_log(p0401, cs)
    chk(len(specs) == len(args), f'{cs} format specs {len(specs)} == args {len(args)}')
    chk('Stage12' in fmt and cs in fmt and '\\n' not in fmt, f'{cs} log description sane')

for token in ['a640_ccu_toggle_ib', '0x7c400000', '0x10000000', 'A640_SMOKE_SCR_OFF + 0x100']:
    chk(token in p0401, f'post0401 contains {token}')
chk('int ccu_clr_rc = -1;' in p0401 and 'bool ccu_pass = ccu_tog_rc == 0 && ccu_clr_rc == 0 && ccu_bad == 0;' in p0401, 'cs74 single-log failure handling sane')

with tempfile.TemporaryDirectory() as td:
    pdir = os.path.join(td, 'xnu', 'patches-26'); os.makedirs(pdir)
    shutil.copy(os.path.join(base, '0401_stage12_materialize.sh'), os.path.join(pdir, '0401_stage12_materialize.sh'))
    r = subprocess.run(['sh', os.path.join(pdir, '0401_stage12_materialize.sh')], capture_output=True, text=True)
    chk(r.returncode == 0, f'materializer exit 0 (stderr={r.stderr[:100]!r})')
    outp = os.path.join(pdir, patch_name)
    chk(os.path.exists(outp) and open(outp, 'rb').read() == patch, 'materializer reproduces byte-identical patch')
    chk(hashlib.sha256(patch).hexdigest() in mat.decode(), 'materializer embeds expected sha256')

print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print(' -', e)
    sys.exit(1)
print('ALL_STAGE12_PREUPLOAD_CHECKS_OK')
