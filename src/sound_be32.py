#!/usr/bin/env python3
"""sound_be32.py - convert sm64coopdx's prebuilt sound data (assembled for 64-bit little-endian PCs)
to the 32-bit big-endian layout the Xbox 360 build needs. Runs on the decompressed files in place.

  sound_be32.py seq     build/.../sound/sequences.bin
  sound_be32.py tbl     build/.../sound/sound_data.tbl
  sound_be32.py ctl     build/.../sound/sound_data.ctl
  sound_be32.py banksets build/.../sound/bank_sets   (u16 offset table)

Layouts follow tools/assemble_sound.py (pack(): 'P' = pointer, 'X' = 4 pad bytes on 64-bit).
sequences.bin / sound_data.tbl: only the header table changes; the data stays at the same offsets
(the ROM sequences and samples are copied there at start-up, see sound/*_offsets.h).
sound_data.ctl: every bank body is re-laid-out (pointers shrink from 8 to 4 bytes).
"""
import struct, sys

LE = '<'
BE = '>'


def align(v, a):
    return (v + a - 1) & -a


# ---------- top-level "seqfile" header: HH X, then count x (P, I X), align 16 ----------
def read_seqfile_header(data):
    magic, count = struct.unpack_from('<HH', data, 0)
    entries = []
    for i in range(count):
        off, ln = struct.unpack_from('<QI', data, 8 + i * 16)
        entries.append((off, ln))
    data_start = align(8 + count * 16, 16)
    return magic, entries, data_start


def write_seqfile_header(magic, entries):
    h = struct.pack('>HH', magic, len(entries))
    for off, ln in entries:
        h += struct.pack('>II', off, ln)
    return h


def convert_flat(path, kind):
    """sequences.bin / sound_data.tbl: rewrite the header in place, keep data offsets."""
    data = bytearray(open(path, 'rb').read())
    magic, entries, data_start = read_seqfile_header(data)
    # sequences.bin is shipped cut short (the ROM sequences are copied in past its end at start-up),
    # so only check that each entry starts after the header
    for off, ln in entries:
        assert off == 0 or data_start <= off, (kind, hex(off), ln)
    hdr = write_seqfile_header(magic, entries)
    assert len(hdr) <= data_start
    data[0:data_start] = hdr + b'\0' * (data_start - len(hdr))
    open(path, 'wb').write(data)
    print(f'{kind}: magic {magic}, {len(entries)} entries, header {data_start} -> {len(hdr)} bytes used')


# ---------- sound_data.ctl ----------
def env_len(body, off):
    """envelope: big-endian (delay, arg) pairs up to and including a terminator"""
    n = 0
    while True:
        delay, _ = struct.unpack_from('>HH', body, off + n)
        n += 4
        if delay in (0, 0xFFFF, 0xFFFE, 0xFFFD):
            return n


def convert_bank(hdr16, body):
    num_inst, num_drums, shared, date = struct.unpack('<IIII', hdr16)
    U = lambda fmt, off: struct.unpack_from('<' + fmt, body, off)

    drums_ptr = U('Q', 0)[0]
    inst_ptrs = [U('Q', 8 + 8 * i)[0] for i in range(num_inst)]

    samples = {}     # old offset -> dict
    sample_order = []
    envelopes = {}   # old offset -> bytes
    env_order = []

    def read_sound(off):
        sample_off, tuning = U('Qf', off)
        if sample_off:
            if sample_off not in samples:
                unk, addr, loop_off, book_off, ln = U('IxxxxQQQI', sample_off)
                order, npred = U('ii', book_off)
                table = U('%dh' % (order * npred * 8), book_off + 8)
                lstart, lend, lcount, lpad = U('IIiI', loop_off)
                state = U('16h', loop_off + 16) if lcount != 0 else ()
                samples[sample_off] = dict(unk=unk, addr=addr, len=ln, order=order, npred=npred, table=table,
                                           loop=(lstart, lend, lcount, lpad), state=state)
                sample_order.append(sample_off)
        return sample_off, tuning

    def read_env(off):
        if off not in envelopes:
            envelopes[off] = bytes(body[off:off + env_len(body, off)])
            env_order.append(off)
        return off

    insts = {}
    for p in inst_ptrs:
        if p == 0 or p in insts:
            continue
        loaded, lo, hi, rel = U('BBBB', p)
        env = read_env(U('Q', p + 8)[0])
        sounds = [read_sound(p + 16 + 16 * k) for k in range(3)]
        insts[p] = (lo, hi, rel, env, sounds)

    drums = []
    if num_drums:
        assert drums_ptr
        for i in range(num_drums):
            d = U('Q', drums_ptr + 8 * i)[0]
            rel, pan, loaded, _ = U('BBBB', d)
            snd = read_sound(d + 8)
            env = read_env(U('Q', d + 24)[0])
            drums.append((rel, pan, snd, env))

    # ---- write big-endian 32-bit body ----
    out = bytearray()
    def pad16():
        out.extend(b'\0' * (align(len(out), 16) - len(out)))
    out += b'\0' * 4                     # drums pointer, filled later
    out += b'\0' * (4 * num_inst)        # instrument pointers, filled later
    pad16()

    new_sample = {}
    for so in sample_order:
        s = samples[so]
        pos = len(out)
        new_sample[so] = pos
        out += b'\0' * 20
        pad16()
        book_pos = len(out)
        out += struct.pack('>ii', s['order'], s['npred']) + struct.pack('>%dh' % len(s['table']), *s['table'])
        pad16()
        loop_pos = len(out)
        out += struct.pack('>IIiI', *s['loop'])
        if s['state']:
            out += struct.pack('>16h', *s['state'])
        pad16()
        out[pos:pos + 20] = struct.pack('>IIIII', s['unk'], s['addr'], loop_pos, book_pos, s['len'])

    new_env = {}
    for eo in env_order:
        new_env[eo] = len(out)
        out += envelopes[eo]
        pad16()

    def sound_bytes(snd):
        so, tuning = snd
        return struct.pack('>If', new_sample[so] if so else 0, tuning)

    new_inst = {}
    for p, (lo, hi, rel, env, sounds) in insts.items():
        new_inst[p] = len(out)
        out += struct.pack('>BBBBI', 0, lo, hi, rel, new_env[env])
        for snd in sounds:
            out += sound_bytes(snd)
    pad16()

    for i, p in enumerate(inst_ptrs):
        struct.pack_into('>I', out, 4 + 4 * i, new_inst[p] if p else 0)

    if drums:
        drum_pos = []
        for rel, pan, snd, env in drums:
            drum_pos.append(len(out))
            out += struct.pack('>BBBB', rel, pan, 0, 0) + sound_bytes(snd) + struct.pack('>I', new_env[env])
        pad16()
        list_pos = len(out)
        for dp in drum_pos:
            out += struct.pack('>I', dp)
        pad16()
        struct.pack_into('>I', out, 0, list_pos)

    hdr = struct.pack('>IIII', num_inst, num_drums, shared, date)
    return hdr + bytes(out), (num_inst, num_drums, len(samples), len(envelopes))


def convert_ctl(path):
    data = open(path, 'rb').read()
    magic, entries, data_start = read_seqfile_header(data)
    banks = []
    stats = [0, 0, 0, 0]
    for off, ln in entries:
        bank = data[off:off + ln]
        new, st = convert_bank(bank[:16], bank[16:])
        banks.append(new)
        stats = [a + b for a, b in zip(stats, st)]
    hdr_len = align(4 + 8 * len(banks), 16)
    body = bytearray()
    new_entries = []
    for b in banks:
        new_entries.append((hdr_len + len(body), len(b)))
        body += b
    out = bytearray(write_seqfile_header(magic, new_entries))
    out += b'\0' * (hdr_len - len(out))
    out += body + b'\0'
    out += b'\0' * (align(len(out), 64) - len(out))
    open(path, 'wb').write(out)
    print(f'ctl: magic {magic}, {len(banks)} banks, {stats[0]} instrument slots, {stats[1]} drums, '
          f'{stats[2]} samples, {stats[3]} envelopes; {len(data)} -> {len(out)} bytes')


def convert_banksets(path):
    data = bytearray(open(path, 'rb').read())
    # table of one u16 offset per sequence; the first entry points just past the table
    (first,) = struct.unpack_from('<H', data, 0)
    count = first // 2
    assert first % 2 == 0 and 0 < count < 256, first
    for i in range(count):
        (v,) = struct.unpack_from('<H', data, 2 * i)
        struct.pack_into('>H', data, 2 * i, v)
    open(path, 'wb').write(data)
    print(f'bank_sets: {count} offsets swapped')


if __name__ == '__main__':
    kind, path = sys.argv[1], sys.argv[2]
    if kind in ('seq', 'tbl'):
        convert_flat(path, kind)
    elif kind == 'ctl':
        convert_ctl(path)
    elif kind == 'banksets':
        convert_banksets(path)
    else:
        sys.exit('unknown kind ' + kind)
