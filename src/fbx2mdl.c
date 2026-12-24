// fbx2mdl - FBX (characters, props, animations) -> 3D GameStudio MDL5 (baked) or MDL7 (--bones)
// Copyright (c) 2026 Jason Dube - zlib licence. Uses ufbx (MIT / public domain) for FBX and stb_image (public domain) for textures.
// https://github.com/nitroengine/fbx2mdl
//
//   fbx2mdl model.fbx [anim.fbx[:name] ...] [-o out.mdl] [--fps N] [--size N] [--scale S] [--root-motion] [--bones]
//
// Default: animation is BAKED into vertex frames (MDL5): every clip becomes frames named
// <clip>1, <clip>2, ... which ent_animate(me, "<clip>", percent, ANM_CYCLE) plays.
// --bones writes MDL7 with the real skeleton instead (see write_mdl7).
// Extra FBX files give extra clips by bone NAME (e.g. Mixamo "without skin" downloads onto the same rig).
// Units: GameStudio quants = inches. Axes: GameStudio x forward, y left, z up (the model faces +x).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include "ufbx.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "stb_image.h"
#include "normals162.h"

#define MAX_CLIPS 64
#define MDL_MAX 32767

static void die(const char* fmt, const char* a) { fprintf(stderr, "fbx2mdl: "); fprintf(stderr, fmt, a); fprintf(stderr, "\n"); exit(1); }
static void* xalloc(size_t n) { void* p = calloc(1, n ? n : 1); if (!p) die("out of memory%s", ""); return p; }

typedef struct { float x, y, z; } V3;

// ---------------------------------------------------------------- loading
static ufbx_scene* load(const char* path)
{
	ufbx_load_opts o; memset(&o, 0, sizeof o);
	o.target_axes = ufbx_axes_right_handed_y_up;
	o.target_unit_meters = 0.0254;                       // 1 unit = 1 inch = 1 quant
	o.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
	o.clean_skin_weights = true;
	ufbx_error err;
	FILE* f = fopen(path, "rb");                         // opened here, not by ufbx: it wants UTF-8 names, Windows gives "Müller" in its own letters
	if (!f) die("can't open %s", path);
	ufbx_scene* s = ufbx_load_stdio(f, &o, &err);
	fclose(f);
	if (!s) { char buf[512]; ufbx_format_error(buf, sizeof buf, &err); fprintf(stderr, "fbx2mdl: can't read %s\n%s\n", path, buf); exit(1); }
	return s;
}

// a clip: which scene's animation drives it, and its time span
typedef struct {
	char name[16];
	ufbx_scene* src;          // the scene whose nodes/animation are sampled (by bone name when not the model's own)
	ufbx_anim* anim;
	double t0, t1;
	int frames;
	ufbx_node* hips_src;      // another file's animation: its root bone moves the model's, scaled by height
	double hips_k;
} Clip;

// the root bone of a skeleton: "Hips" by name, else the highest bone
static ufbx_node* hips_of(ufbx_scene* s)
{
	ufbx_node* best = NULL; int bd = 1 << 30;
	for (size_t i = 0; i < s->nodes.count; i++) {
		ufbx_node* n = s->nodes.data[i];
		const char* h = strstr(n->name.data, "Hips"); if (!h) h = strstr(n->name.data, "hips");
		if (h && !strcmp(h + 4, "")) return n;
		if (n->bone && (int)n->node_depth < bd) { bd = (int)n->node_depth; best = n; }
	}
	return best;
}

static void clip_name_from(const char* in, char* out)            // letters only, lowercase, max 10 ("Walking(2).fbx" -> "walking")
{
	const char* b = strrchr(in, '/'); if (!b) b = strrchr(in, '\\'); b = b ? b + 1 : in;
	int n = 0;
	for (const char* p = b; *p && *p != '.' && n < 10; p++) if (isalpha((unsigned char)*p)) out[n++] = (char)tolower((unsigned char)*p);
	out[n] = 0;
	if (!n) strcpy(out, "anim");
}

// ---------------------------------------------------------------- posing
static ufbx_scene* g_model;
static ufbx_matrix* g_world;              // per model node, this frame
static int* g_done;

static ufbx_transform local_of(ufbx_node* n, const Clip* c, double t)
{
	if (!c || n->is_root) return n->local_transform;
	if (c->src == g_model) return ufbx_evaluate_transform(c->anim, n, t);
	ufbx_node* m = ufbx_find_node(c->src, n->name.data);           // same bone in the animation file
	if (!m) return n->local_transform;
	ufbx_transform a = ufbx_evaluate_transform(c->anim, m, t);
	ufbx_transform r = n->local_transform;                          // keep OUR bone lengths: take only the turn ...
	r.rotation = a.rotation;
	if (m == c->hips_src) {                                         // ... except the hips, which also move (scaled to our size)
		r.translation.x = a.translation.x * c->hips_k; r.translation.y = a.translation.y * c->hips_k; r.translation.z = a.translation.z * c->hips_k;
	}
	return r;
}

static const ufbx_matrix* world_of(ufbx_node* n, const Clip* c, double t)
{
	if (g_done[n->typed_id]) return &g_world[n->typed_id];
	ufbx_transform lt = local_of(n, c, t);
	ufbx_matrix l = ufbx_transform_to_matrix(&lt);
	if (n->parent) { const ufbx_matrix* p = world_of(n->parent, c, t); g_world[n->typed_id] = ufbx_matrix_mul(p, &l); }
	else g_world[n->typed_id] = l;
	g_done[n->typed_id] = 1;
	return &g_world[n->typed_id];
}

// ---------------------------------------------------------------- the model's pieces
typedef struct { ufbx_node* node; ufbx_mesh* mesh; int base; } Part;   // base = first model vertex of this part
static Part* parts; static int nparts;
static int nverts;                       // model vertices (= every part's control points)
static V3* pose;                         // this frame's positions, GameStudio axes

static void pose_model(const Clip* c, double t)
{
	memset(g_done, 0, sizeof(int) * g_model->nodes.count);
	for (int p = 0; p < nparts; p++) {
		Part* P = &parts[p]; ufbx_mesh* m = P->mesh;
		ufbx_skin_deformer* skin = m->skin_deformers.count ? m->skin_deformers.data[0] : NULL;
		ufbx_matrix rigid = ufbx_matrix_mul(world_of(P->node, c, t), &P->node->geometry_to_node);
		for (size_t v = 0; v < m->vertices.count; v++) {
			ufbx_vec3 src = m->vertices.data[v], out;
			ufbx_skin_vertex sv; int skinned = 0;
			if (skin && v < skin->vertices.count) { sv = skin->vertices.data[v]; skinned = sv.num_weights > 0; }
			if (skinned) {
				double x = 0, y = 0, z = 0, wsum = 0;
				for (uint32_t i = 0; i < sv.num_weights; i++) {
					ufbx_skin_weight w = skin->weights.data[sv.weight_begin + i];
					ufbx_skin_cluster* cl = skin->clusters.data[w.cluster_index];
					if (!cl->bone_node) continue;
					ufbx_matrix bm = ufbx_matrix_mul(world_of(cl->bone_node, c, t), &cl->geometry_to_bone);
					ufbx_vec3 q = ufbx_transform_position(&bm, src);
					x += q.x * w.weight; y += q.y * w.weight; z += q.z * w.weight; wsum += w.weight;
				}
				if (wsum > 1e-6) { out.x = x / wsum; out.y = y / wsum; out.z = z / wsum; }
				else out = ufbx_transform_position(&rigid, src);
			} else out = ufbx_transform_position(&rigid, src);
			// FBX (y up, faces +z, right-handed) -> GameStudio (x forward, y left, z up)
			V3 g = { (float)out.z, (float)out.x, (float)out.y };
			pose[P->base + v] = g;
		}
	}
}

// ---------------------------------------------------------------- the skin (texture atlas)
typedef struct { ufbx_texture* tex; ufbx_material* mat; int x0, y0, w, h; } Slot;
static Slot slots[64]; static int nslots;
static int sw, sh; static unsigned char* skin;     // RGBA atlas
static int skin_alpha;

static unsigned char* load_texture(ufbx_texture* t, const char* fbxdir, int* w, int* h)
{
	int n;
	if (t->content.size) { unsigned char* px = stbi_load_from_memory(t->content.data, (int)t->content.size, w, h, &n, 4); if (px) return px; }
	const char* names[3] = { t->filename.data, t->relative_filename.data, t->absolute_filename.data };
	for (int i = 0; i < 3; i++) {
		if (!names[i] || !names[i][0]) continue;
		unsigned char* px = stbi_load(names[i], w, h, &n, 4); if (px) return px;
		char buf[2048]; const char* b = strrchr(names[i], '/'); const char* b2 = strrchr(names[i], '\\'); if (b2 > b) b = b2;
		snprintf(buf, sizeof buf, "%s/%s", fbxdir, b ? b + 1 : names[i]);
		px = stbi_load(buf, w, h, &n, 4); if (px) return px;
	}
	return NULL;
}

static ufbx_texture* tex_of(ufbx_material* m)
{
	if (!m) return NULL;
	if (m->pbr.base_color.texture) return m->pbr.base_color.texture;
	return m->fbx.diffuse_color.texture;
}

static int slot_of(ufbx_material* m)
{
	ufbx_texture* t = tex_of(m);
	for (int i = 0; i < nslots; i++) if (slots[i].tex == t && (t || slots[i].mat == m)) return i;
	if (nslots == 64) return 0;
	slots[nslots].tex = t; slots[nslots].mat = m;
	return nslots++;
}

static void build_skin(const char* fbxdir, int maxsize)
{
	if (!nslots) { slots[0].tex = NULL; slots[0].mat = NULL; nslots = 1; }
	int cols = 1; while (cols * cols < nslots) cols++;
	int rows = (nslots + cols - 1) / cols;
	unsigned char** img = xalloc(sizeof(void*) * nslots); int* iw = xalloc(sizeof(int) * nslots); int* ih = xalloc(sizeof(int) * nslots);
	int big = 8;
	for (int i = 0; i < nslots; i++) {
		if (slots[i].tex) img[i] = load_texture(slots[i].tex, fbxdir, &iw[i], &ih[i]);
		if (slots[i].tex && !img[i]) fprintf(stderr, "fbx2mdl: texture not found: %s (using the material colour)\n", slots[i].tex->filename.data);
		if (img[i]) { if (iw[i] > big) big = iw[i]; if (ih[i] > big) big = ih[i]; }
	}
	// one texture: keep its own size; several: a grid of equal squares
	int cell = big; if (cell * cols > maxsize) cell = maxsize / cols; if (cell * rows > maxsize) cell = maxsize / rows;
	cell &= ~7; if (cell < 8) cell = 8;
	if (nslots == 1 && img[0]) {
		int w = iw[0], h = ih[0]; float k = 1;
		if (w > maxsize || h > maxsize) k = (float)maxsize / (w > h ? w : h);
		sw = ((int)(w * k) + 7) & ~7; sh = ((int)(h * k) + 7) & ~7;
		if (sw < 8) sw = 8; if (sh < 8) sh = 8;
	} else { sw = cell * cols; sh = cell * rows; }
	skin = xalloc((size_t)sw * sh * 4);
	for (int i = 0; i < nslots; i++) {
		Slot* S = &slots[i];
		if (nslots == 1) { S->x0 = 0; S->y0 = 0; S->w = sw; S->h = sh; }
		else { S->x0 = (i % cols) * cell; S->y0 = (i / cols) * cell; S->w = cell; S->h = cell; }
		for (int y = 0; y < S->h; y++) for (int x = 0; x < S->w; x++) {
			unsigned char* d = &skin[((size_t)(S->y0 + y) * sw + S->x0 + x) * 4];
			if (img[i]) {                                                     // bilinear-ish: nearest of a box
				int sx = (int)((x + 0.5f) * iw[i] / S->w), sy = (int)((y + 0.5f) * ih[i] / S->h);
				memcpy(d, &img[i][((size_t)sy * iw[i] + sx) * 4], 4);
			} else {
				ufbx_vec4 c = { 0.7, 0.7, 0.7, 1 };
				if (S->mat && S->mat->fbx.diffuse_color.has_value) c = S->mat->fbx.diffuse_color.value_vec4;
				if (S->mat && S->mat->pbr.base_color.has_value) c = S->mat->pbr.base_color.value_vec4;
				d[0] = (unsigned char)(fmin(1, fmax(0, c.x)) * 255); d[1] = (unsigned char)(fmin(1, fmax(0, c.y)) * 255);
				d[2] = (unsigned char)(fmin(1, fmax(0, c.z)) * 255); d[3] = 255;
			}
			if (d[3] < 250) skin_alpha = 1;
		}
		if (img[i]) stbi_image_free(img[i]);
	}
	free(img); free(iw); free(ih);
}

// ---------------------------------------------------------------- writing
static FILE* out;
static void w32(int v) { fwrite(&v, 4, 1, out); }
static void wf(float v) { fwrite(&v, 4, 1, out); }
static void w16(int v) { short s = (short)v; fwrite(&s, 2, 1, out); }
static void wu16(unsigned v) { unsigned short s = (unsigned short)v; fwrite(&s, 2, 1, out); }
static void w8(int v) { unsigned char c = (unsigned char)v; fwrite(&c, 1, 1, out); }

static int normal_index(V3 n)
{
	int best = 0; float bd = -2;
	for (int i = 0; i < 162; i++) { float d = n.x * lightnormals[i][0] + n.y * lightnormals[i][1] + n.z * lightnormals[i][2]; if (d > bd) { bd = d; best = i; } }
	return best;
}

static void write_skin_level(const unsigned char* px, int w, int h, int bpp)
{
	for (int i = 0; i < w * h; i++) { const unsigned char* p = &px[i * 4]; w8(p[2]); w8(p[1]); w8(p[0]); if (bpp == 4) w8(p[3]); }  // Intel order: blue, green, red (, alpha)
}

static unsigned char* half(const unsigned char* px, int w, int h)
{
	unsigned char* o = xalloc((size_t)(w / 2) * (h / 2) * 4);
	for (int y = 0; y < h / 2; y++) for (int x = 0; x < w / 2; x++) for (int c = 0; c < 4; c++)
		o[((size_t)y * (w / 2) + x) * 4 + c] = (unsigned char)((px[((size_t)(2 * y) * w + 2 * x) * 4 + c] + px[((size_t)(2 * y) * w + 2 * x + 1) * 4 + c] +
		                                                       px[((size_t)(2 * y + 1) * w + 2 * x) * 4 + c] + px[((size_t)(2 * y + 1) * w + 2 * x + 1) * 4 + c] + 2) / 4);
	return o;
}

// ---------------------------------------------------------------- MDL7 with real bones (--bones)
// Layout learnt from GameStudio's own humanoid.mdl / turret.mdl and checked against the engine:
// bones = parent (0xffff = none) + head position relative to the parent's head (roots: absolute) + name;
// every point stores its rest position and ONE bone (its strongest); a deformer after the group holds up to 4 weights (Pro);
// each frame stores one 4x4 matrix per bone (row-major, v' = v * W), chained: W_bone = M_bone * W_parent; identity = rest.
typedef struct { double m[4][4]; } M4;
static M4 m4_mul(const M4* a, const M4* b) { M4 r; for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) { double t = 0; for (int k = 0; k < 4; k++) t += a->m[i][k] * b->m[k][j]; r.m[i][j] = t; } return r; }
static M4 m4_affine_inv(const M4* a)            // row-vector affine: rows 0-2 = linear part, row 3 = translation
{
	double* m = (double*)a->m; M4 r; memset(&r, 0, sizeof r);
	double a00 = m[0], a01 = m[1], a02 = m[2], a10 = m[4], a11 = m[5], a12 = m[6], a20 = m[8], a21 = m[9], a22 = m[10];
	double det = a00 * (a11 * a22 - a12 * a21) - a01 * (a10 * a22 - a12 * a20) + a02 * (a10 * a21 - a11 * a20);
	if (fabs(det) < 1e-12) det = 1e-12;
	double id = 1.0 / det;
	r.m[0][0] = (a11 * a22 - a12 * a21) * id; r.m[0][1] = (a02 * a21 - a01 * a22) * id; r.m[0][2] = (a01 * a12 - a02 * a11) * id;
	r.m[1][0] = (a12 * a20 - a10 * a22) * id; r.m[1][1] = (a00 * a22 - a02 * a20) * id; r.m[1][2] = (a02 * a10 - a00 * a12) * id;
	r.m[2][0] = (a10 * a21 - a11 * a20) * id; r.m[2][1] = (a01 * a20 - a00 * a21) * id; r.m[2][2] = (a00 * a11 - a01 * a10) * id;
	for (int j = 0; j < 3; j++) r.m[3][j] = -(m[12] * r.m[0][j] + m[13] * r.m[1][j] + m[14] * r.m[2][j]);
	r.m[3][3] = 1;
	return r;
}
// an FBX (column-vector) matrix -> GameStudio row-vector matrix: axes (x,y,z)gs = (z,x,y)fbx, translation scaled
static M4 to_gs(const ufbx_matrix* f, double scale)
{
	static const int P[3] = { 2, 0, 1 };                 // gs axis i comes from fbx axis P[i]
	M4 r; memset(&r, 0, sizeof r);
	for (int i = 0; i < 3; i++) for (int j = 0; j < 3; j++) r.m[j][i] = f->cols[P[j]].v[P[i]];   // linear part, transposed for rows
	for (int i = 0; i < 3; i++) r.m[3][i] = f->cols[3].v[P[i]] * scale;
	r.m[3][3] = 1;
	return r;
}
static V3 fbx_pt_to_gs(ufbx_vec3 p, double scale) { V3 g = { (float)(p.z * scale), (float)(p.x * scale), (float)(p.y * scale) }; return g; }

static void wname(const char* s, int n) { char b[64]; memset(b, 0, sizeof b); strncpy(b, s, n - 1); fwrite(b, n, 1, out); }

static int write_mdl7(const char* outname, const int* tri, const int* triuv, int ntris, const short* uvs, int nuv,
                      Clip* clips, int nclips, float fps, float scale, const V3* drifts)
{
	int nn = (int)g_model->nodes.count;
	int* bone_of = xalloc(sizeof(int) * nn); for (int i = 0; i < nn; i++) bone_of[i] = -1;
	ufbx_matrix* bindinv = xalloc(sizeof(ufbx_matrix) * nn);     // rest space -> bone space, per node
	char* isbone = xalloc(nn);
	// 1. which nodes are bones: every skin cluster's bone; meshes without a skin ride on their own node
	for (int p = 0; p < nparts; p++) {
		ufbx_mesh* m = parts[p].mesh; ufbx_skin_deformer* sk = m->skin_deformers.count ? m->skin_deformers.data[0] : NULL;
		ufbx_matrix g2w_inv = ufbx_matrix_invert(&parts[p].node->geometry_to_world);
		if (sk) for (size_t c = 0; c < sk->clusters.count; c++) {
			ufbx_skin_cluster* cl = sk->clusters.data[c]; if (!cl->bone_node) continue;
			int id = cl->bone_node->typed_id;
			if (!isbone[id]) { isbone[id] = 1; bindinv[id] = ufbx_matrix_mul(&cl->geometry_to_bone, &g2w_inv); }
		}
		int id = parts[p].node->typed_id;
		if (!isbone[id] && (!sk || sk->clusters.count == 0 || 1)) {
			// the mesh's own node, for its unweighted points (and for meshes with no skin at all)
			isbone[id] = 2; bindinv[id] = ufbx_matrix_invert(&parts[p].node->node_to_world);
		}
	}
	// order: parents first (by depth), then file order
	int nb = 0; ufbx_node** bn = xalloc(sizeof(void*) * nn);
	for (uint32_t depth = 0; depth < 256 && nb < nn; depth++)
		for (int i = 0; i < nn; i++) if (isbone[i] && g_model->nodes.data[i]->node_depth == depth) { bone_of[i] = nb; bn[nb++] = g_model->nodes.data[i]; }
	if (nb > 255) { fprintf(stderr, "fbx2mdl: %d bones - too many for GameStudio\n", nb); return 1; }
	int* bparent = xalloc(sizeof(int) * nb);
	for (int b = 0; b < nb; b++) { bparent[b] = -1; for (ufbx_node* q = bn[b]->parent; q; q = q->parent) if (bone_of[q->typed_id] >= 0) { bparent[b] = bone_of[q->typed_id]; break; } }
	// bone names: without a "xxx:" prefix (mixamorig:), at most 19 letters, unique
	char (*names)[20] = xalloc(20 * (size_t)nb);
	for (int b = 0; b < nb; b++) {
		const char* nm = bn[b]->name.data; const char* c = strrchr(nm, ':'); if (c && c[1]) nm = c + 1;
		snprintf(names[b], 20, "%s", nm[0] ? nm : "bone");
		if (strlen(names[b]) < 3) snprintf(names[b], 20, "bone_%s", nm);
		for (int o = 0; o < b; o++) if (!strcmp(names[o], names[b])) { char t[20]; snprintf(t, 20, "%.14s~%d", names[b], b); strcpy(names[b], t); o = -1; }
	}
	// rest heads (GameStudio units)
	V3* head = xalloc(sizeof(V3) * nb);
	for (int b = 0; b < nb; b++) { ufbx_matrix bw = ufbx_matrix_invert(&bindinv[bn[b]->typed_id]); head[b] = fbx_pt_to_gs(bw.cols[3], scale); }

	// 2. points: rest position, strongest bone, up to 4 weights
	V3* rest = xalloc(sizeof(V3) * nverts); int* vb = xalloc(sizeof(int) * nverts);
	int (*wb)[4] = xalloc(sizeof(int) * 4 * (size_t)nverts); float (*ww)[4] = xalloc(sizeof(float) * 4 * (size_t)nverts); int* wn = xalloc(sizeof(int) * nverts);
	int weighted = 0;
	for (int p = 0; p < nparts; p++) {
		ufbx_mesh* m = parts[p].mesh; ufbx_skin_deformer* sk = m->skin_deformers.count ? m->skin_deformers.data[0] : NULL;
		for (size_t v = 0; v < m->vertices.count; v++) {
			int gi = parts[p].base + (int)v;
			rest[gi] = fbx_pt_to_gs(ufbx_transform_position(&parts[p].node->geometry_to_world, m->vertices.data[v]), scale);
			int n = 0; int bb[4]; float bw[4];
			if (sk && v < sk->vertices.count) {
				ufbx_skin_vertex sv = sk->vertices.data[v];
				for (uint32_t i = 0; i < sv.num_weights; i++) {
					ufbx_skin_weight w = sk->weights.data[sv.weight_begin + i];
					ufbx_skin_cluster* cl = sk->clusters.data[w.cluster_index];
					if (!cl->bone_node || w.weight <= 0) continue;
					int b = bone_of[cl->bone_node->typed_id]; float x = (float)w.weight;
					int slot = n < 4 ? n++ : 3;                                   // keep the 4 strongest, strongest first
					if (slot == 3 && n == 4 && i >= 4 && x <= bw[3]) continue;
					bb[slot] = b; bw[slot] = x;
					for (int k = slot; k > 0 && bw[k] > bw[k - 1]; k--) { float t = bw[k]; bw[k] = bw[k - 1]; bw[k - 1] = t; int u = bb[k]; bb[k] = bb[k - 1]; bb[k - 1] = u; }
				}
			}
			if (!n) { bb[0] = bone_of[parts[p].node->typed_id]; bw[0] = 1; n = 1; }
			float sum = 0; for (int k = 0; k < n; k++) sum += bw[k];
			for (int k = 0; k < n; k++) { wb[gi][k] = bb[k]; ww[gi][k] = bw[k] / sum; }
			wn[gi] = n; vb[gi] = bb[0]; if (n > 1) weighted = 1;
		}
	}
	// rest normals (from the source winding = outward)
	V3* nrm = xalloc(sizeof(V3) * nverts);
	for (int i = 0; i < ntris; i++) {
		V3 a = rest[tri[i * 3]], b = rest[tri[i * 3 + 1]], c = rest[tri[i * 3 + 2]];
		V3 e0 = { b.x - a.x, b.y - a.y, b.z - a.z }, e1 = { c.x - a.x, c.y - a.y, c.z - a.z };
		V3 fn = { e0.y * e1.z - e0.z * e1.y, e0.z * e1.x - e0.x * e1.z, e0.x * e1.y - e0.y * e1.x };
		for (int q = 0; q < 3; q++) { V3* n = &nrm[tri[i * 3 + q]]; n->x += fn.x; n->y += fn.y; n->z += fn.z; }
	}

	out = fopen(outname, "wb");
	if (!out) die("can't write %s", outname);
	// header (48 bytes); data_size is patched at the end
	fwrite("MDL7", 4, 1, out); w32(0); w32(nb); w32(1); w32(0); w32(0); w32(0);
	w16(36); w16(28); w16(16); w16(68); w16(8); w16(26); w16(26); w16(26); w16(68); w16(24);
	for (int b = 0; b < nb; b++) {
		V3 h = head[b]; if (bparent[b] >= 0) { V3 ph = head[bparent[b]]; h.x -= ph.x; h.y -= ph.y; h.z -= ph.z; }
		wu16(bparent[b] < 0 ? 0xffff : (unsigned)bparent[b]); w16(0); wf(h.x); wf(h.y); wf(h.z); wname(names[b], 20);
	}
	int nframes = 0; for (int i = 0; i < nclips; i++) nframes += clips[i].frames; if (!nclips) nframes = 1;
	long gstart = ftell(out);
	w8(1); w8(1); w8(4); w8(0); w32(0);                  // group: type, deformers, max weights; size patched below
	wname("", 16); w32(1); w32(nuv); w32(ntris); w32(nverts); w32(nframes);
	// skin: same pixels as MDL5 (888 / 8888 with 3 mipmaps)
	int bpp = skin_alpha ? 4 : 3;
	w32(skin_alpha ? 13 : 12); w32(sw); w32(sh); wname("skin", 16);
	write_skin_level(skin, sw, sh, bpp);
	unsigned char* lv = skin; int lw = sw, lh = sh;
	for (int m = 0; m < 3; m++) { unsigned char* nx = half(lv, lw, lh); if (lv != skin) free(lv); lv = nx; lw /= 2; lh /= 2; write_skin_level(lv, lw, lh, bpp); }
	if (lv != skin) free(lv);
	for (int i = 0; i < nuv; i++) { wf((uvs[i * 2] + 0.5f) / sw); wf((uvs[i * 2 + 1] + 0.5f) / sh); }
	for (int i = 0; i < ntris; i++) {
		w16(tri[i * 3]); w16(tri[i * 3 + 2]); w16(tri[i * 3 + 1]);
		w16(triuv[i * 3]); w16(triuv[i * 3 + 2]); w16(triuv[i * 3 + 1]); w32(0);
		w16(nuv - 1); w16(nuv - 1); w16(nuv - 1); w32(-1);
	}
	for (int v = 0; v < nverts; v++) {
		V3 n = nrm[v]; float l = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z); if (l > 0) { n.x /= l; n.y /= l; n.z /= l; } else n.z = 1;
		wf(rest[v].x); wf(rest[v].y); wf(rest[v].z); wu16(vb[v]); wf(-n.x); wf(-n.y); wf(-n.z);   // MDL7 normals follow the stored winding (as in humanoid.mdl)
	}
	// frames: one matrix per bone
	M4* W = xalloc(sizeof(M4) * nb);
	for (int ci = nclips ? 0 : -1; ci < nclips; ci++) {
		int n = ci < 0 ? 1 : clips[ci].frames;
		double len = ci < 0 ? 1 : clips[ci].t1 - clips[ci].t0; if (len < 1e-6) len = 1e-6;
		for (int k = 0; k < n; k++) {
			Clip* c = ci < 0 ? NULL : &clips[ci]; double t = c ? c->t0 + k / (double)fps : 0;
			memset(g_done, 0, sizeof(int) * g_model->nodes.count);
			float u = (float)((k / (double)fps) / len);
			for (int b = 0; b < nb; b++) {
				ufbx_matrix sm = ufbx_matrix_mul(world_of(bn[b], c, t), &bindinv[bn[b]->typed_id]);
				W[b] = to_gs(&sm, scale);
				if (c) { W[b].m[3][0] -= drifts[ci].x * scale * u; W[b].m[3][1] -= drifts[ci].y * scale * u; }
			}
			char fname[16]; memset(fname, 0, 16);
			if (!c) strcpy(fname, "base1"); else snprintf(fname, 16, "%.11s%d", c->name, (k + 1) % 1000);
			fwrite(fname, 16, 1, out); w32(0); w32(nb);
			for (int b = 0; b < nb; b++) {
				M4 M = W[b];
				if (bparent[b] >= 0) { M4 pi = m4_affine_inv(&W[bparent[b]]); M = m4_mul(&W[b], &pi); }
				for (int i = 0; i < 4; i++) for (int j = 0; j < 4; j++) wf((float)M.m[i][j]);
				wu16(b); w16(0);
			}
		}
	}
	long gend = ftell(out);
	// deformer: the weights, per bone
	int* cnt = xalloc(sizeof(int) * nb);
	for (int v = 0; v < nverts; v++) for (int k = 0; k < wn[v]; k++) cnt[wb[v][k]]++;
	int dsize = 0; for (int b = 0; b < nb; b++) dsize += 28 + 8 * cnt[b];
	w8(0); w8(0); w8(0); w8(0); w32(0); w32(nb); w32(dsize);
	for (int b = 0; b < nb; b++) {
		w32(b); wname(names[b], 20); w32(cnt[b]);
		for (int v = 0; v < nverts; v++) for (int k = 0; k < wn[v]; k++) if (wb[v][k] == b) { w32(v); wf(ww[v][k]); }
	}
	long end = ftell(out);
	fseek(out, 16, SEEK_SET); w32((int)end);
	fseek(out, gstart + 4, SEEK_SET); w32((int)(gend - gstart));
	fclose(out);
	printf("%s: MDL7 with %d bones, %d vertices, %d triangles, skin %dx%d%s, %d frames", outname, nb, nverts, ntris, sw, sh, skin_alpha ? " (alpha)" : "", nframes);
	for (int i = 0; i < nclips; i++) printf("%s %s(%d)", i ? "," : " -", clips[i].name, clips[i].frames);
	printf(", %.2f MB%s\n", end / 1048576.0, weighted ? "" : " (every point on one bone)");
	return 0;
}

int main(int argc, char** argv)
{
	const char* in = NULL; const char* outname = NULL; float fps = 15, scale = 1; int maxsize = 1024; int root_motion = 0; int bones_out = 0;
	const char* extra[MAX_CLIPS]; int nextra = 0;
	for (int i = 1; i < argc; i++) {
		if (!strcmp(argv[i], "-o") && i + 1 < argc) outname = argv[++i];
		else if (!strcmp(argv[i], "--fps") && i + 1 < argc) fps = (float)atof(argv[++i]);
		else if (!strcmp(argv[i], "--size") && i + 1 < argc) maxsize = atoi(argv[++i]);
		else if (!strcmp(argv[i], "--scale") && i + 1 < argc) scale = (float)atof(argv[++i]);
		else if (!strcmp(argv[i], "--root-motion")) root_motion = 1;
		else if (!strcmp(argv[i], "--bones")) bones_out = 1;
		else if (argv[i][0] == '-') { fprintf(stderr, "fbx2mdl: unknown option %s\n", argv[i]); return 1; }
		else if (!in) in = argv[i];
		else if (nextra < MAX_CLIPS) extra[nextra++] = argv[i];
	}
	if (!in) {
		printf("fbx2mdl - FBX to 3D GameStudio models: MDL5 (animation baked into frames) or MDL7 (--bones)\n"
		       "usage: fbx2mdl model.fbx [anim.fbx[:name] ...] [-o out.mdl] [--fps 15] [--size 1024] [--scale 1] [--bones]\n"
		       "  model.fbx      the mesh (and its own animations, if any)\n"
		       "  anim.fbx:name  more animations for the same skeleton (bones matched by name); name = frame name, e.g. walk\n"
		       "  --fps          frames per second of animation to bake (default 15)\n"
		       "  --size         largest skin size in pixels (default 1024)\n"
		       "  --scale        extra size factor (the model is converted to inches = quants first)\n"
		       "  --root-motion  keep the walk's forward travel in the frames (default: walk in place, the game moves the model)\n"
		       "  --bones        write MDL7 with real bones instead (smaller; ent_bonerotate, vec_for_bone, ent_blend work).\n"
		       "                 Free/Extra/Commercial editions move each point with its strongest bone only;\n"
		       "                 Pro uses up to 4 weights per point (smooth joints).\n");
		return 1;
	}
	if (!(scale > 0)) die("--scale needs a number above 0, such as 0.5%s", "");
	if (fps <= 0) fps = 15; if (maxsize < 64) maxsize = 64; if (maxsize > 4096) maxsize = 4096;

	char fbxdir[2048]; snprintf(fbxdir, sizeof fbxdir, "%s", in);
	{ char* s = strrchr(fbxdir, '/'); char* s2 = strrchr(fbxdir, '\\'); if (s2 > s) s = s2; if (s) *s = 0; else strcpy(fbxdir, "."); }
	char outbuf[2048];
	if (!outname) { snprintf(outbuf, sizeof outbuf, "%s", in); char* d = strrchr(outbuf, '.'); if (d) *d = 0; strcat(outbuf, ".mdl"); outname = outbuf; }

	g_model = load(in);
	g_world = xalloc(sizeof(ufbx_matrix) * g_model->nodes.count);
	g_done = xalloc(sizeof(int) * g_model->nodes.count);

	// parts: every node with a mesh
	parts = xalloc(sizeof(Part) * (g_model->nodes.count + 1));
	for (size_t i = 0; i < g_model->nodes.count; i++) {
		ufbx_node* n = g_model->nodes.data[i];
		if (!n->mesh || !n->visible) continue;
		parts[nparts].node = n; parts[nparts].mesh = n->mesh; parts[nparts].base = nverts;
		nverts += (int)n->mesh->vertices.count; nparts++;
	}
	if (!nparts) die("no mesh in %s", in);

	// triangles + skin vertices
	int ntris = 0;
	for (int p = 0; p < nparts; p++) ntris += (int)parts[p].mesh->num_triangles;
	int* tri = xalloc(sizeof(int) * 3 * ntris); int* triuv = xalloc(sizeof(int) * 3 * ntris);
	int* trislot = xalloc(sizeof(int) * ntris);
	float* cornu = xalloc(sizeof(float) * 3 * ntris); float* cornv = xalloc(sizeof(float) * 3 * ntris);
	int t = 0;
	for (int p = 0; p < nparts; p++) {
		ufbx_mesh* m = parts[p].mesh;
		uint32_t* idx = xalloc(sizeof(uint32_t) * m->max_face_triangles * 3);
		for (size_t f = 0; f < m->faces.count; f++) {
			ufbx_face face = m->faces.data[f];
			uint32_t nt = ufbx_triangulate_face(idx, m->max_face_triangles * 3, m, face);
			ufbx_material* mat = NULL;
			if (m->face_material.count && m->materials.count) { uint32_t mi = m->face_material.data[f]; if (mi < m->materials.count) mat = m->materials.data[mi]; }
			if (parts[p].node->materials.count && m->face_material.count) { uint32_t mi = m->face_material.data[f]; if (mi < parts[p].node->materials.count) mat = parts[p].node->materials.data[mi]; }
			int s = slot_of(mat);
			for (uint32_t k = 0; k < nt; k++, t++) {
				trislot[t] = s;
				for (int c = 0; c < 3; c++) {
					uint32_t ix = idx[k * 3 + c];
					tri[t * 3 + c] = parts[p].base + (int)m->vertex_indices.data[ix];
					ufbx_vec2 uv = { 0, 0 };
					if (m->vertex_uv.exists) uv = ufbx_get_vertex_vec2(&m->vertex_uv, ix);
					cornu[t * 3 + c] = (float)uv.x; cornv[t * 3 + c] = (float)uv.y;
				}
			}
		}
		free(idx);
	}
	ntris = t;
	if (nverts > MDL_MAX || ntris > MDL_MAX) {
		fprintf(stderr, "fbx2mdl: %d vertices / %d triangles - MDL5 holds at most %d of each. Reduce the mesh first (e.g. Blender Decimate).\n", nverts, ntris, MDL_MAX);
		return 1;
	}
	build_skin(fbxdir, maxsize);

	// skin vertices: pixel positions in the atlas (the engine reads the pixel's centre), shared where equal
	int nuv = 0, cap = ntris * 3; short* uvs = xalloc(sizeof(short) * 2 * cap);
	int hsize = 1; while (hsize < cap * 2) hsize <<= 1;
	int* hash = xalloc(sizeof(int) * hsize); for (int i = 0; i < hsize; i++) hash[i] = -1;
	for (int i = 0; i < ntris * 3; i++) {
		Slot* S = &slots[trislot[i / 3]];
		double u = cornu[i] - floor(cornu[i]), v = 1.0 - (cornv[i] - floor(cornv[i]));   // wrap; FBX v points up, pixel rows go down
		if (cornu[i] == 1.0) u = 1.0; if (cornv[i] == 0.0) v = 1.0;
		int px = S->x0 + (int)(u * S->w); if (px > S->x0 + S->w - 1) px = S->x0 + S->w - 1;
		int py = S->y0 + (int)(v * S->h); if (py > S->y0 + S->h - 1) py = S->y0 + S->h - 1;
		unsigned key = ((unsigned)px * 73856093u) ^ ((unsigned)py * 19349663u);
		int h = (int)(key & (hsize - 1));
		while (hash[h] >= 0 && !(uvs[hash[h] * 2] == px && uvs[hash[h] * 2 + 1] == py)) h = (h + 1) & (hsize - 1);
		if (hash[h] < 0) { hash[h] = nuv; uvs[nuv * 2] = (short)px; uvs[nuv * 2 + 1] = (short)py; nuv++; }
		triuv[i] = hash[h];
	}
	if (nuv > MDL_MAX) { fprintf(stderr, "fbx2mdl: %d skin points - too many for MDL5 (max %d)\n", nuv, MDL_MAX); return 1; }

	// clips: the model's own animation stacks, then the extra files
	Clip clips[MAX_CLIPS]; int nclips = 0;
	for (size_t i = 0; i < g_model->anim_stacks.count && nclips < MAX_CLIPS; i++) {
		ufbx_anim_stack* st = g_model->anim_stacks.data[i];
		if (st->time_end - st->time_begin < 1e-4) continue;
		Clip* c = &clips[nclips++];
		c->src = g_model; c->anim = st->anim; c->t0 = st->time_begin; c->t1 = st->time_end;
		c->hips_src = NULL; c->hips_k = 1;
		// a usable name: the part of "Armature|walk|Layer0" that isn't Armature / mixamo.com / Layer..., else the file name
		char part[256] = ""; const char* q = st->name.data;
		while (*q) {
			const char* e = strchr(q, '|'); size_t l = e ? (size_t)(e - q) : strlen(q);
			if (l && l < sizeof part && strncmp(q, "Armature", 8) && !strstr(q, "mixamo") && strncmp(q, "Layer", 5) && strncmp(q, "Take", 4)) { memcpy(part, q, l); part[l] = 0; break; }
			q += l; if (*q == '|') q++;
		}
		if (part[0]) clip_name_from(part, c->name); else clip_name_from(in, c->name);
	}
	ufbx_scene* extras[MAX_CLIPS];
	for (int e = 0; e < nextra && nclips < MAX_CLIPS; e++) {
		char path[2048]; snprintf(path, sizeof path, "%s", extra[e]);
		char name[16] = "";
		char* colon = strrchr(path, ':');
		if (colon && colon > path + 1 && !strchr(colon, '/') && !strchr(colon, '\\')) { *colon = 0; clip_name_from(colon + 1, name); }
		extras[e] = load(path);
		if (!extras[e]->anim_stacks.count) { fprintf(stderr, "fbx2mdl: %s has no animation - skipped\n", path); continue; }
		ufbx_anim_stack* st = extras[e]->anim_stacks.data[0];
		Clip* c = &clips[nclips++];
		c->src = extras[e]; c->anim = st->anim; c->t0 = st->time_begin; c->t1 = st->time_end;
		if (name[0]) strcpy(c->name, name); else clip_name_from(path, c->name);
		// hips: same bone by name in both files; its movement is scaled by the two skeletons' hip heights
		ufbx_node* mh = hips_of(g_model); c->hips_src = mh ? ufbx_find_node(extras[e], mh->name.data) : NULL; c->hips_k = 1;
		if (mh && c->hips_src) {
			ufbx_vec3 a = mh->node_to_world.cols[3], b = c->hips_src->node_to_world.cols[3];
			if (fabs(b.y) > 1e-6 && fabs(a.y) > 1e-6) c->hips_k = (mh->local_transform.translation.y / c->hips_src->local_transform.translation.y);
			if (!(c->hips_k > 0.01 && c->hips_k < 100)) c->hips_k = 1;
		} else fprintf(stderr, "fbx2mdl: %s - no matching hips bone; bones only turn\n", path);
	}
	// same clip name twice: number them apart (walk, walkb, ...)
	for (int i = 0; i < nclips; i++) for (int j = 0; j < i; j++) if (!strcmp(clips[i].name, clips[j].name)) { size_t l = strlen(clips[i].name); if (l < 14) { clips[i].name[l] = (char)('b' + (i % 24)); clips[i].name[l + 1] = 0; } }

	int nframes = 0;
	for (int i = 0; i < nclips; i++) {
		int n = (int)floor((clips[i].t1 - clips[i].t0) * fps + 0.5);
		if (n < 1) n = 1; if (n > 999) n = 999;
		clips[i].frames = n; nframes += n;
	}
	int static_frame = nclips == 0;
	if (static_frame) nframes = 1;

	// bake every frame (positions) once, to get the overall bounds for packing
	pose = xalloc(sizeof(V3) * nverts);
	V3* frames = xalloc(sizeof(V3) * (size_t)nverts * nframes);
	int f = 0;
	if (static_frame) { pose_model(NULL, 0); memcpy(frames, pose, sizeof(V3) * nverts); f = 1; }
	ufbx_node* hips = hips_of(g_model);
	double travel[MAX_CLIPS] = { 0 };
	V3 drifts[MAX_CLIPS]; memset(drifts, 0, sizeof drifts);
	for (int i = 0; i < nclips; i++) {
		// in place: the clip's steady forward drift (hips from start to end, along the ground) is taken back out
		// frame by frame - the game moves the model; the hips' own sway stays
		V3 drift = { 0, 0, 0 };
		if (hips && !root_motion) {
			memset(g_done, 0, sizeof(int) * g_model->nodes.count);
			ufbx_vec3 a = world_of(hips, &clips[i], clips[i].t0)->cols[3];
			memset(g_done, 0, sizeof(int) * g_model->nodes.count);
			ufbx_vec3 b = world_of(hips, &clips[i], clips[i].t1)->cols[3];
			drift.x = (float)(b.z - a.z); drift.y = (float)(b.x - a.x);             // FBX -> GameStudio axes
			travel[i] = sqrt(drift.x * drift.x + drift.y * drift.y) * scale;
			if (travel[i] < 0.5) { drift.x = drift.y = 0; travel[i] = 0; }
		}
		drifts[i] = drift;
		double len = clips[i].t1 - clips[i].t0; if (len < 1e-6) len = 1e-6;
		for (int k = 0; k < clips[i].frames; k++, f++) {
			pose_model(&clips[i], clips[i].t0 + k / (double)fps);
			float u = (float)((k / (double)fps) / len);
			for (int v = 0; v < nverts; v++) { pose[v].x -= drift.x * u; pose[v].y -= drift.y * u; }
			memcpy(&frames[(size_t)f * nverts], pose, sizeof(V3) * nverts);
		}
	}
	V3 mn = { 1e30f, 1e30f, 1e30f }, mx = { -1e30f, -1e30f, -1e30f };
	for (size_t i = 0; i < (size_t)nverts * nframes; i++) {
		V3* p = &frames[i]; p->x *= scale; p->y *= scale; p->z *= scale;
		if (p->x < mn.x) mn.x = p->x; if (p->y < mn.y) mn.y = p->y; if (p->z < mn.z) mn.z = p->z;
		if (p->x > mx.x) mx.x = p->x; if (p->y > mx.y) mx.y = p->y; if (p->z > mx.z) mx.z = p->z;
	}
	float sc[3] = { (mx.x - mn.x) / 65535.f, (mx.y - mn.y) / 65535.f, (mx.z - mn.z) / 65535.f };
	for (int i = 0; i < 3; i++) if (sc[i] <= 0) sc[i] = 1e-6f;
	float of[3] = { mn.x, mn.y, mn.z };

	if (bones_out) {
		int r = write_mdl7(outname, tri, triuv, ntris, uvs, nuv, clips, nclips, fps, scale, drifts);
		if (r) return r;
		for (int i = 0; i < nclips; i++) if (travel[i] > 0)
			printf("  %s walks in place: it covers %.0f quants per cycle (%.2f s) - move the model %.0f quants per second\n",
			       clips[i].name, travel[i], clips[i].t1 - clips[i].t0, travel[i] / (clips[i].t1 - clips[i].t0));
		return 0;
	}
	out = fopen(outname, "wb");
	if (!out) die("can't write %s", outname);
	// header (84 bytes)
	fwrite("MDL5", 4, 1, out); w32(0);
	wf(sc[0]); wf(sc[1]); wf(sc[2]); wf(of[0]); wf(of[1]); wf(of[2]);
	w32(0); wf(0); wf(0); wf(0);
	w32(1); w32(sw); w32(sh); w32(nverts); w32(ntris); w32(nframes); w32(nuv); w32(0); w32(0);
	// skin: 888 or 8888, with 3 mipmaps
	int bpp = skin_alpha ? 4 : 3;
	w32(skin_alpha ? 13 : 12); w32(sw); w32(sh);
	write_skin_level(skin, sw, sh, bpp);
	unsigned char* lv = skin; int lw = sw, lh = sh;
	for (int m = 0; m < 3; m++) { unsigned char* nx = half(lv, lw, lh); if (lv != skin) free(lv); lv = nx; lw /= 2; lh /= 2; write_skin_level(lv, lw, lh, bpp); }
	if (lv != skin) free(lv);
	// skin vertices
	for (int i = 0; i < nuv; i++) { w16(uvs[i * 2]); w16(uvs[i * 2 + 1]); }
	// triangles: GameStudio's front faces wind the other way round
	for (int i = 0; i < ntris; i++) { w16(tri[i * 3]); w16(tri[i * 3 + 2]); w16(tri[i * 3 + 1]); w16(triuv[i * 3]); w16(triuv[i * 3 + 2]); w16(triuv[i * 3 + 1]); }
	// frames, word-packed
	V3* nrm = xalloc(sizeof(V3) * nverts);
	f = 0;
	for (int ci = static_frame ? -1 : 0; ci < nclips; ci++) {
		int n = ci < 0 ? 1 : clips[ci].frames;
		for (int k = 0; k < n; k++, f++) {
			V3* P = &frames[(size_t)f * nverts];
			memset(nrm, 0, sizeof(V3) * nverts);
			for (int i = 0; i < ntris; i++) {                      // face normals (source winding = outward), summed per vertex
				V3 a = P[tri[i * 3]], b = P[tri[i * 3 + 1]], c = P[tri[i * 3 + 2]];
				V3 e0 = { b.x - a.x, b.y - a.y, b.z - a.z }, e1 = { c.x - a.x, c.y - a.y, c.z - a.z };
				V3 fn = { e0.y * e1.z - e0.z * e1.y, e0.z * e1.x - e0.x * e1.z, e0.x * e1.y - e0.y * e1.x };
				for (int q = 0; q < 3; q++) { V3* nn = &nrm[tri[i * 3 + q]]; nn->x += fn.x; nn->y += fn.y; nn->z += fn.z; }
			}
			V3 fmn = { 1e30f, 1e30f, 1e30f }, fmx = { -1e30f, -1e30f, -1e30f };
			for (int i = 0; i < nverts; i++) {
				if (P[i].x < fmn.x) fmn.x = P[i].x; if (P[i].y < fmn.y) fmn.y = P[i].y; if (P[i].z < fmn.z) fmn.z = P[i].z;
				if (P[i].x > fmx.x) fmx.x = P[i].x; if (P[i].y > fmx.y) fmx.y = P[i].y; if (P[i].z > fmx.z) fmx.z = P[i].z;
			}
			w32(2);
			#define PACK(v, a) (unsigned)fmaxf(0.f, fminf(65535.f, floorf(((v) - of[a]) / sc[a] + 0.5f)))
			wu16(PACK(fmn.x, 0)); wu16(PACK(fmn.y, 1)); wu16(PACK(fmn.z, 2)); w8(0); w8(0);
			wu16(PACK(fmx.x, 0)); wu16(PACK(fmx.y, 1)); wu16(PACK(fmx.z, 2)); w8(0); w8(0);
			char fname[16]; memset(fname, 0, 16);
			if (ci < 0) strcpy(fname, "base1"); else snprintf(fname, 16, "%s%d", clips[ci].name, k + 1);
			fwrite(fname, 16, 1, out);
			for (int i = 0; i < nverts; i++) {
				V3 nn = nrm[i]; float l = sqrtf(nn.x * nn.x + nn.y * nn.y + nn.z * nn.z);
				if (l > 0) { nn.x /= l; nn.y /= l; nn.z /= l; } else nn.z = 1;
				wu16(PACK(P[i].x, 0)); wu16(PACK(P[i].y, 1)); wu16(PACK(P[i].z, 2)); w8(normal_index(nn)); w8(0);
			}
		}
	}
	long size = ftell(out); fclose(out);
	printf("%s: %d vertices, %d triangles, skin %dx%d%s, %d frames", outname, nverts, ntris, sw, sh, skin_alpha ? " (alpha)" : "", nframes);
	for (int i = 0; i < nclips; i++) printf("%s %s(%d)", i ? "," : " -", clips[i].name, clips[i].frames);
	printf(", %.0f x %.0f x %.0f quants, %.1f MB\n", mx.x - mn.x, mx.y - mn.y, mx.z - mn.z, size / 1048576.0);
	for (int i = 0; i < nclips; i++) if (travel[i] > 0)
		printf("  %s walks in place: it covers %.0f quants per cycle (%.2f s) - move the model %.0f quants per second\n",
		       clips[i].name, travel[i], clips[i].t1 - clips[i].t0, travel[i] / (clips[i].t1 - clips[i].t0));
	return 0;
}
