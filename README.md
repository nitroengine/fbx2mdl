# fbx2mdl

**FBX characters, props and animations into 3D GameStudio `.mdl` models**, with no MED plugin and no engine plugin. Use it from a window inside GameStudio, or from the command prompt. Its models work in every edition of A8, **including the free one**.

Mixamo characters and animations, Blender exports, and models from most other tools come out ready to use:

- textures included;
- sizes converted to quants (1 quant = 1 inch);
- walks that play in place, so your script moves the model.

You get two kinds of model:

- **Baked (MDL5)**, the default: every animation frame is stored as a full pose. Joints bend smoothly in every edition.
- **Bones (MDL7)**, with `--bones`: the real skeleton. This gives you `ent_bonerotate`, `vec_for_bone` and `ent_blend`: heads that look at the player, guns that follow a hand, smooth blending between animations.

![The bones figure turns its head to look at the camera; the baked one can't](docs/images/look_at_you.jpg)

![The fbx2mdl window: pick the character, add animations, press Convert, and see the model move](docs/images/window.png)

## Download

- **[fbx2mdl-window.zip](https://github.com/nitroengine/fbx2mdl/releases/latest/download/fbx2mdl-window.zip)**: the window tool above. Unpack it, open `fbx2mdl_window.c` in SED and press **Run**.
- **[fbx2mdl.exe](https://github.com/nitroengine/fbx2mdl/releases/latest/download/fbx2mdl.exe)**: just the command-line program. One file, nothing to install. Put it anywhere and run it from a command prompt.
- **[fbx2mdl-1.1.zip](https://github.com/nitroengine/fbx2mdl/releases/latest/download/fbx2mdl-1.1.zip)**: everything: the window tool, the program and the demo. For the demo, unpack it and open `demo/fps_template/fbx2mdl_demo.c` in SED.

All versions are on the [Releases page](https://github.com/nitroengine/fbx2mdl/releases).

> The Windows build has been tested under Wine on Linux (with GameStudio 8.47.1), but not yet on a real Windows PC. If you try it, please say how it went in [Discussions](https://github.com/nitroengine/fbx2mdl/discussions).

> **Made Bones models with version 1.0?** Convert them again with 1.1: the old ones are lit from the wrong side. Baked models are fine.

## The window

Open `window/fbx2mdl_window.c` in SED and press **Run**. `fbx2mdl.exe` has to be in the same folder.

1. **Browse** for your character, the FBX with skin. Or drop it on the window.
2. **Add** your animations. You can pick several at once. To rename one, click it and type a new name.
3. Choose **Baked (MDL5)** or **Bones (MDL7)** ([which one?](#baked-or-bones)).
4. Press **Convert**.

The finished model appears, moving. **Previous** and **Next** go through its animations, so you can check they're all there. Drag in the picture to turn the model, and use the wheel to zoom. For walks and runs the floor slides at the right speed, and the speed to use in your script is in the box below.

It's one lite-C file, made to be read and changed: normal Windows controls on the engine's own window, with a 3D view beside them.

## From the command prompt

```
fbx2mdl hero.fbx
```
This makes `hero.mdl` next to `hero.fbx`. If the FBX has animations, they're baked in.

**Mixamo:**
1. Download your character once, **with skin**.
2. Download each animation **without skin** (the same character).
3. Name each clip after the colon:

```
fbx2mdl hero.fbx Idle.fbx:idle Walking.fbx:walk Running.fbx:run -o hero.mdl
```

The animation files are matched to the character's bones by name.

**In lite-C:**
```c
ent_animate(me, "walk", my.skill1, ANM_CYCLE);   // frames are named walk1, walk2, ... idle1, ...
```

For walks and runs, the program tells you how fast to move the model so the feet don't slide:
```
walk walks in place: it covers 57 quants per cycle (1.00 s) - move the model 57 quants per second
```

## Options

| Option | What it does |
|---|---|
| `anim.fbx:name` | Adds the animations of another FBX file under `name` (e.g. `walk`). The bones are matched by name. |
| `-o out.mdl` | The output file (default: the FBX name with `.mdl`). |
| `--bones` | Writes MDL7 with the real skeleton instead of baked frames (see below). |
| `--scale S` | Makes the model `S` times bigger. It's converted to quants first, so `--scale 0.5` halves a 12 ft model to 6 ft. |
| `--fps N` | How many frames per second of animation to store (default 15). The engine blends between frames, so 15 looks smooth. |
| `--size N` | Largest skin size in pixels (default 1024). Use `--size 512` for a quarter of the memory. |
| `--root-motion` | Keeps the forward travel inside the walk. By default walks play in place and your script moves the model. |

## Baked or bones?

![The same pose: baked (left) bends the knee and hip smoothly; bones (right) in the free edition creases a little](docs/images/baked_vs_bones.jpg)

| | Baked (default) | Bones (`--bones`) |
|---|---|---|
| Joints | smooth in every edition | **Free, Extra, Commercial:** each point follows its strongest bone, so knees and hips crease a little. **Pro:** up to 4 weights per point, so smooth. |
| `ent_animate` | yes | yes |
| `ent_bonerotate` (look at the player, aim) | no | yes |
| `vec_for_bone` (things held in hands) | no | yes |
| `ent_blend` (smooth change between animations) | between frames | between bone poses |
| File size | grows with points × frames | grows with bones × frames, so detailed characters with long animations come out much smaller |

Bones animation itself works in every edition. Only *weights* (several bones sharing a point) are Pro-only (see `max_bones` in the manual). The weights are always written into the file, so the same model bends smoothly on Pro.

## Bones from lite-C

```c
// turn the head (after ent_animate, which resets the bones every frame)
ent_animate(me, "walk", my.skill1, ANM_CYCLE);
ent_bonerotate(me, "Head", vector(30, 0, 0));      // 30 degrees to his left; adds to the animation

// where is his right hand?
VECTOR hand; vec_for_bone(hand, me, "RightHand");
```

Bone names are the FBX names without a `prefix:`, so `mixamorig:Head` becomes `Head`. Names are at most 19 letters.

**Use bone numbers when looping over all bones.** In A8, `ent_bonename(ent, str, index)` gives mixed-up names, and GameStudio's own `humanoid.mdl` does the same. Numbers work:

```c
var i; long h, hp; VECTOR a, b;
for (i = 1; i <= ent_bones(me); i++) {
	var parent = ent_boneparent(me, NULL, i);       // 0 = no parent
	if (parent <= 0) continue;
	h = (long)i; hp = (long)parent;
	vec_for_bone(a, me, (STRING*)h); vec_for_bone(b, me, (STRING*)hp);
	draw_line3d(b, NULL, 100); draw_line3d(b, vector(0, 230, 255), 100); draw_line3d(a, vector(0, 230, 255), 100);
}
```

## The demo

![The demo: both figures walking the Office (left); B shows the bones figure's skeleton (right)](docs/images/demo.jpg)

Open **`demo/fps_template/fbx2mdl_demo.c`** in SED and press **Run**. One test figure, converted both ways, walks the classic AUM *Office* level:

- **Left:** baked.
- **Right:** bones. It turns its neck and head to **look at you** (walk around in front of it). Press **B** to see through it and watch its skeleton.

The two find their way with Recast ([recast-nav-gamestudio](https://github.com/nitroengine/recast-nav-gamestudio)). Controls: WASD, mouse, Shift run, Space jump, B skeleton, Esc quit.

The figure's source is `demo/source/figure.fbx`. Its idle and walk animations come from [Mixamo](https://www.mixamo.com), and they're included here only baked into the two demo models. To convert it yourself, download *Idle* and *Walking* from Mixamo (without skin) and run:

```
fbx2mdl figure.fbx Idle.fbx:idle Walking.fbx:walk --scale 0.47 -o figure_baked.mdl
fbx2mdl figure.fbx Idle.fbx:idle Walking.fbx:walk --scale 0.47 --bones -o figure_bones.mdl
```

## Limits

- **32,767 points and triangles at most.** MDL files hold at most 32,767 points and 32,767 triangles. Bigger meshes are refused with a message, so reduce them first (e.g. Blender's Decimate).
- **One skin.** Several materials are packed side by side into one skin. Textures are read from inside the FBX, or from next to it. Materials without a texture keep their colour.
- **255 bones at most** with `--bones`.

## Building from source

The source is in `src/`: one C file plus [ufbx](https://github.com/ufbx/ufbx) and [stb_image](https://github.com/nothings/stb), both included.

- **Visual Studio / CMake:** `cmake -S src -B build` then `cmake --build build --config Release`
- **Linux:** `src/build_linux.sh`
- **Windows exe from Linux:** `src/build_windows_mingw.sh`

`tools/mdl7dump.py` prints every part of an MDL7 file: bones, groups, skins, weights, frames and bone matrices. The MDL7 format was never published; this is how it was worked out from GameStudio's own models, and checked against the engine.

## Licence

zlib: free to use in anything, free or commercial, change it and share it. See [LICENSE](LICENSE) and [CREDITS.md](CREDITS.md).

Made by Jason Dube, [nitroengine.dev](https://nitroengine.dev). Questions, ideas and fixes are welcome in [Discussions](https://github.com/nitroengine/fbx2mdl/discussions).
