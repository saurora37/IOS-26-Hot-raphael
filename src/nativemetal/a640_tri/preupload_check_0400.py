#!/usr/bin/env python3
import ast, hashlib, os, re, shutil, subprocess, sys, tempfile

ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)

base = '/home/user/nmwork/kpatch'
p0399 = open(os.path.join(base, 'post0399_sweet_gpu.c'), encoding='utf-8').read()
p0400 = open(os.path.join(base, 'post0400_sweet_gpu.c'), encoding='utf-8').read()
patch_name = '0400-sweet-gpu-a640-bias-positive-compare-edge-aniso.patch'
patch_path = os.path.join(base, patch_name)
patch = open(patch_path, 'rb').read()
ptxt = patch.decode('utf-8')
mat_path = os.path.join(base, '0400_stage11_materialize.sh')
mat = open(mat_path, 'rb').read()

chk(len(p0400) == 813112, f'post0400 size {len(p0400)} == 813112')
chk(hashlib.sha256(p0400.encode()).hexdigest() == '03542cc7c12b246a9ee66a09473e2d7df8e25855e80fd3a7f027e3c18d55801d', 'post0400 sha256 matches')
chk(len(patch) == 20123, f'patch size {len(patch)} == 20123')
chk(hashlib.sha256(patch).hexdigest() == 'c4ccc3261387cca534eb50a8e27e206dcbdcc264dbb0bebd4b2b88ed4e81f4dc', 'patch sha256 matches')
chk(len(mat) == 4911, f'materializer size {len(mat)} == 4911')
chk(hashlib.sha256(mat).hexdigest() == '567e40b472219d2b00772261885956e19351f125b75d156fdd98039a1e8ad125', 'materializer sha256 matches')
print('INFO materializer sha256=' + hashlib.sha256(mat).hexdigest())
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths a/bsd/dev/sweet_gpu.c b/bsd/dev/sweet_gpu.c')
hunks = [l for l in ptxt.splitlines() if l.startswith('@@ ')]
chk(len(hunks) == 2, f'patch has 2 hunks (got {len(hunks)})')
minus = [l for l in ptxt.splitlines() if l.startswith('-') and not l.startswith('---')]
plus = [l for l in ptxt.splitlines() if l.startswith('+') and not l.startswith('+++')]
chk(len(minus) == 0, f'patch pure addition, removed lines={len(minus)}')
chk(len(plus) == 343, f'patch adds 330 lines (got {len(plus)})')

# Apply unified diff strictly to p0399 in memory and compare p0400.
old = p0399.split('\n')
out = []
pos = 0
for h in hunks:
    m = re.match(r'@@ -(\d+)(?:,(\d+))? \+(\d+)(?:,(\d+))? @@', h)
    chk(m is not None, f'hunk header parse: {h}')
    os_, oc, ns, nc = int(m.group(1)), int(m.group(2) or 1), int(m.group(3)), int(m.group(4) or 1)
    idx = os_ - 1
    if idx < pos:
        chk(False, 'hunk order invalid')
    out.extend(old[pos:idx])
    pos = idx
    # Parse following hunk lines
    lines = ptxt.splitlines()
    hi = lines.index(h) + 1
    seen_old = 0
    while hi < len(lines):
        l = lines[hi]
        if l.startswith('@@ ') or l.startswith('diff --git'):
            break
        if l.startswith(' '):
            ctx = l[1:]
            chk(pos < len(old) and old[pos] == ctx, f'hunk context line matches at old {pos+1}: {ctx[:50]!r}')
            out.append(old[pos]); pos += 1; seen_old += 1
        elif l.startswith('+'):
            out.append(l[1:])
        elif l.startswith('-'):
            pos += 1; seen_old += 1
        elif l == '':
            pass
        else:
            chk(False, f'unexpected diff line: {l[:60]!r}')
        hi += 1
    chk(seen_old == oc, f'hunk old count {seen_old} == {oc}')
out.extend(old[pos:])
chk('\n'.join(out) == p0400, 'patch applied to post0399 byte-identical to post0400')

chk(p0399.count('a640_ib4f2_bin') == 0, 'post0399 has no a640_ib4f2_bin')
chk(p0400.count('static const uint32_t a640_ib4f2_bin[]') == 1, 'a640_ib4f2_bin defined exactly once')
chk(p0400.count('static const uint32_t a640_ib4g_bin[]') == 1, 'pre-existing a640_ib4g_bin untouched (still once)')
chk(p0400.count('static const uint32_t a640_ib4f_bin[]') == 1, 'pre-existing a640_ib4f_bin untouched (still once)')
chk(p0400.index('static const uint32_t a640_ib4f2_bin[]') < p0400.index('static void\na640_smoke_run(void)'), 'a640_ib4f2_bin injected before a640_smoke_run')
for cs in ['cs68', 'cs69', 'cs70', 'cs71', 'cs72', 'cs73']:
    chk(p0399.count('A640SMOKE: ' + cs + ' ') == 0, f'post0399 has no {cs}')
    chk(p0400.count('A640SMOKE: ' + cs + ' ') == 1, f'{cs} log anchor exactly once')

# New IB array content: must equal generated header, 64 dwords, expected dword 8/56.
m = re.search(r'static const uint32_t a640_ib4f2_bin\[\] = \{(.*?)\};', p0400, re.S)
assert m
arr_new = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
chk(len(arr_new) == 64, f'a640_ib4f2_bin 64 dwords (got {len(arr_new)})')
hdr = open('/home/user/nmwork/a640_tri/a640_ib4f_ib_data.h', encoding='utf-8').read()
arr_hdr = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', hdr)]
chk(arr_new == arr_hdr, 'a640_ib4f2_bin matches a640_ib4f_ib_data.h dword-for-dword')
chk(arr_new[8] == 0x3e800000 and arr_new[14] == 0x3c23d70a, 'e7f constant dwords: gx=0.25 at 8, gy=0.01 at 14')
m = re.search(r'static const uint32_t a640_ib11g_bin\[\] = \{(.*?)\};', p0400, re.S)
assert m
arr_g = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', m.group(1))]
hdrg = open('/home/user/nmwork/a640_tri/a640_ib4g_ib_data.h', encoding='utf-8').read()
arr_hdrg = [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u', hdrg)]
chk(len(arr_g) == 64 and arr_g == arr_hdrg, 'a640_ib11g_bin 64 dwords matches e80 header dword-for-dword')
chk(arr_g[8] == 0x3e000000 and arr_g[14] == 0x3e000000, 'e80 constants ddx=ddy=0.125 at dwords 8/14')
chk(p0400.count('static const uint32_t a640_ib11g_bin[]') == 1, 'a640_ib11g_bin defined exactly once')
chk(p0400.count('#define A640_IB4F2_BIN_DWORDS 64u') == 1 and p0400.count('#define A640_IB11G_BIN_DWORDS 64u') == 1 and p0400.count('#define A640_IB4F_BIN_DWORDS 64u') == 1, 'new headers injected once; old macro untouched once')

# Base descriptor arrays from post0399.
def arr(text, name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\};', text, re.S)
    assert m, name
    return [int(x[:-1], 0) for x in re.findall(r'0x[0-9a-fA-F]+u|\b\d+u\b', m.group(1))]
b4w = arr(p0399, 'a640_ib4w_desc'); b4x = arr(p0399, 'a640_ib4x_desc')
b4j = arr(p0399, 'a640_ib4j_desc'); b4n = arr(p0399, 'a640_ib4n_desc')
chk(b4w[0] == 0x00060920 and b4w[1] == 0x00040000, 'ib4w base desc 0x00060920/0x00040000')
chk(b4x[0] == 0x00060920 and b4x[1] == 0x00040000, 'ib4x base desc 0x00060920/0x00040000')
chk(b4j[0] == 0x00060920 and b4j[1] == 0x00040004, 'ib4j base desc 0x00060920/0x00040004')
chk(b4n[0] == 0x00060000 and b4n[1] == 0x00000040 and b4n[2] == 0, 'ib4n base desc 0x00060000/0x40/0')

checks = {
 'cs68': ['memcpy(ib11a_desc, a640_ib4x_desc, sizeof(ib11a_desc));', 'ib11a_desc[0] = 0x08060920u;', 'ib11a_desc[1] = 0x00040000u;', 'a640_ib11g_bin', 'a640_ib4x_ib', 'a640_ibz_fbits_u32(a640_ib3_l1_c(x >> 2, y >> 2, c))', 'a640_ib3_fill_const8(ib11a_in, 0u);'],
 'cs69': ['memcpy(ib11b_desc, a640_ib4j_desc, sizeof(ib11b_desc));', 'ib11b_desc[1] = 0x00040000u;', 'a640_ib4j_bin', 'a640_ib4j_ib', 'uint32_t want = 0u;', 'a640_ib4_put32(ib11b_in, (y * 16u + x) * 4u, 4u * y + x + 1u);'],
 'cs70': ['memcpy(ib11c_desc, a640_ib4j_desc, sizeof(ib11c_desc));', 'ib11c_desc[1] = 0x0004000eu;', 'a640_ib4j_bin', 'a640_ib4j_ib', '((c == 0) ? a640_ibz_fbits_u32(1u) : 0u)', 'a640_ib4_put32(ib11c_in, (y * 16u + x) * 4u, 4u * y + x + 1u);'],
 'cs71': ['memcpy(ib11d_desc, a640_ib4n_desc, sizeof(ib11d_desc));', 'ib11d_desc[0] = 0x00061b60u;', 'ib11d_desc[2] = 0x00000000u;', 'a640_ib4n_bin', 'a640_ib4n_ib', 'a640_ib3_fill_grad8(ib11d_in, 0u, 0u);', '(x < 7u && y < 8u) ? a640_ibz_fbits_u32(a640_ibz_texel_c(x + 1u, y, c)) : 0u'],
 'cs72': ['memcpy(ib11e_desc, a640_ib4x_desc, sizeof(ib11e_desc));', 'ib11e_desc[0] = 0x00060920u;', 'ib11e_desc[1] = 0x00040000u;', 'a640_ib4f2_bin', 'a640_ib4x_ib', 'a640_ibz_fbits_u32(a640_ib3_l1_c(x >> 2, y >> 2, c))'],
 'cs73': ['memcpy(ib11f_desc, a640_ib4x_desc, sizeof(ib11f_desc));', 'ib11f_desc[0] = 0x00070930u;', 'ib11f_desc[1] = 0x00040000u;', 'a640_ib4f2_bin', 'a640_ib4x_ib', 'a640_ibz_fbits_u32(7u)'],
}
for cs, toks in checks.items():
    for t in toks:
        chk(t in p0400, f'{cs} token: {t[:70]}')

# Log format specifier count == argument count.
def parse_log(text, cs):
    pos = text.index('A640SMOKE: ' + cs + ' ')
    q = text.rfind('a6_log(', 0, pos)
    i = text.index('"', q)
    j = i + 1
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
            else:
                cur += ch
        k += 1
    specs = re.findall(r'%[-#0-9.*]*[diuxXpfsc]', fmt.replace('%%', ''))
    return fmt, specs, args

for cs in ['cs68', 'cs69', 'cs70', 'cs71', 'cs72', 'cs73']:
    fmt, specs, args = parse_log(p0400, cs)
    chk(len(specs) == len(args), f'{cs} format specifiers {len(specs)} == args {len(args)}')
    chk(('Stage11' in fmt) and (cs in fmt) and ('\\n' not in fmt), f'{cs} log description sane')

# Materializer: execute in a temp xnu/patches-26 layout, verify decoded patch == original.
with tempfile.TemporaryDirectory() as td:
    pdir = os.path.join(td, 'xnu', 'patches-26')
    os.makedirs(pdir)
    shutil.copy(mat_path, os.path.join(pdir, '0400_stage11_materialize.sh'))
    r = subprocess.run(['sh', os.path.join(pdir, '0400_stage11_materialize.sh')], capture_output=True, text=True)
    chk(r.returncode == 0, f'materializer exit 0 (stderr={r.stderr[:100]!r})')
    outp = os.path.join(pdir, patch_name)
    chk(os.path.exists(outp) and open(outp, 'rb').read() == patch, 'materializer materializes byte-identical patch')
    chk(hashlib.sha256(patch).hexdigest() in mat.decode(), 'materializer embeds expected patch sha256')

print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print(' -', e)
    sys.exit(1)
print('ALL_STAGE11_PREUPLOAD_CHECKS_OK')
