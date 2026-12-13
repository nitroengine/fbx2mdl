///////////////////////////////////////////////////////////////////////////////
// FPS TEMPLATE - pathfinding with Recast (fpst_nav_recast.c)  - Dec 13 2026
// Replaces fpst_nav.c (my own walk grid, kept for step 4: fpst_step4_*.c).
// Works in ANY level with no setup: no waypoints or nodes to place.
//
// 1. fpst_nav_build() reads every solid thing in the level (level blocks, models,
//    terrain) and has Recast bake a walk map: floors you can reach on foot,
//    kept clear of walls, with headroom, steps no higher than a stair.
// 2. fpst_nav_find(from, to, points, max) gives the shortest route round
//    everything, corners only - walkers cut straight across open floor.
//
// Needs nitro_nav.dll + nitro_nav.h in the project folder (Recast/Detour inside).
// Actors (the player, enemies) carry FLAG2, so the map is built around the
// level only and never around somebody who happened to be standing there.
// Rooms stacked over rooms work too (Recast handles floors on top of floors).
///////////////////////////////////////////////////////////////////////////////
#include "nitro_nav.h"

// ---- settings ---------------------------------------------------------------
var fpst_nav_radius = 16;     // keep this far from walls (half a body + a little)
var fpst_nav_stair  = 16;     // highest step a walker climbs (1 ft 4 in)
var fpst_nav_height = 72;     // headroom needed (6 ft)

var fpst_nav_ready = 0;       // 1 when the map is built
var fpst_nav_polys = 0;       // how many walkable areas it found
var fpst_nav_build_ms = 0;    // how long building took
var fpst_nav_search_ms = 0;   // how long the last route search took
// routes keep away from a spot (the player, for flanking): set before fpst_nav_find, r = 0 is off
var fpst_nav_avoid_x = 0, fpst_nav_avoid_y = 0, fpst_nav_avoid_r = 0;

// build the walk map; only floors you can walk to from start_at are kept (no rooftops), NULL = keep all
function fpst_nav_build(VECTOR* start_at)
{
	dtimer();
	nav_reset();
	nav_add_world();
	fpst_nav_polys = nav_bake(fpst_nav_radius, fpst_nav_height, fpst_nav_stair);
	if (fpst_nav_polys > 0 && start_at) fpst_nav_polys = nav_keep(start_at);
	fpst_nav_build_ms = dtimer() / 1000;
	if (fpst_nav_polys > 0) fpst_nav_ready = 1;
}

// a route from 'from' to 'to': up to max points into pts, from the start to the goal,
// each on the floor. Returns how many, 0 = no route.
int fpst_nav_find(VECTOR* from, VECTOR* to, VECTOR* pts, int max)
{
	if (!fpst_nav_ready || max < 2) return 0;
	dtimer();
	nav_avoid(fpst_nav_avoid_x, fpst_nav_avoid_y, fpst_nav_avoid_r);
	int n = nav_route(from, to, pts, max);
	nav_avoid(0, 0, 0);
	fpst_nav_search_ms = dtimer() / 1000;
	return n;
}

// a walkable spot near (x, y) at about height z: 1 and the spot in 'out', or 0 if nothing is near
var fpst_nav_spot(var x, var y, var z, VECTOR* out)
{
	if (!fpst_nav_ready) return 0;
	return nav_snap(vector(x, y, z), out);
}

// can a walker go straight from a to b without leaving the walk map?
var fpst_nav_line(VECTOR* a, VECTOR* b)
{
	if (!fpst_nav_ready) return 0;
	return nav_straight(a, b);
}

// show the walk map (for testing)
function fpst_nav_draw() { nav_draw(vector(255, 220, 0)); }
