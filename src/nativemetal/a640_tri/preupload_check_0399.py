#!/usr/bin/env python3
import ast, hashlib, os, re, sys

ERR = []
def chk(ok, msg):
    print(('OK   ' if ok else 'ERR  ') + msg)
    if not ok: ERR.append(msg)

base = '/home/user/nmwork/kpatch'
p0398 = open(os.path.join(base, 'post0398_sweet_gpu.c'), encoding='utf-8').read()
p0399 = open(os.path.join(base, 'post0399_sweet_gpu.c'), encoding='utf-8').read()
patch_path = os.path.join(base, '0399-sweet-gpu-a640-bgra8-clampedge-compareops.patch')
patch = open(patch_path, 'rb').read()
ptxt = patch.decode('utf-8')

chk(len(p0399) == 793714, f'post0399 size {len(p0399)} == 793714')
chk(hashlib.sha256(p0399.encode()).hexdigest() == '30bff4ca90f05dfc0674bd257d82b34647540c9899ca2d6082a3d0354d959cc0', 'post0399 sha256 matches')
chk(hashlib.sha256(patch).hexdigest() == 'd7b053d7f4b026459ce4019a1b9dc4b4e0c68e7e040e207229013f40d25ad17e', 'patch sha256 matches')
chk(len(patch) == 18217, f'patch size {len(patch)} == 18217')
chk(ptxt.count('\n@@ ') + ptxt.startswith('@@ ') == 1, 'patch has 1 hunk')
minus = [l for l in ptxt.splitlines() if l.startswith('-') and not l.startswith('---')]
plus = [l for l in ptxt.splitlines() if l.startswith('+') and not l.startswith('+++')]
chk(len(minus) == 0, f'patch pure addition, removed lines={len(minus)}')
chk(len(plus) == 322, f'patch adds 322 lines (got {len(plus)})')
chk(ptxt.startswith('--- a/bsd/dev/sweet_gpu.c\n+++ b/bsd/dev/sweet_gpu.c\n'), 'patch paths a/bsd/dev/sweet_gpu.c b/bsd/dev/sweet_gpu.c')

# Apply patch to post0398 in memory (hunk has one contiguous insertion at line context)
# Reconstruct by locating insertion point from hunk.
lines = ptxt.splitlines()
hunk = next(l for l in lines if l.startswith('@@'))
m = re.match(r'@@ -(\d+),(\d+) \+(\d+),(\d+) @@', hunk)
chk(m is not None, 'hunk header parse')
if m:
    old_start, old_cnt, new_start, new_cnt = map(int, m.groups())
    added = [l[1:] for l in lines if l.startswith('+') and not l.startswith('+++')]
    # insertion after line old_start-1 + old_cnt - 3 context? Easier: find exact block in p0399 and check p0398 without it == p0399 minus block
    # Pure insertion: p0399 with added lines removed must equal p0398.
    p399_lines = p0399.split('\n')
    # locate added block start using first added line (skip leading '+' blank maybe)
    first = added[0]
    idx = p399_lines.index(first)
    reconstructed = '\n'.join(p399_lines[:idx] + p399_lines[idx+len(added):])
    chk(reconstructed == p0398, 'p0399 minus added 322 lines byte-identical to p0398')

chk(p0398.count('A640SMOKE: cs62 ') == 0 and p0398.count('A640SMOKE: cs67 ') == 0, 'post0398 has no cs62..cs67')
for cs in ['cs62', 'cs63', 'cs64', 'cs65', 'cs66', 'cs67']:
    chk(p0399.count('A640SMOKE: ' + cs + ' ') == 1, f'{cs} present exactly once')
    chk(p0399.count('A640SMOKE: ' + cs + ' ') == 1, f'{cs} log anchor once')

# Content checks per case
checks = {
 'cs62': ['memcpy(ib10a_desc, a640_ib9_desc_srgb, sizeof(ib10a_desc));', 'ib10a_desc[16] = 0x4c006880u;', 'ib10a_in[o + 0u] = 0x40u;', 'ib10a_in[o + 1u] = 0x80u;', 'ib10a_in[o + 2u] = 0xC0u;', 'ib10a_in[o + 3u] = 0xFFu;', 'const uint32_t ib10a_exp[4] = {0x3f40c0c1u, 0x3f008081u, 0x3e808081u, 0x3f800000u};', 'df <= 1u'],
 'cs63': ['memcpy(ib10b_desc, a640_ib9_desc_srgb, sizeof(ib10b_desc));', 'ib10b_desc[16] = 0x4c006884u;', 'ib10b_in[o + 0u] = 0x00u;', 'ib10b_in[o + 1u] = 0x40u;', 'ib10b_in[o + 2u] = 0x80u;', 'const float ib10b_exp[4] = {0.215860500f, 0.051269458f, 0.0f, 1.0f};', 'd > 0.002f'],
 'cs64': ['memcpy(ib10c_desc, a640_ib4n_desc, sizeof(ib10c_desc));', 'ib10c_desc[0] = 0x00060920u;', 'uint32_t tx = (x + 1u < 7u) ? x + 1u : 7u;', 'uint32_t ty = (y < 7u) ? y : 7u;', 'a640_ibz_texel_c(tx, ty, c)'],
 'cs65': ['memcpy(ib10d_desc, a640_ib4j_desc, sizeof(ib10d_desc));', 'ib10d_desc[1] = 0x00040006u;', '(c == 0 && (x & 7u) < 4u)', 'a640_ib4_put32(ib10d_in, (y * 16u + x) * 4u, 4u * y + x + 1u);'],
 'cs66': ['memcpy(ib10e_desc, a640_ib4j_desc, sizeof(ib10e_desc));', 'ib10e_desc[1] = 0x0004000cu;', '(c == 0) ? a640_ibz_fbits_u32(1u) : 0u'],
 'cs67': ['memcpy(ib10f_desc, a640_ib4j_desc, sizeof(ib10f_desc));', 'ib10f_desc[1] = 0x0004000au;', '(c == 0 && (x & 7u) >= 4u)', 'a640_ib4_put32(ib10f_in, (y * 16u + x) * 4u, 4u * y + x + 1u);'],
}
for cs, toks in checks.items():
    for t in toks:
        chk(t in p0399, f'{cs} token: {t[:64]}')

# Verify base descriptor constants used by Stage 10 copies
def arr(name):
    m = re.search(r'static const uint32_t ' + name + r'\[\] = \{(.*?)\};', p0398, re.S)
    assert m, name
    return [int(x[:-1], 0) if x.startswith('0x') else int(x[:-1]) for x in re.findall(r'0x[0-9a-fA-F]+u|\b\d+u\b', m.group(1))]
srgb = arr('a640_ib9_desc_srgb'); b4n = arr('a640_ib4n_desc'); b4j = arr('a640_ib4j_desc')
chk(srgb[0] == 0x60920 and srgb[1] == 0x40, 'srgb base sampler 0x00060920/0x40')
chk(srgb[16] == 0x0c006884 and srgb[17] == 0x40008 and srgb[18] == 0x20002000 and srgb[20] == 0x11c6c000, 'srgb base slot1 RGBA8/SRGB 8x8 pitch64 pa 0x11c6c000')
chk((srgb[16] & ~0x4) | 0x40000000 == 0x4c006880, 'cs62 BGRA8 desc = srgb base without SRGB + SWAP bit30 = 0x4c006880')
chk(srgb[16] | 0x40000000 == 0x4c006884, 'cs63 BGRA8_SRGB desc = srgb base + SWAP bit30 = 0x4c006884')
chk(b4n[0] == 0x60000 and b4n[1] == 0x40, 'ib4n base sampler 0x00060000/0x40')
chk(b4n[20] == 0x11c98000 and b4n[36] == 0x11ca0000, 'ib4n input 0x11c98000 output 0x11ca0000')
chk(b4j[0] == 0x60920 and b4j[1] == 0x40004, 'ib4j base sampler 0x00060920/0x00040004 EQUAL')
chk(b4j[16] == 0x12806880 and b4j[20] == 0x11c98000 and b4j[36] == 0x11ca0000, 'ib4j depth input 0x11c98000 output 0x11ca0000')

# Validate each Stage 10 log format string spec count == arg count (string-aware).
def parse_log(cs):
    pos = p0399.index('A640SMOKE: ' + cs + ' ')
    q = p0399.rfind('a6_log(', 0, pos)
    i = p0399.index('"', q)
    j = i + 1
    while True:
        if p0399[j] == '\\': j += 2; continue
        if p0399[j] == '"': break
        j += 1
    fmt = ast.literal_eval(p0399[i:j+1])
    # args start after closing quote+comma up to matching ');' respecting strings/parens
    k = j + 1
    while p0399[k] != ',': k += 1
    k += 1
    depth = 0; instr = False; esc = False; args = []; cur = ''
    while k < len(p0399):
        ch = p0399[k]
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

for cs in ['cs62', 'cs63', 'cs64', 'cs65', 'cs66', 'cs67']:
    fmt, specs, args = parse_log(cs)
    chk(len(specs) == len(args), f'{cs} format specifiers {len(specs)} == args {len(args)}')
    chk(('Stage10' in fmt) and (cs in fmt) and ('\\n' not in fmt), f'{cs} log description sane')
    chk('0x08%x' not in fmt, f'{cs} no malformed 0x08%x token')

# Materializer check if present
ms = os.path.join(base, '0399_stage10_materialize.sh')
if os.path.isfile(ms):
    mtxt = open(ms, encoding='utf-8').read()
    import base64, gzip
    mm = re.search(r'data = """([A-Za-z0-9+/=\s]+)"""', mtxt)
    chk(mm is not None, 'materializer payload found')
    if mm:
        raw = gzip.decompress(base64.b64decode(mm.group(1)))
        chk(raw == patch, 'materializer payload decodes to exact patch bytes')
        chk('0399-sweet-gpu-a640-bgra8-clampedge-compareops.patch' in mtxt, 'materializer names 0399 patch')
        chk('d7b053d7f4b026459ce4019a1b9dc4b4e0c68e7e040e207229013f40d25ad17e' in mtxt, 'materializer sha256 matches')
else:
    print('SKIP materializer check (not written yet)')

print('---')
print('ERRORS', len(ERR))
if ERR:
    for e in ERR: print('ERROR:', e)
    sys.exit(1)
