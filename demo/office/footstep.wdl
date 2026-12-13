// FIRST OF ALL, comment the line below in camera.wdl to get rid of the standard foot step sound
// play_sound(thud,30); 
// don't forget to include footstep.wdl
// call texture_scan(); in your main file

function texture_scan(); // function prototypes
function texture_sound(sound_type);

sound grass_snd = <grass.wav>;
sound stone_snd = <stone.wav>;

DEFINE grass 1; // to have some decent names as function arguments
DEFINE stone 2;

var step_length = 0;
var player_pos1;
var player_pos2;

function texture_scan()
{
	while (player == null) {wait (1);}
	while (1) 
	{ 
		vec_set(temp, player.x); 
		temp.z -= 100; // 100 quants below the player
		trace_mode = ignore_me + ignore_passable + ignore_models + ignore_sprites + scan_texture; 
		trace (player.x, temp); // get tex_name 
		if (str_cmpi ("grass1", tex_name))
		{		
			texture_sound(grass);
		}
		else
		{
			texture_sound(stone);
		}
		step_length += 1 + 2 * key_shift; // add 4 (12 if shift is pressed) to step_length every second
		waitt (4); // 4 traces a second is more than enough for what we want
	}
}

function texture_sound(sound_type)
{
	vec_set (player_pos1, player.pos); // store player's position
	wait (2); // wait for two frames
	vec_set (player_pos2, player.pos); // store the new player position	
	if (player_pos1 != player_pos2) // if the player has moved during those two frames
	{
		// you can have step_length % 3 to double the steps and so on	
		// I choose 6 to make sure that it will divide 1 and 3 (step_length += ...)
		// 6 / 4 = 1.5 seconds between steps
		if ((sound_type == grass) && (step_length % 6 == 0)) // 0, 6
		{
			play_sound (grass_snd, 60); 
		}
		if ((sound_type == stone) && (step_length % 6 == 0)) // 0, 6
		{
			play_sound (stone_snd, 50);
		}
		if (step_length >= 6) {step_length = 0;} 
	}
}