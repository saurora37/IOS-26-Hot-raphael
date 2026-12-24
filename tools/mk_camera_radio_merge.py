#!/usr/bin/env python3
"""Merge the 340/342ai radio/BT/SIM overlay into a 345g+ camera image.

Usage (Windows, from D:\hktmp with overlay_pack.py):
    python D:\hackios\mk_camera_radio_merge.py ^
        D:\hktmp\k299\shim-346a-camera-v51.img ^
        D:\hktmp\k299\shim-346b-camera-sim.img

The source camera image's sweet-overlay is preserved as-is (camera, GPU allowlist,
SpringBoard, wland/gnssd, haptic, etc.); only radio/BT/SIM files and two launchd
jobs are added/updated. com.apple.cameracaptured is deliberately NOT touched.
"""
import sys, os, io, struct, hashlib, plistlib, tarfile

if len(sys.argv) < 3:
    sys.exit("usage: mk_camera_radio_merge.py SRC_CAMERA_IMG OUT_IMG [BT_MAC]")
SRC = sys.argv[1]
OUT = sys.argv[2]
BT_MAC_TXT = sys.argv[3] if len(sys.argv) > 3 else "20:f4:78:01:4b:24"
BT_MAC_RAW = bytes.fromhex(BT_MAC_TXT.replace(":", ""))

sys.path.insert(0, r'D:\hktmp')
import overlay_pack as op

BT_DIR = r'D:\hktmp\bt_out'
CELL_DIR = r'D:\hktmp\cellular_out'
FW_BT = r'D:\HackiOS-raphael-项目\03-固件\raphael-baseband\firmware\bt_firmware\image'
FW_MNT = r'D:\HackiOS-raphael-项目\03-固件\raphael-baseband\firmware\firmware_mnt\image'

img = open(SRC, 'rb').read()
ro, psize, ram = op.ram_info(img)
to, ts, tv = struct.unpack_from('<3Q', ram, 0x20)
root, used = op.adt.parse(ram[to:to+ts])
ch = [c for c in root.children if c.name == 'chosen'][0]
ov = [x[2] for x in ch.props if x[0] == 'sweet-overlay'][0]
tf = tarfile.open(fileobj=io.BytesIO(ov))
files = {}
order = []
for m in tf.getmembers():
    if m.isfile():
        if m.name not in files:
            order.append(m.name)
        files[m.name] = [tf.extractfile(m).read(), m.mode]
print('base files', len(order), 'tar bytes', len(ov))

def put(name, data, mode=0o644):
    if name not in files:
        order.append(name)
    files[name] = [data, mode]

# --- radio/BT stack from 342ai (identical to 340/342ad) ---
put('private/var/local/bin/btbridge', open(os.path.join(BT_DIR, 'btbridge'), 'rb').read(), 0o755)
put('usr/local/lib/libbtvirt.dylib', open(os.path.join(BT_DIR, 'libbtvirt.dylib'), 'rb').read(), 0o755)
put('private/var/local/bin/cellulard', open(os.path.join(CELL_DIR, 'cellulard'), 'rb').read(), 0o755)
put('private/var/local/bin/qmicli', open(os.path.join(CELL_DIR, 'qmicli'), 'rb').read(), 0o755)
# New gnssd: full-NMEA diagnostics + zero-SV recovery. Refuse to pack an old binary.
gnssd_path = os.path.join(CELL_DIR, 'gnssd')
gnssd_data = open(gnssd_path, 'rb').read()
if b'NMEA GSV talker' not in gnssd_data:
    sys.exit('REFUSING: %s is the old gnssd (missing NMEA GSV diagnostic marker). '
             'Download the ci/sb16 cellular-userland artifact first.' % gnssd_path)
put('private/var/local/bin/gnssd', gnssd_data, 0o755)
print('gnssd injected', len(gnssd_data), 'bytes (full-NMEA build)')
for fn in ['crbtfw21.tlv', 'crnv21.bin', 'crnv21.b44', 'crnv21.b46', 'crnv21.b47', 'crnv21.b55', 'crnv21.b71']:
    put('private/var/local/bt/' + fn, open(os.path.join(FW_BT, fn), 'rb').read(), 0o644)
put('private/var/local/bt/bdaddr', (BT_MAC_TXT + '\n').encode(), 0o644)

# Stock modem_pr tree (194 files, 8.37 MB); this is what 340 validated.
mcfg_root = os.path.join(FW_MNT, 'modem_pr')
n_mcfg = 0
for dp, dn, fn in os.walk(mcfg_root):
    for f in sorted(fn):
        p = os.path.join(dp, f)
        rel = os.path.relpath(p, mcfg_root).replace('\\', '/')
        put('private/var/local/fw/modem/modem_pr/' + rel, open(p, 'rb').read(), 0o644)
        n_mcfg += 1
print('modem_pr', n_mcfg)

# --- launchd.plist ---
pl_key = 'System/Library/xpc/launchd.plist'
if pl_key not in files:
    sys.exit('launchd.plist not found in overlay')
raw_pl = files[pl_key][0]
pl = plistlib.loads(raw_pl)
jobs = pl.get('LaunchDaemons') or pl
jobs.pop('/System/Library/LaunchDaemons/com.apple.bluetoothuserd.plist', None)
bt = jobs.get('/System/Library/LaunchDaemons/com.apple.bluetoothd.plist')
if bt is not None:
    bt.setdefault('EnvironmentVariables', {})['BT_DEVICE_ADDRESS'] = BT_MAC_TXT
    if bt.get('ThrottleInterval', 0) > 60:
        bt['ThrottleInterval'] = 60
jobs['/System/Library/LaunchDaemons/org.iosonpixel.cellulard.plist'] = {
    'EnvironmentVariables': {'PATH': '/var/local/bin:/usr/bin:/bin:/usr/sbin:/sbin'},
    'KeepAlive': True,
    'Label': 'org.iosonpixel.cellulard',
    'MachServices': {
        'com.apple.commcenter.coretelephony.xpc': True,
        'com.apple.commcenter.xpc': True,
    },
    'ProcessType': 'Interactive',
    'ProgramArguments': ['/var/local/bin/cellulard'],
    'RunAtLoad': True,
    'StandardErrorPath': '/private/var/local/cellulard.log',
    'StandardOutPath': '/private/var/local/cellulard.log',
    'UserName': 'root',
}
jobs['/System/Library/LaunchDaemons/org.iosonpixel.cellprobe.plist'] = {
    'EnvironmentVariables': {'PATH': '/var/local/bin:/usr/bin:/bin:/usr/sbin:/sbin'},
    'KeepAlive': False,
    'Label': 'org.iosonpixel.cellprobe',
    'ProcessType': 'Interactive',
    'ProgramArguments': ['/var/local/bin/qmicli', '--wait', '120', '--online'],
    'RunAtLoad': True,
    'StartInterval': 60,
    'StandardErrorPath': '/private/var/local/cellprobe.log',
    'StandardOutPath': '/private/var/local/cellprobe.log',
    'UserName': 'root',
}
fmt = plistlib.FMT_XML if raw_pl.lstrip().startswith(b'<?xml') else plistlib.FMT_BINARY
files[pl_key] = [plistlib.dumps(pl, fmt=fmt), 0o644]
for n in ['private/var/local/cellulard.log', 'private/var/local/cellprobe.log']:
    put(n, b'', 0o666)

ordered = [n for n in order if n == '.sweet-rm'] + [n for n in order if n != '.sweet-rm']
tar = op.make_tar([(n, files[n][0], files[n][1]) for n in ordered])
print('files', len(ordered), 'tar bytes', len(tar), f'({len(tar)/1048576:.2f} MiB)', 'md5', hashlib.md5(tar).hexdigest())
base_out, nts = op.set_overlay(img, tar)
out = bytearray(base_out)

# Patch ADT /chosen bluetooth MAC (only the copy immediately after address-bluetooth0\0).
key = b'address-bluetooth0\x00'
pos = out.find(key)
assert pos > 0, 'address-bluetooth0 key not found'
pix = out.find(b'\x02PIXEM', pos - 32)
if pix >= 0 and 0 < pix - pos < 80:
    out[pix:pix + 6] = BT_MAC_RAW
    print('ADT bluetooth MAC patched at', hex(pix))
else:
    print('WARN: ADT 02PIXEM marker not found near address-bluetooth0 (leaving bytes as-is)')
out = bytes(out)
assert len(out) <= 128 * 1024 * 1024, len(out)
open(OUT, 'wb').write(out)
print('wrote', OUT, len(out), f'({len(out)/1048576:.2f} MiB)', 'md5', hashlib.md5(out).hexdigest(), 'margin', 128*1024*1024-len(out))

# Verify overlay & critical invariants
ro, psize, ram = op.ram_info(out)
to, ts, tv = struct.unpack_from('<3Q', ram, 0x20)
root, used = op.adt.parse(ram[to:to+ts])
ch = [c for c in root.children if c.name == 'chosen'][0]
ov2 = [x[2] for x in ch.props if x[0] == 'sweet-overlay'][0]
tf2 = tarfile.open(fileobj=io.BytesIO(ov2))
names = set(tf2.getnames())
for need in ['private/var/local/bin/cellulard', 'private/var/local/bin/qmicli',
             'private/var/local/bin/gnssd', 'private/var/local/bin/btbridge',
             'usr/local/lib/libbtvirt.dylib',
             'private/var/local/fw/modem/modem_pr/mcfg/configs/mcfg_hw/mbn_hw.dig',
             'private/var/local/fw/modem/modem_pr/mcfg/configs/mcfg_sw/mbn_sw.dig',
             'private/var/local/bt/crbtfw21.tlv', 'private/var/local/bt/bdaddr']:
    assert need in names, need
assert b'NMEA GSV talker' in tf2.extractfile('private/var/local/bin/gnssd').read(), 'old gnssd in image'
pl2 = plistlib.loads(tf2.extractfile(pl_key).read())
jobs2 = pl2.get('LaunchDaemons') or pl2
cc = jobs2.get('/System/Library/LaunchDaemons/com.apple.cameracaptured.plist')
assert cc and cc.get('MachServices'), 'cameracaptured must keep MachServices'
assert jobs2['/System/Library/LaunchDaemons/org.iosonpixel.cellulard.plist']['MachServices']
assert '/System/Library/LaunchDaemons/org.iosonpixel.cellprobe.plist' in jobs2
print('verify ok')
