# Credits

- **ufbx** (FBX reading, built into fbx2mdl): Samuli Raivio and contributors, MIT or public domain (your choice) - https://github.com/ufbx/ufbx. Version 0.24.0 in `src/third_party/ufbx`, with its licence.
- **stb_image** (texture reading, built into fbx2mdl): Sean Barrett and contributors, public domain or MIT - https://github.com/nothings/stb. Version 2.34 in `src/third_party/stb` (licence at the end of the file).
- **The MDL formats:** MDL5 follows the GameStudio manual ("MDL and HMP formats"), including its 162-normal table (`src/normals162.h`). MDL7 was never published: its layout was read from GameStudio's own `samples/humanoid.mdl` and `templates/models/turret.mdl` (not included here), with the Assimp project's MDL loader (BSD-3, https://github.com/assimp/assimp) as a guide, and checked against the A8 engine.
- **3D GameStudio** by Conitec / oP group: the engine. The demo's invisible player uses the template model `cube.mdl` from your own GameStudio installation (`templates\models`, not copied here).
- **The demo:**
  - `recast-nav-gamestudio` (https://github.com/nitroengine/recast-nav-gamestudio): the player script, `nitro_nav.dll` / `nitro_nav.h` (Recast & Detour by Mikko Mononen and contributors, zlib) and the walkers' route finding.
  - **The Office level** (`demo/office`: `office.wmp`, `office.wmb`, `standard.wad`, `warlock.mdl`, `Lampe.mdl`): from the AUM (Acknex User Magazine) footstep workshop, issue 8, rebuilt and compiled for GameStudio 8.
  - **Footstep sounds** (`demo/fps_template/sounds`): from the AUM 8 footstep workshop.
  - **The test figure** (`demo/source/figure.fbx`): made for this project. Its skeleton and the idle and walk animations baked into `figure_baked.mdl` / `figure_bones.mdl` come from Mixamo (https://www.mixamo.com, Adobe). The raw Mixamo animation files are not included.
