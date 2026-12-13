///////////////////////////////////////////////////////////////////////////////
// FPS TEMPLATE - the player (fpst_player.c)
// A first-person player for any level: walk, run, crouch, jump, mouse look.
// Units are quants (about one inch). Change the settings below to taste.
//
// Use it: include this file, then create the player anywhere in your level:
//     ent_create(FPST_PLAYER_MODEL, vector(x, y, z), fpst_player_act);
// Controls: WASD move - mouse look (or arrow keys) - Shift run - Ctrl crouch - Space jump
///////////////////////////////////////////////////////////////////////////////

// ---- settings ---------------------------------------------------------------
var fpst_walk_speed   = 150;   // quants per second (about 8.5 mph)
var fpst_run_speed    = 290;
var fpst_crouch_speed = 70;
var fpst_accel        = 10;    // how fast you reach full speed on the ground (higher = snappier)
var fpst_air_control  = 2;     // the same, in the air
var fpst_jump_speed   = 240;   // upward speed at take-off
var fpst_gravity      = 800;   // quants per second, per second
var fpst_eye_stand    = 64;    // eye height above the feet (5 ft 4 in)
var fpst_eye_crouch   = 36;
var fpst_mouse_speed  = 0.15;  // degrees per mouse pixel
var fpst_head_bob     = 1.2;   // quants up/down while walking (0 = off)
var fpst_step         = 16;    // highest step you walk up without jumping (1 ft 4 in)
#define FPST_PLAYER_MODEL "cube.mdl"   // only its collision box is used - the player is invisible
var fpst_step_volume  = 55;    // footstep loudness when walking (running is louder, crouching quieter)

// ---- footsteps (sounds from AUM 8's footstep workshop) ---------------------------
// What you walk on decides the sound. An entity can say it outright:  my.fpst_surface = FPST_GRASS;
// otherwise the floor's texture name decides (grass, dirt, mud, sand, moss, soil, leaves = grass), and
// terrain counts as grass. Everything else sounds like stone.
#define PRAGMA_PATH "sounds";
#define fpst_surface skill98
#define FPST_GRASS 1
#define FPST_STONE 2
SOUND* fpst_snd_grass = "fpst_step_grass.wav";
SOUND* fpst_snd_stone = "fpst_step_stone.wav";
STRING* fpst_texname = "";
var fpst_ground_kind = FPST_STONE;     // what the player stands on now

function fpst_surface_of_hit()
{
	if (hit.entity) {
		ENTITY* e = hit.entity;
		if (e.fpst_surface) return e.fpst_surface;
		if (ent_type(e) == 4) return FPST_GRASS;        // terrain
	}
	if (hit.texname) {
		str_cpy(fpst_texname, hit.texname);
		if (str_stri(fpst_texname, "gras") || str_stri(fpst_texname, "dirt")
		 || str_stri(fpst_texname, "mud") || str_stri(fpst_texname, "sand") || str_stri(fpst_texname, "moss")
		 || str_stri(fpst_texname, "leaf") || str_stri(fpst_texname, "leaves") || str_stri(fpst_texname, "soil"))
			return FPST_GRASS;
	}
	return FPST_STONE;
}

// one footstep: louder when running, quieter crouched, a little different every time, left and right feet
var fpst_foot = 1;
var fpst_steps_played = 0;     // (count, for testing)
function fpst_footstep(var loudness)
{
	SOUND* snd = fpst_snd_stone;
	if (fpst_ground_kind == FPST_GRASS) snd = fpst_snd_grass;
	fpst_foot = -fpst_foot; fpst_steps_played++;
	var h = snd_play(snd, clamp(loudness, 1, 100), fpst_foot * 12);
	snd_tune(h, 0, 90 + random(20), 0);              // pitch 90..110 %
}

// ---- state anyone can read (enemies will use these) ---------------------------
ENTITY* fpst_player = NULL;
var fpst_crouching = 0;        // 1 while crouched
var fpst_moving = 0;           // 0 still, 1 walking, 2 running - how much noise the player makes
VECTOR fpst_vel;               // current velocity, quants per second
var fpst_test_fwd = 0;         // (used by fpst_test.c: 1 = hold forward)
var fpst_camera_free = 0;      // 1 = the player leaves the camera alone (for tests and cut scenes)

// the player's body: 28 x 28 quants wide, 72 tall (6 ft)
function fpst_set_body(ENTITY* e)
{
	VECTOR mn, mx;
	vec_for_min(mn, e); vec_for_max(mx, e);
	e.scale_x = 28 / maxv(mx.x - mn.x, 0.01);
	e.scale_y = 28 / maxv(mx.y - mn.y, 0.01);
	e.scale_z = 72 / maxv(mx.z - mn.z, 0.01);
	c_setminmax(e);
}

action fpst_player_act()
{
	fpst_player = me; player = me;
	set(my, INVISIBLE | FLAG2);                        // FLAG2 = an actor: pathfinding and aiming rays look past it
	wait(1);                                           // the engine sets a new entity's box on its first frame - set ours after
	fpst_set_body(me);
	var feet = -my.min_z;                              // from the body's middle down to the feet
	my.min_z += fpst_step;                             // the collision box floats one step above the feet
	vec_set(fpst_vel, nullvector);

	var tilt = 0, eye = fpst_eye_stand, bob = 0, jump_was = 0;
	var on_ground = 0;
	VECTOR wish, absmove, from, to;

	while (me)
	{
		var dt = minv(time_step / 16, 0.05);         // seconds this frame (capped: a slow frame can't fling you)

		// ---- look
		my.pan -= mickey.x * fpst_mouse_speed;
		my.pan += (key_cul - key_cur) * 120 * dt;      // the arrow keys turn too
		tilt = clamp(tilt + (key_cuu - key_cud) * 90 * dt, -85, 85);
		tilt = clamp(tilt - mickey.y * fpst_mouse_speed, -85, 85);

		// ---- what the keys ask for, in the player's own frame (x forward, y left)
		fpst_crouching = key_ctrl;
		var speed = fpst_walk_speed;
		if (key_shift && !fpst_crouching) speed = fpst_run_speed;
		if (fpst_crouching) speed = fpst_crouch_speed;
		vec_set(wish, vector(key_w - key_s + fpst_test_fwd, key_a - key_d, 0));
		if (vec_length(wish) > 0) vec_normalize(wish, speed);
		vec_rotate(wish, vector(my.pan, 0, 0));          // to world directions

		// ---- ease the velocity toward it (snappy on the ground, a little steering in the air)
		var ctl = fpst_air_control; if (on_ground) ctl = fpst_accel;   // (ifelse is whole numbers only)
		var k = minv(1, ctl * dt);
		fpst_vel.x += (wish.x - fpst_vel.x) * k;
		fpst_vel.y += (wish.y - fpst_vel.y) * k;

		// ---- move sideways, sliding along walls (the box floats a step above the feet, so the floor never blocks it)
		vec_set(absmove, vector(fpst_vel.x * dt, fpst_vel.y * dt, 0));
		c_move(me, nullvector, absmove, IGNORE_PASSABLE | GLIDE);

		// ---- the ground: a ray down from the middle of the body (works even if something went wrong and we sank)
		vec_set(from, vector(my.x, my.y, my.z));
		vec_set(to, vector(my.x, my.y, my.z - feet - 2000));
		var gap = 2000;                              // feet height above the ground (negative = sunk in)
		if (c_trace(from, to, IGNORE_ME | IGNORE_PASSABLE | IGNORE_SPRITES | SCAN_TEXTURE) > 0) {
			gap = (my.z - feet) - target.z;
			if (gap < 40) fpst_ground_kind = fpst_surface_of_hit();
		}

		if (fpst_vel.z <= 0 && gap < fpst_step + 2 && gap > -feet) {
			// on the ground (or within a step of it): plant the feet on it - follows slopes, steps up and down
			if (!on_ground && fpst_vel.z < -150) fpst_footstep(fpst_step_volume * minv(1.6, -fpst_vel.z / 300));   // landing
			on_ground = 1;
			fpst_vel.z = 0;
			my.z -= gap;
			if (key_space && !jump_was) fpst_vel.z = fpst_jump_speed;
		} else {
			on_ground = 0;
			fpst_vel.z -= fpst_gravity * dt;
			var dz = fpst_vel.z * dt;
			if (dz < -gap) dz = -gap;                // land exactly on the ground
			if (dz > 0) {                            // going up: stop at a ceiling
				vec_set(to, vector(my.x, my.y, my.z + my.max_z + dz + 2));
				if (c_trace(from, to, IGNORE_ME | IGNORE_PASSABLE | IGNORE_SPRITES) > 0) {
					dz = maxv(0, target.z - (my.z + my.max_z) - 2);
					fpst_vel.z = 0;
				}
			}
			my.z += dz;
		}
		jump_was = key_space;

		// ---- noise the enemies can hear
		var hspeed = vec_length(vector(fpst_vel.x, fpst_vel.y, 0));
		fpst_moving = 0;
		if (hspeed > 20) fpst_moving = 1;
		if (hspeed > (fpst_walk_speed + fpst_run_speed) / 2) fpst_moving = 2;

		// ---- the camera: the eyes, crouch eased in, a little bob while walking
		var eye_want = fpst_eye_stand; if (fpst_crouching) eye_want = fpst_eye_crouch;
		eye += (eye_want - eye) * minv(1, 12 * dt);
		var phase_was = integer((bob * 57.3 + 90) / 360);
		if (on_ground && hspeed > 20) bob += hspeed * dt * 0.09; else bob = 0;
		if (integer((bob * 57.3 + 90) / 360) > phase_was) {      // the head bob dips: a foot lands
			var loud = fpst_step_volume;
			if (fpst_moving == 2) loud *= 1.5;
			if (fpst_crouching) loud *= 0.4;
			fpst_footstep(loud);
		}
		if (!fpst_camera_free) {
			vec_set(camera.x, my.x);
			camera.z = my.z - feet + eye + sinv(bob * 57.3) * fpst_head_bob;
			camera.pan = my.pan; camera.tilt = tilt; camera.roll = 0;
		}
		wait(1);
	}
}

// a small crosshair in the middle of the screen
function fpst_crosshair()
{
	while (1) {
		var cx = screen_size.x / 2, cy = screen_size.y / 2;
		draw_line(vector(cx - 9, cy, 0), NULL, 100);   draw_line(vector(cx - 3, cy, 0), COLOR_WHITE, 100);
		draw_line(vector(cx + 3, cy, 0), NULL, 100);   draw_line(vector(cx + 9, cy, 0), COLOR_WHITE, 100);
		draw_line(vector(cx, cy - 9, 0), NULL, 100);   draw_line(vector(cx, cy - 3, 0), COLOR_WHITE, 100);
		draw_line(vector(cx, cy + 3, 0), NULL, 100);   draw_line(vector(cx, cy + 9, 0), COLOR_WHITE, 100);
		wait(1);
	}
}
