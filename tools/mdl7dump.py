#!/usr/bin/env python3
# mdl7dump - prints every part of a GameStudio MDL7 file (bones, groups, skins, deformers, frames, bone matrices)
# layout after Assimp's MDL loader (BSD-3); used to learn the bone section byte by byte
import struct, sys
b = open(sys.argv[1], 'rb').read(); full = '-v' in sys.argv
ident, ver, nb, ng, dsize, ent, med = struct.unpack_from('<4siIIIii', b, 0)
names = ['bone', 'skin', 'color', 'material', 'skinpoint', 'triangle', 'mainvertex', 'framevertex', 'bonetrans', 'frame']
S = dict(zip(names, struct.unpack_from('<10H', b, 28)))
print(ident, 'version', ver, 'bones', nb, 'groups', ng, 'data_size', dsize, 'file', len(b), 'entlump', ent, 'medlump', med)
print('struct sizes', S)
p = 48
bones = []
for i in range(nb):
    par, = struct.unpack_from('<H', b, p); pad = b[p+2:p+4]; x, y, z = struct.unpack_from('<3f', b, p+4)
    nm = b[p+16:p+S['bone']].split(b'\0')[0].decode('latin1')
    bones.append((par, x, y, z, nm))
    if full or i < 8: print(' bone %2d parent %5d pad %s pos %8.3f %8.3f %8.3f %r' % (i, par if par != 0xffff else -1, pad.hex(), x, y, z, nm))
    p += S['bone']
for g in range(ng):
    typ, defs, maxw, unused, gsize = struct.unpack_from('<BbbbI', b, p)
    gname = b[p+8:p+24].split(b'\0')[0].decode('latin1')
    nsk, nst, ntri, nv, nf = struct.unpack_from('<5i', b, p+24)
    print('group %d typ %d deformers %d max_weights %d unused %d size %d name %r skins %d skinpoints %d tris %d verts %d frames %d' % (g, typ, defs, maxw, unused, gsize, gname, nsk, nst, ntri, nv, nf))
    gstart = p; p += 44
    for s in range(nsk):
        typ_s, w, h = struct.unpack_from('<iii', b, p); tn = b[p+12:p+28].split(b'\0')[0]
        base = typ_s & 7; mip = typ_s & 8; mat = typ_s & 0x10; asc = typ_s & 0x20; rgb = typ_s & 0x80
        p += S['skin']
        bpp = {0: 1, 1: 1, 2: 2, 3: 2, 4: 3, 5: 4, 6: 3, 7: 4}.get(base, 0)
        size = 0
        if base == 6: size = w                                        # dds: width holds the byte length
        elif base == 7: size = 0                                    # external file
        else: size = w * h * bpp + ((w * h * bpp) // 3 if mip else 0)
        if base not in (6, 7) and mip: size = sum((w >> k) * (h >> k) * bpp for k in range(4))
        print('  skin %d type 0x%02x (base %d mip %d mat %d asc %d) %dx%d name %r pixel bytes %d' % (s, typ_s, base, bool(mip), bool(mat), bool(asc), w, h, tn, size))
        p += size
        if mat: p += S['material']
        if asc: p += 4 + struct.unpack_from('<i', b, p)[0]
    st = struct.unpack_from('<%df' % (nst * 2), b, p); p += nst * S['skinpoint']
    print('  skinpoints u %.3f..%.3f v %.3f..%.3f' % (min(st[0::2] or [0]), max(st[0::2] or [0]), min(st[1::2] or [0]), max(st[1::2] or [0])))
    tri0 = b[p:p+S['triangle']]; print('  tri0', tri0.hex()); p += ntri * S['triangle']
    vb = {}
    for v in range(nv):
        x, y, z, bi = struct.unpack_from('<3fH', b, p + v * S['mainvertex'])
        vb[bi] = vb.get(bi, 0) + 1
        if v < 3: print('  vert %d %8.3f %8.3f %8.3f bone %d rest %s' % (v, x, y, z, bi, b[p+v*S['mainvertex']+14:p+(v+1)*S['mainvertex']].hex()))
    print('  verts per bone', dict(sorted(vb.items())[:12]), '...' if len(vb) > 12 else '')
    p += nv * S['mainvertex']
    for f in range(nf):
        fn = b[p:p+16].split(b'\0')[0].decode('latin1'); fvc, ftc = struct.unpack_from('<II', b, p+16)
        q = p + S['frame']
        if full or f < 3 or f == nf - 1:
            print('  frame %d %r framevertices %d bonematrices %d' % (f, fn, fvc, ftc))
            if fvc: print('    fv0', b[q:q+S['framevertex']].hex())
        r = q + fvc * S['framevertex']
        if (full or f < 1) and ftc:
            for t in range(min(ftc, 3 if not full else ftc)):
                m = struct.unpack_from('<16f', b, r + t * S['bonetrans']); bi, = struct.unpack_from('<H', b, r + t * S['bonetrans'] + 64)
                print('    bone %d m' % bi, ' '.join('%.3f' % x for x in m))
        p = r + ftc * S['bonetrans']
    for d in range(defs if defs > 0 else 0):
        dv, dt, u1, u2, gi, el, dsz = struct.unpack_from('<bbbbiii', b, p)
        print('  deformer %d version %d type %d group %d elements %d size %d' % (d, dv, dt, gi, el, dsz)); p += 16
        for e in range(el):
            ei, = struct.unpack_from('<i', b, p); en = b[p+4:p+24].split(b'\0')[0].decode('latin1'); nw, = struct.unpack_from('<i', b, p+24)
            ws = struct.unpack_from('<%d' % (nw * 2) + 'if' * 0, b, p) if False else None
            if e < 3: print('   element %d bone %d %r weights %d first %s' % (e, ei, en, nw, [struct.unpack_from('<if', b, p+28+k*8) for k in range(min(3, nw))]))
            p += 28 + nw * 8
    print('  group end at', p, '(declared start+size', gstart + gsize, ')')
print('end', p, 'of', len(b), 'left', len(b) - p)
