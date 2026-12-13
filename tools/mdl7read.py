# mdl7read - loads an MDL7 (one or more groups) into plain python lists: bones, verts, bone index per vert, weights, frames of 4x4 matrices
import struct
def load(path):
    b = open(path, 'rb').read()
    _, ver, nb, ng, dsize, ent, med = struct.unpack_from('<4siIIIii', b, 0)
    S = dict(zip(['bone','skin','color','material','skinpoint','triangle','mainvertex','framevertex','bonetrans','frame'], struct.unpack_from('<10H', b, 28)))
    p = 48; bones = []
    for i in range(nb):
        par, = struct.unpack_from('<H', b, p); x, y, z = struct.unpack_from('<3f', b, p+4)
        bones.append(dict(parent=-1 if par == 0xffff else par, pos=(x, y, z), name=b[p+16:p+S['bone']].split(b'\0')[0].decode('latin1'))); p += S['bone']
    groups = []
    for g in range(ng):
        typ, defs, maxw, _, gsize = struct.unpack_from('<BbbbI', b, p)
        nsk, nst, ntri, nv, nf = struct.unpack_from('<5i', b, p+24); p += 44
        for s in range(nsk):
            t, w, h = struct.unpack_from('<iii', b, p); p += S['skin']; base = t & 7
            if base == 6: p += w
            elif base != 7:
                bpp = {0:1,1:1,2:2,3:2,4:3,5:4}.get(base, 0)
                p += sum((w >> k) * (h >> k) * bpp for k in range(4 if t & 8 else 1))
            if t & 0x10: p += S['material']
            if t & 0x20: p += 4 + struct.unpack_from('<i', b, p)[0]
        st = [struct.unpack_from('<2f', b, p + i * S['skinpoint']) for i in range(nst)]; p += nst * S['skinpoint']
        tris = [struct.unpack_from('<3H3Hi', b, p + i * S['triangle']) for i in range(ntri)]; p += ntri * S['triangle']
        verts = []; vbone = []; vnorm = []
        for v in range(nv):
            x, y, z, bi = struct.unpack_from('<3fH', b, p + v * S['mainvertex']); verts.append((x, y, z)); vbone.append(bi)
            vnorm.append(struct.unpack_from('<3f', b, p + v * S['mainvertex'] + 14) if S['mainvertex'] >= 26 else None)
        p += nv * S['mainvertex']
        frames = []
        for f in range(nf):
            fn = b[p:p+16].split(b'\0')[0].decode('latin1'); fvc, ftc = struct.unpack_from('<II', b, p+16); q = p + S['frame'] + fvc * S['framevertex']
            mats = {}
            for t in range(ftc):
                m = struct.unpack_from('<16f', b, q + t * S['bonetrans']); bi, = struct.unpack_from('<H', b, q + t * S['bonetrans'] + 64); mats[bi] = m
            frames.append((fn, mats)); p = q + ftc * S['bonetrans']
        weights = [[] for _ in range(nv)]
        for d in range(max(defs, 0)):
            dv, dt, _, _, gi, el, dsz = struct.unpack_from('<bbbbiii', b, p); p += 16
            for e in range(el):
                ei, = struct.unpack_from('<i', b, p); nw, = struct.unpack_from('<i', b, p+24); p += 28
                for k in range(nw):
                    vi, w = struct.unpack_from('<if', b, p + k * 8); weights[vi].append((ei, w))
                p += nw * 8
        groups.append(dict(st=st, tris=tris, verts=verts, vbone=vbone, vnorm=vnorm, frames=frames, weights=weights, maxw=maxw, deformers=defs))
    return dict(bones=bones, groups=groups, end=p, dsize=dsize)
