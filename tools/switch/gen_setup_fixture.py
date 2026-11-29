#!/usr/bin/env python3
"""Synthetic fixture for the Switch port's on-console setup (dekui_setup.cpp).

Builds a small decrypted NCSD/NCCH image whose RomFS holds stand-in layout and message
files, a matching recipe, and the outputs DekUI's own desktop tools produce from the same
inputs (classic_owl_text.prepare, classic_localized_text.build). Not game data.
usage: gen_dekui_fixture.py TOOLS_DIR OUT_DIR
"""
import hashlib, json, struct, sys
from pathlib import Path

tools, out = Path(sys.argv[1]), Path(sys.argv[2])
sys.path.insert(0, str(tools))
import single_screen_text as text            # noqa: E402
import classic_owl_text as owl               # noqa: E402
import classic_localized_text as localized   # noqa: E402
from double_prices import encode as dp_encode  # noqa: E402

sha = lambda b: hashlib.sha256(b).hexdigest()
NONE = 0xFFFFFFFF


def gmsg(language, entries):
    """entries: list of (id, payload, attr4, attr8)."""
    count = len(entries)
    table_end = 16 + 20 * count
    head = bytearray(b'GMSG\x01\0\0\0' + struct.pack('<II', count, language))
    body = bytearray()
    rows = []
    for mid, payload, a4, a8 in entries:
        if (table_end + len(body)) & 1:
            body.append(0)
        rows.append((mid, a4, a8, table_end + len(body), len(payload)))
        body += payload
    for mid, a4, a8, offset, size in rows:
        head += struct.pack('<HHIIII', mid, 0, a4, a8, offset, size)
    return bytes(head + body)


# English owl prompt exactly as classic_owl_text.prepare requires.
prompt = text.encode([(0x3a, 0), (0x3a, 1), 'Save', (0x3a, 0), ' your progress ',
                      (0x3a, 11), 'up to this point?', (1,), (0x3a, 2), (0x2f, 2),
                      'Yes', (1,), 'No', (0x3a, 11), (0,)])
use = gmsg(2, [(0x0001, text.encode(['Hello', (0,)]), 0, 0),
               (0x0C01, prompt, 0, 0),
               (0x2000, text.encode(['Bye!', (1,), 'x', (0,)]) + b'\0', 0, 0)])


def lang_file(language, yes, no):
    owl_text = dp_encode(['Owl ', (0x2f, 2), yes, (1,), no, (0,)])
    song = dp_encode(['Song', (0x2f, 2), yes, (1,), no, (0,)])
    return gmsg(language, [(0x0003, dp_encode(['Other', (0,)]), 0, 0),
                           (0x0C01, owl_text, 0, 0xff0001),
                           (0x1B8A, song, 0x3fffffff, 0)])


messages = {'use.gmsg': use, 'usf.gmsg': lang_file(4, 'Oui', 'Non'),
            'uss.gmsg': lang_file(8, 'Sí', 'No')}

layouts = {'Joker.gar': bytes(range(256)) * 4, 'Joker.Main.gar': b'MAIN' * 300}

# --- RomFS level 3 ----------------------------------------------------------------
def name16(s):
    b = s.encode('utf-16-le')
    return b, b + bytes((-len(b)) % 4)

dirs = [('', None), ('layout', 0), ('message', 0), ('us', 2)]  # (name, parent index)
files = [('Joker.gar', 1, layouts['Joker.gar']), ('Joker.Main.gar', 1, layouts['Joker.Main.gar']),
         ('use.gmsg', 3, messages['use.gmsg']), ('usf.gmsg', 3, messages['usf.gmsg']),
         ('uss.gmsg', 3, messages['uss.gmsg'])]
dir_off, at = [], 0
for name, _ in dirs:
    dir_off.append(at)
    at += 24 + len(name16(name)[1])
file_off, at = [], 0
for name, _, _ in files:
    file_off.append(at)
    at += 32 + len(name16(name)[1])
data, data_off = bytearray(), []
for _, _, payload in files:
    while len(data) % 16:
        data.append(0)
    data_off.append(len(data))
    data += payload

def children(i):
    return [j for j, (_, p) in enumerate(dirs) if p == i]

def dir_files(i):
    return [k for k, (_, p, _) in enumerate(files) if p == i]

dmeta = bytearray()
for i, (name, parent) in enumerate(dirs):
    sib = NONE
    if parent is not None:
        peers = children(parent)
        idx = peers.index(i)
        sib = dir_off[peers[idx + 1]] if idx + 1 < len(peers) else NONE
    kids, fl = children(i), dir_files(i)
    raw, padded = name16(name)
    dmeta += struct.pack('<IIIIII', dir_off[parent] if parent is not None else 0, sib,
                         dir_off[kids[0]] if kids else NONE, file_off[fl[0]] if fl else NONE,
                         NONE, len(raw)) + padded
fmeta = bytearray()
for k, (name, parent, payload) in enumerate(files):
    peers = dir_files(parent)
    idx = peers.index(k)
    sib = file_off[peers[idx + 1]] if idx + 1 < len(peers) else NONE
    raw, padded = name16(name)
    fmeta += struct.pack('<IIQQII', dir_off[parent], sib, data_off[k], len(payload), NONE,
                         len(raw)) + padded

L3H = 40
dm_at = L3H
fm_at = dm_at + len(dmeta)
fd_at = (fm_at + len(fmeta) + 15) // 16 * 16
level3 = bytearray(struct.pack('<10I', 40, 0, 0, dm_at, len(dmeta), 0, 0, fm_at, len(fmeta), fd_at))
level3 += dmeta + fmeta
level3 += bytes(fd_at - len(level3)) + data
romfs = bytes(0x1000) + bytes(level3)          # IVFC header is skipped by the reader
romfs += bytes((-len(romfs)) % 512)

# --- NCCH / NCSD ------------------------------------------------------------------
ncch = bytearray(0x200)
ncch[0x100:0x104] = b'NCCH'
ncch[0x18F] = 0x04                                # NoCrypto
romfs_at = 0x200 * 2
struct.pack_into('<II', ncch, 0x1B0, romfs_at // 512, len(romfs) // 512)
partition = bytes(ncch) + bytes(romfs_at - 0x200) + romfs
partition += bytes((-len(partition)) % 512)

base = 0x4000
ncsd = bytearray(base)
ncsd[0x100:0x104] = b'NCSD'
struct.pack_into('<Q', ncsd, 0x108, 0x0004000000125500)
struct.pack_into('<II', ncsd, 0x120, base // 512, len(partition) // 512)
image = bytes(ncsd) + partition + bytes(4096)   # trailing data after the partition

# --- assets -----------------------------------------------------------------------
restoration = {'code.bps': b'BPS1' + bytes(range(100)), 'romfs/layout/Joker.mfpj': b'MFPJ' * 10}
inputs = {'original/romfs/layout/' + n: sha(b) for n, b in layouts.items()}
inputs.update({'restoration/' + n: sha(b) for n, b in restoration.items()})

out1 = bytearray(layouts['Joker.gar'])
out1[5] = 0xEE
out1 += restoration['code.bps'][10:30]            # appended copy from another input
out2 = bytes(restoration['code.bps'])
out3 = bytes(layouts['Joker.Main.gar'][:500])     # truncated base
recipe = {'version': 1, 'inputs': inputs, 'files': [
    {'output': 'romfs/layout/Joker.gar', 'base': 'original/romfs/layout/Joker.gar',
     'size': len(out1), 'sha256': sha(bytes(out1)),
     'ops': [{'at': 5, 'byte': 0xEE},
             {'at': 1024, 'copy': 'restoration/code.bps', 'offset': 10, 'length': 20}]},
    {'output': 'code.bps', 'base': 'restoration/code.bps', 'size': len(out2), 'sha256': sha(out2), 'ops': []},
    {'output': 'romfs/layout/Joker.Main.gar', 'base': 'original/romfs/layout/Joker.Main.gar',
     'size': 500, 'sha256': sha(out3), 'ops': []},
]}

# Expected message outputs from the desktop tools.
expected_messages = {'use.gmsg': owl.prepare(messages['use.gmsg'])[0]}
src = out / 'msgsrc'
src.mkdir(parents=True, exist_ok=True)
for n in ('usf.gmsg', 'uss.gmsg'):
    (src / n).write_bytes(messages[n])
expected_messages.update(localized.build(src)[0])

assets = out / 'assets'
(assets / 'project-restoration/romfs/layout').mkdir(parents=True, exist_ok=True)
for n, b in restoration.items():
    (assets / 'project-restoration' / n).write_bytes(b)
(assets / 'supported-rom.json').write_text(json.dumps(
    {'program_id': '0004000000125500', 'main_partition_bytes': len(partition),
     'main_partition_sha256': sha(partition)}))
(assets / 'android-layout-recipe.json').write_text(json.dumps(recipe))
(out / 'game.cci').write_bytes(image)
exp = out / 'expected'
for rel, b in [('romfs/layout/Joker.gar', bytes(out1)), ('code.bps', out2),
               ('romfs/layout/Joker.Main.gar', out3)] + \
              [('romfs/message/us/' + n, b) for n, b in expected_messages.items()]:
    (exp / rel).parent.mkdir(parents=True, exist_ok=True)
    (exp / rel).write_bytes(b)
(out / 'message-hashes.txt').write_text('\n'.join(sha(expected_messages[n]) for n in
                                                  ('use.gmsg', 'usf.gmsg', 'uss.gmsg')) + '\n')
print('fixture ok:', len(image), 'byte image,', len(recipe['files']), 'recipe files')
