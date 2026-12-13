///////////////////////////////////////////////////////////////////////////////
// fbx2mdl DEMO (fbx2mdl_demo.c) - open this file in SED and press Run.
// One FBX test figure, converted two ways by fbx2mdl, walking the classic AUM Office level:
//   LEFT  - figure_baked.mdl  (fbx2mdl figure.fbx ...)          animation baked into frames (MDL5):
//           smooth joints on every edition
//   RIGHT - figure_bones.mdl  (fbx2mdl figure.fbx ... --bones)  real bones (MDL7): it turns its neck and
//           head to LOOK AT YOU (ent_bonerotate). Free/Extra/Commercial move each point with its strongest
//           bone, so its knees and hips crease a little; Pro uses the weights and bends them smoothly.
// Press B to see through the bones figure and watch its skeleton (drawn from vec_for_bone + ent_boneparent).
// The two walk side by side between spots, found with Recast (nitro_nav.dll).
// Controls: WASD move - mouse look - Shift run - Space jump - B skeleton - Esc quit
///////////////////////////////////////////////////////////////////////////////
#include <acknex.h>
#include <default.c>
long __stdcall ShowCursor(long show);
#define PRAGMA_API ShowCursor;user32!ShowCursor
#define PRAGMA_PATH "..\\office";
#define PRAGMA_PATH "%EXE_DIR%\\templates\\models";

#include "fpst_player.c"
#include "fpst_nav_recast.c"

VECTOR fpst_player_start;
var walker_stride = 57;       // quants per walk cycle (fbx2mdl prints this)
var walker_feet = 4;          // origin above the soles
VECTOR walker_spots[6];
var walker_next = 0;          // both walkers take the same next spot, so they stay side by side

// ---- the skeleton: a yellow line from every bone to its parent, every frame
#define SKEL_MAX 256
var skel_on = 0;                  // B: see-through + skeleton
function skel_toggle() { skel_on = 1 - skel_on; }
function skel_show(ENTITY* e)
{
	var par[SKEL_MAX];                     // bones are used by number (handle): ent_bonename by index returns mixed-up names
	var n = ent_bones(e), i;
	if (n > SKEL_MAX - 1) n = SKEL_MAX - 1;
	for (i = 1; i <= n; i++) par[i] = ent_boneparent(e, NULL, i);
	VECTOR a, b;
	while (e) {
		if (skel_on) { set(e, TRANSLUCENT); e.alpha = 35; } else reset(e, TRANSLUCENT);
		if (skel_on) for (i = 1; i <= n; i++) {
			if (par[i] <= 0) continue;
			long hi = (long)i, hp = (long)par[i];
			vec_for_bone(a, e, (STRING*)hi); vec_for_bone(b, e, (STRING*)hp);
			draw_line3d(b, NULL, 100); draw_line3d(b, vector(0, 230, 255), 100); draw_line3d(a, vector(0, 230, 255), 100);
		}
		wait(1);
	}
}

// ---- look at the player: neck + head turn toward the camera (your eyes), within what a neck can do
// Aims from where the animation already points the head (ang_for_bone), so the turn lands on target.
var look_max_pan = 70;        // degrees left/right of the body
var look_max_tilt = 35;       // degrees up/down
function look_at_camera(ENTITY* e)
{
	VECTOR head, d; ANGLE cur;
	vec_for_bone(head, e, "Head");
	vec_diff(d, camera.x, head);
	var rel = ang(atan2v(d.y, d.x) - e.pan);                          // where you are, relative to the way the body faces
	var tilt = atan2v(d.z, vec_length(vector(d.x, d.y, 0)));
	var on = 1;
	if (abs(rel) > 110) on = 0;                                        // you're behind him: let the animation lead
	var k = minv(1, 0.25 * time_step);                                 // ease in / out
	e.skill5 += (clamp(rel, -look_max_pan, look_max_pan) - e.skill5) * k;
	e.skill6 += (clamp(tilt, -look_max_tilt, look_max_tilt) - e.skill6) * k;
	e.skill7 += (on - e.skill7) * k;                                   // how much he looks (0 = animation only)
	ang_for_bone(cur, e, "Head");
	var tp = cur.pan + e.skill7 * ang(e.pan + e.skill5 - cur.pan);     // where the head should point this frame
	var tt = cur.tilt + e.skill7 * (e.skill6 - cur.tilt);
	ent_bonerotate(e, "Neck", vector(ang(tp - cur.pan) * 0.4, (tt - cur.tilt) * 0.4, 0));   // the neck takes 40%
	var i; for (i = 0; i < 2; i++) {                                   // the head takes the rest, measured again
		ang_for_bone(cur, e, "Head");
		ent_bonerotate(e, "Head", vector(ang(tp - cur.pan), tt - cur.tilt, 0));
	}
}

action walker_act()
{
	var id = nav_bot_add(my.x, walker_stride);
	var anim = 0, idle = 0, wait_t = 0, goal = 0;
	VECTOR last, to;
	vec_set(last, my.x);
	vec_set(to, walker_spots[0]); to.y += my.skill1; nav_bot_go(id, to);
	while (1) {
		nav_bot_move(me, id, walker_feet);
		var moved = vec_dist(vector(my.x, my.y, 0), vector(last.x, last.y, 0));
		vec_set(last, my.x);
		if (moved > 0.3 * time_step) { anim += moved / walker_stride * 100; ent_animate(me, "walk", anim, ANM_CYCLE); }
		else { idle += 2 * time_step; ent_animate(me, "idle", idle, ANM_CYCLE); }
		if (my.skill3) look_at_camera(me);                    // after the pose is set (ent_animate resets the bones)
		if (nav_bot_left(id) < 24) {
			wait_t += time_step / 16;
			if (wait_t > 2) {
				wait_t = 0;
				if (my.skill2 == walker_next) walker_next = (walker_next + 1) % 6;     // the first one there picks the next spot
				my.skill2 = walker_next;
				vec_set(to, walker_spots[walker_next]); to.y += my.skill1; nav_bot_go(id, to);
			}
		}
		wait(1);
	}
}

function main()
{
	var i;
	video_mode = 9;
	fps_max = 60;
	mouse_mode = 0; mouse_pointer = 0;
	level_load("office.wmb");
	wait(2);
	vec_set(fpst_player_start, vector(-509, 372, 60));
	ent_create(FPST_PLAYER_MODEL, fpst_player_start, fpst_player_act);
	fpst_crosshair();
	fpst_nav_build(fpst_player_start);
	while (!fpst_nav_ready) wait(1);
	vec_set(walker_spots[0], vector(303, 384, 0)); vec_set(walker_spots[1], vector(1200, 800, 0));
	vec_set(walker_spots[2], vector(1200, -600, 0)); vec_set(walker_spots[3], vector(100, -500, 0));
	vec_set(walker_spots[4], vector(800, 1150, 0)); vec_set(walker_spots[5], vector(-200, 1150, 0));
	for (i = 0; i < 6; i++) fpst_nav_spot(walker_spots[i].x, walker_spots[i].y, 60, walker_spots[i]);
	VECTOR at;
	fpst_nav_spot(-330, 402, 60, at); ENTITY* a = ent_create("figure_baked.mdl", at, walker_act); a.skill1 = 30;    // left
	fpst_nav_spot(-330, 342, 60, at); ENTITY* b = ent_create("figure_bones.mdl", at, walker_act); b.skill1 = -30;   // right
	b.skill3 = 1;                                       // this one looks at you
	skel_show(b); on_b = skel_toggle;
	while (ShowCursor(0) >= 0) {}
	while (1) { nav_frame(); wait(1); }
}
