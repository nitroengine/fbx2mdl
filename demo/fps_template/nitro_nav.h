///////////////////////////////////////////////////////////////////////////////
// nitro_nav.h - Recast navigation for lite-C (Dec 13 2026)
// Put nitro_nav.dll and this file in your project folder, then:  #include "nitro_nav.h"
//
//   nav_add_world();                       // every level block + solid model becomes "ground and walls"
//   nav_bake(16, 72, 18);                  // walker radius, height, step height (quants) -> the walk map
//   n = nav_route(from, to, points, 64);   // a route round the walls: n corner points
//   id = nav_bot_add(my.x, 200);           // or let Recast walk a bot for you, avoiding the others:
//   nav_bot_go(id, target);   nav_bot_move(me, id);   (in the bot's loop, every frame)
//
// Recast/Detour 1.6.0 (c) Mikko Mononen, zlib licence - built inside nitro_nav.dll.
///////////////////////////////////////////////////////////////////////////////

// ---- the DLL's functions (lite-C reads the box's label from these lines) ----
void  nav_reset();
int   nav_add_tris(float* v, int nverts, int* idx, int ntris);
int   nav_add_mesh(void* mesh, float x, float y, float z, float pan, float tilt, float roll, float sx, float sy, float sz);
int   nav_mesh_vertex(void* mesh, int i, float x, float y, float z, float pan, float tilt, float roll, float sx, float sy, float sz, float* out);
int   nav_tri_count();
void  nav_avoid(float x, float y, float r);
int   nav_build(float cell, float radius, float height, float climb, float slope);
char* nav_error();
int   nav_keep_reachable(float* seed);
int   nav_nearest(float* p, float* out);
int   nav_path(float* from, float* to, float* out, int maxPts);
int   nav_clear_line(float* from, float* to);
int   nav_edges(float* out, int maxLines);
int   nav_crowd_add(float* p, float speed);
int   nav_crowd_go(int id, float* to);
void  nav_crowd_stop(int id);
void  nav_crowd_speed(int id, float speed);
void  nav_crowd_update(float seconds);
int   nav_crowd_get(int id, float* out, float* vel);
float nav_crowd_left(int id);
void  nav_crowd_remove(int id);
#define PRAGMA_API nav_reset;nitro_nav!nav_reset
#define PRAGMA_API nav_add_tris;nitro_nav!nav_add_tris
#define PRAGMA_API nav_add_mesh;nitro_nav!nav_add_mesh
#define PRAGMA_API nav_mesh_vertex;nitro_nav!nav_mesh_vertex
#define PRAGMA_API nav_tri_count;nitro_nav!nav_tri_count
#define PRAGMA_API nav_avoid;nitro_nav!nav_avoid
#define PRAGMA_API nav_build;nitro_nav!nav_build
#define PRAGMA_API nav_error;nitro_nav!nav_error
#define PRAGMA_API nav_keep_reachable;nitro_nav!nav_keep_reachable
#define PRAGMA_API nav_nearest;nitro_nav!nav_nearest
#define PRAGMA_API nav_path;nitro_nav!nav_path
#define PRAGMA_API nav_clear_line;nitro_nav!nav_clear_line
#define PRAGMA_API nav_edges;nitro_nav!nav_edges
#define PRAGMA_API nav_crowd_add;nitro_nav!nav_crowd_add
#define PRAGMA_API nav_crowd_go;nitro_nav!nav_crowd_go
#define PRAGMA_API nav_crowd_stop;nitro_nav!nav_crowd_stop
#define PRAGMA_API nav_crowd_speed;nitro_nav!nav_crowd_speed
#define PRAGMA_API nav_crowd_update;nitro_nav!nav_crowd_update
#define PRAGMA_API nav_crowd_get;nitro_nav!nav_crowd_get
#define PRAGMA_API nav_crowd_left;nitro_nav!nav_crowd_left
#define PRAGMA_API nav_crowd_remove;nitro_nav!nav_crowd_remove

// ---- the easy layer: VECTORs in, VECTORs out ----
float nav_a[3], nav_b[3], nav_c[3];
#define NAV_MAX_PTS 128
float nav_pts[384];          // NAV_MAX_PTS * 3 (lite-C wants a plain number here)
#define NAV_MAX_EDGES 6000
float nav_edge_buf[36000];   // NAV_MAX_EDGES * 6
int nav_edge_n = 0;
var nav_ready = 0;          // 1 once the walk map is baked

function nav_put(float* f, VECTOR* v) { f[0] = v.x; f[1] = v.y; f[2] = v.z; }
function nav_get(VECTOR* v, float* f) { v.x = f[0]; v.y = f[1]; v.z = f[2]; }

// one model / terrain entity as ground and walls
// (a model has one mesh - ent_getmesh hands the same one back for any number, so only terrains loop over chunks)
var nav_add_entity(ENTITY* e)
{
	var n = 0, i = 0;
	void* m = ent_getmesh(e, 0, 0);
	void* first = m;
	while (m && i < 4096) {
		n += nav_add_mesh(m, e.x, e.y, e.z, e.pan, e.tilt, e.roll, e.scale_x, e.scale_y, e.scale_z);
		if (ent_type(e) != 4) break;
		i++; m = ent_getmesh(e, i, 0);
		if (m == first) break;
	}
	return n;
}

// everything solid in the level: the level's own blocks, then models and terrains
// (skipped: PASSABLE or INVISIBLE things, and actors marked FLAG2 - the player and the bots)
var nav_add_world()
{
	var n = 0, i = 0;
	if (ent_type(NULL) == 2 || ent_type(NULL) == 3) {        // a compiled mesh level: its blocks
		void* m = ent_getmesh(NULL, 0, 0);
		void* first = m;
		while (m && i < 65536) { n += nav_add_mesh(m, 0, 0, 0, 0, 0, 0, 1, 1, 1); i++; m = ent_getmesh(NULL, i, 0); if (m == first) break; }
	}
	ENTITY* e = ent_next(NULL);
	while (e) {
		var t = ent_type(e);
		if ((t == 4 || t == 5) && !is(e, PASSABLE) && !is(e, INVISIBLE) && !is(e, FLAG2)) n += nav_add_entity(e);
		e = ent_next(e);
	}
	return n;
}

// bake the walk map for a walker this wide (radius), tall, and able to step up this high
var nav_bake(var radius, var height, var climb)
{
	var cell = maxv(radius / 2, 4);
	var polys = nav_build(cell, radius, height, climb, 45);
	if (polys <= 0) { diag("\nnitro_nav: "); diag(nav_error()); return 0; }
	nav_edge_n = nav_edges(nav_edge_buf, NAV_MAX_EDGES);
	nav_ready = 1;
	return polys;
}

// keep only the map you can walk to from 'start' (rooftops and closed-off spots are dropped); returns areas kept
var nav_keep(VECTOR* start)
{
	nav_put(nav_a, start);
	var kept = nav_keep_reachable(nav_a);
	nav_edge_n = nav_edges(nav_edge_buf, NAV_MAX_EDGES);
	return kept;
}

// a route from -> to: fills pts[0..n-1] with the corners (pts[0] = start, last = goal); returns n (0 = no way)
var nav_route(VECTOR* from, VECTOR* to, VECTOR* pts, var maxpts)
{
	nav_put(nav_a, from); nav_put(nav_b, to);
	int n = nav_path(nav_a, nav_b, nav_pts, minv(maxpts, NAV_MAX_PTS));
	int i;
	for (i = 0; i < n; i++) nav_get(&pts[i], &nav_pts[i * 3]);
	return n;
}

// the walkable point nearest to p (returns 0 if nothing is near)
var nav_snap(VECTOR* p, VECTOR* out)
{
	nav_put(nav_a, p);
	if (!nav_nearest(nav_a, nav_b)) return 0;
	nav_get(out, nav_b); return 1;
}

// 1 if a walker can go straight from a to b without leaving the map
var nav_straight(VECTOR* a, VECTOR* b) { nav_put(nav_a, a); nav_put(nav_b, b); return nav_clear_line(nav_a, nav_b); }

// ---- bots that Recast walks for you (they steer round each other) ----
var nav_bot_add(VECTOR* at, var speed) { nav_put(nav_a, at); return nav_crowd_add(nav_a, speed); }
var nav_bot_go(var id, VECTOR* to)     { nav_put(nav_a, to); return nav_crowd_go(id, nav_a); }
var nav_bot_left(var id)               { return nav_crowd_left(id); }

// call once per frame (the demo's main loop does it), then each bot copies its spot with nav_bot_move
function nav_frame() { if (nav_ready) nav_crowd_update(time_step / 16); }

// put entity e where Recast walked bot id this frame, facing the way it goes; feet = height of e's origin above its feet
function nav_bot_move(ENTITY* e, var id, var feet)
{
	if (!nav_crowd_get(id, nav_a, nav_b)) return;
	e.x = nav_a[0]; e.y = nav_a[1]; e.z = nav_a[2] + feet;
	if (nav_b[0] * nav_b[0] + nav_b[1] * nav_b[1] > 4) e.pan = atan2v(nav_b[1], nav_b[0]);
}

// draw the walk map's edges (call every frame while you want to see it)
function nav_draw(COLOR* col)
{
	int i;
	VECTOR p;
	for (i = 0; i < nav_edge_n; i++) {
		nav_get(p, &nav_edge_buf[i * 6]);     draw_line3d(p, NULL, 100);
		draw_line3d(p, col, 100);
		nav_get(p, &nav_edge_buf[i * 6 + 3]); draw_line3d(p, col, 100);
	}
}
