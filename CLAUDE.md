# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## User Preferences

- Apply fixes automatically when asked (do not just describe what to do).

## Building

### Windows (primary)

Open `neo/doom.sln` in Visual Studio and build. The solution targets Win32 and supports these configurations: `Debug`, `Release`, `Dedicated Debug`, `Dedicated Release`, and variants with inlines/memory logging.

Requirements: Visual Studio with the v145 C++ toolset and a Windows 10/11 SDK. The old DirectX SDK (June 2010) is not needed.

Output goes to `build/Win32/<Configuration>/`: `DOOM3.exe`, `gamex86.dll` (base game) and `d3xp/gamex86.dll` (expansion). `idlib` is linked statically into all three, so rebuild the engine **and** both game DLLs after changing it. The game projects run `TypeInfo.exe` as a pre-build step to generate `GameTypeInfo.h`, which is not tracked.

Only Win32 builds. The solution lists x64, but the projects have no x64 configurations and some code (such as `CPUCount` in `win_cpu.cpp`) does not compile for it.

Projects in the solution:
- **idlib** — static utility library (built first, linked by all others)
- **DoomDLL** — main engine executable (`doomdll.vcxproj`)
- **game** — base game logic DLL (`game.vcxproj`)
- **game-d3xp** — Resurrection of Evil expansion DLL (`game-d3xp.vcxproj`)
- **curllib** — bundled libcurl static library
- **typeinfo** — standalone tool for type introspection
- **MayaImport** — Maya export plugin (requires Autodesk Maya SDK)

Helper batch files in `neo/`: `run.bat`, `runrelease.bat`, `installdebug.bat`, `installrelease.bat`, `clean.bat`.

### Linux

```bash
cd neo
scons
```

Key SCons options (saved between runs in `neo/site.conf`):
- `BUILD=debug|debug-all|release` (default: debug)
- `DEDICATED=0|1|2` (0=client, 1=dedicated, 2=both)
- `JOBS=N` for parallel builds
- `TARGET_GAME=1`, `TARGET_D3XP=1`, `TARGET_CORE=1`

### macOS

XCode project at `neo/sys/osx/`.

## Things to Know Before Changing Code

- **SSE assembly**: `neo/idlib/math/Simd_{MMX,3DNow,SSE,SSE2,SSE3}.cpp` is 32-bit MSVC inline assembly. `idlib.vcxproj` compiles these files with `/arch:IA32` (`NoExtensions`). Keep that: auto-vectorized code can use `ebx` as a frame register, which the assembly overwrites, and the compiler does not warn about it. x64 has to use `idSIMD_Generic`.
- **Slower SSE routines**: three routines are inherited from `idSIMD_Generic` because the compiled C++ is faster, see `ID_SIMD_SLOWER_SSE` in `Simd_SSE.h`.
- **Tic timing**: a tic is always 16 msec of game time (`USERCMD_MSEC`). With `r_swapInterval` set, single player tics are paced by the display refresh rate instead of 62.5 Hz (`r_syncTicsToDisplay`, `GLimp_UpdateDisplayTic` and `idCommonLocal::Async`). Network games keep the original timing.
- **Video modes**: `r_mode` is an index into `r_vidModes` (`RenderSystem_init.cpp`) and is saved in config files, so only add modes at the end. `-1` is `r_customWidth` x `r_customHeight`, `-2` is the desktop resolution. The resolution list in the menu comes from the engine (`R_GetVideoModeChoices`, `idChoiceWindow`), not from `mainmenu.gui`, which is game data.
- **Wide screens**: `r_aspectRatio` sets the field of view (0 = automatic from the resolution, 1 = 16:9, 2 = 16:10, 3 = 4:3). `r_guiAspect` sets the shape of full screen guis and console text (0 = stretched, 1 = 4:3 with the HUD at the screen edges, 2 = 4:3 with the HUD in the middle). All 2D drawing uses 640x480 coordinates, and `R_GetGuiScale` gives the horizontal correction. Which HUD windows move to an edge is decided by their position in the gui file (`HudScreenAnchor` in `ui/Window.cpp`).
- **Rounder models**: `r_smoothModels` (0 to 2, default 1) splits the triangles of MD5 models when they are loaded (`idMD5Mesh::Smooth`), so changing it needs a restart. Edges sharper than `r_smoothModelsAngle` and open edges stay straight. So do flat panels (two or more triangles in one plane, `SMOOTH_FLAT_ANGLE`), because gui surfaces such as ammo counters and locker keypads sit right in front of them. Materials with a deform, like eyes, are skipped because they need the original triangles. The tangents still come from the original triangles (`R_DeriveSmoothedTangents`), because the normal maps were made for them.
- **Surface lighting**: `r_glossLighting 1` (default) replaces `glprogs/interaction.vfp` with the program in `draw_arb2.cpp` (`glossInteractionProgram`), where the size and strength of a highlight depend on the brightness of the specular map. 0 is the original highlight, and it can be switched while playing. Only the original `interaction.vfp` is replaced (checked with length and checksum), so mods keep their own. A file `glprogs/glossInteraction.vfp` overrides the built-in program, which with `reloadARBprograms` is the quickest way to tune it.
- **Soft shadows**: `r_softShadows` (0 to 3, default 2) uses shadow maps (`draw_softshadow.cpp`, GLSL, needs OpenGL 3.3) instead of the stencil shadow volumes. 0 is the original, and it can be switched while playing, because shadow volumes are only created when they are needed (`shadowState` in `Interaction.h`). The GLSL light shader repeats the math of `glossInteractionProgram`, so change both. With a mod's own `interaction.vfp` the stencil shadows are used. `r_softShadowsLightSize` sets the softness, the levels only differ in the number of samples, which is nearly all of the cost.
- **Glow**: `r_glow` (default 1) adds a glow around lamps, screens and effects (`draw_glow.cpp`, needs OpenGL 3.3). It copies the screen before and after the ambient shader passes in `RB_STD_DrawView`, and blurs the difference, so only surfaces that emit light glow. It is added before the fog, never to the HUD or menus. `r_glowStrength` and `r_glowSize` tune it, `r_showGlow 1` shows only the glow. The GLSL and framebuffer functions are shared with the soft shadows (`draw_glsl.h`). Without fog, blend lights, post process materials or debug tools after it, the glow is added in the color grading pass (`RB_NothingAfterGlow`).
- **Contact shading**: `r_contactShading` (0 to 2, default 1) darkens corners and the places where objects touch (`draw_contact.cpp`, ambient occlusion from the depth buffer, needs OpenGL 3.3). It is multiplied with the screen after the lights and before the ambient shader passes, so light sources stay bright. Copying the multisampled depth buffer is slow, so level 1 draws the depth again with half the resolution, and only level 2 makes the copy. The weapon is recognized by its depth range (below 0.5) and left out. `r_contactShadingStrength` and `r_contactShadingSize` tune it, `r_showContactShading 1` shows only the shading.
- **Color grading**: `r_colorGrading` (default 1) gives the finished 3D view more contrast, richer weak colors, cool shadows and warm highlights (`draw_grade.cpp`, needs OpenGL 3.3). It runs at the end of `RB_STD_DrawView`, after the fog and the post process materials, so the HUD and menus don't change. `r_colorGradingContrast`, `r_colorGradingSaturation` and `r_colorGradingTint` scale each part (1 = default, 0 = none). Contrast is one factor for all channels, limited so that none exceeds 1, because clamping turns lava pink. With the view buffer it is the pass that writes the finished view to the window.
- **Room acoustics**: `s_useEAXReverb 1` (default 0) plays the reverb that comes with the levels (`efxs/*.efx`) through OpenAL, `s_useOpenAL 1` alone uses OpenAL without reverb. Both need a restart. It needs the 32-bit `soft_oal.dll` of OpenAL Soft (openal-soft.org, tested with 1.25.2) as `OpenAL32.dll` next to `DOOM3.exe`, which is not in the repository; without it the original mixer is used. `s_reverbVolume` (dB, default -6) sets the strength, 0 is the value of the level files but too loud with OpenAL Soft. `s_headphones` is 0 = automatic, 1 = on, 2 = off, and needs `s_restart`. OpenAL keeps playing sources by itself, so `UpdateOpenALWorld` pauses those of the level while the menu is open. The sound follows the default device of Windows (`ReopenOpenALDevice`). To test without listening, set `ALSOFT_CONF` to an ini file with `drivers=wave` and a `[wave]` section with `file=`, which writes the sound to a file.
- **View buffer**: `r_viewBuffer 1` (default, needs `vid_restart` and OpenGL 3.3) draws the 3D view in its own multisampled framebuffer (`draw_viewbuffer.cpp`) and the window has no multisampling, so the samples are resolved less often. 0 is the old multisampled window. In renderer code, use `RB_BindViewTarget()` instead of binding framebuffer 0, and `RB_CopyViewToImage` or `RB_BeginReadView`/`RB_EndReadView` to read the view. Debug tools that read the screen, tiled screenshots and the editors still draw in the window. `r_showGPUTimes 100` prints the average GPU time of each part of the frame every 100 frames; compare values only within one session, they change with power and heat.
- **Flashlight with a weapon**: with `g_flashlightWithWeapon 1` (default 0, single player only) the flashlight key switches a light at the shoulder of the player (`idPlayer::UpdateCarriedFlashlight`) instead of selecting the flashlight. It uses the values of `weapon_flashlight`, wakes monsters and flashlight triggers (`idWeapon::AlertMonsters`), and is off in cutscenes. The state is the spawn arg `flashlight_on`, so the savegame format is unchanged. The code is in `game/` and `d3xp/`. To test keys such as `_impulse11`, bind them and send real input, because they are not console commands. A savegame made after the `script` command cannot be loaded.
- **Mouse**: `in_rawMouse 1` (default) reads the mouse with raw input, 0 uses DirectInput (`win_input.cpp`).
- **CD key check**: disabled with `ID_ENFORCE_KEY=0` in `_DoomDLL.props`.
- **Expansion**: `d3xp/` is a separate copy of the game code, so most fixes in `game/` are needed there too. Start it with `+set fs_game d3xp`. `idFileSystemLocal::FindDLL` looks for `<fs_game>/gamex86.dll` next to the exe, then `<fs_game_base>/gamex86.dll`, then the base game DLL (never for `d3xp`), and then in the game folders. It needs the complete expansion data, including `d3xp/pak000.pk4`: with only the patch paks, parts of the menu, the weapons and the maps are missing.
- **Never commit** game data or CD keys from `base/`. They are ignored by `.gitignore`.

## Testing

There is no automated test suite. Useful console commands, which also work on the command line with a `+` prefix:

- `testSIMD` — checks every SIMD routine against the generic version for correctness and speed (single player only)
- `timeDemo demo1` — repeatable renderer benchmark, `timeDemoQuit demo1` writes the result to the log and quits. Set `r_swapInterval 0`. It does not cover physics or AI.
- `com_forceGenericSIMD 1` — turns the SSE code off for comparison
- `com_speeds 1`, `com_showTics 1` — frame timing and tics per frame

To keep test runs away from the real settings and saves, pass `+set fs_savepath <temp folder>` and add `+set logFile 2` to get a `qconsole.log`.

## Architecture

The engine is split into a core executable and game DLLs loaded at runtime.

### Core modules (`neo/`)

| Directory | Purpose |
|-----------|---------|
| `idlib/` | Foundation: strings (`idStr`), containers (`idList`, `idHashTable`), math (vectors, matrices, SIMD), memory heap, lexer/parser, file I/O primitives |
| `framework/` | Engine init/shutdown, CVar system, Cmd system, file system (`idFileSystem`), declaration manager (`idDeclManager`), console, compressors |
| `renderer/` | OpenGL renderer: materials, images, models, lighting, interactions, stencil shadows |
| `sound/` | Sound system (OpenAL backend), OggVorbis decoding, sound shaders |
| `cm/` | Collision model (trace, contacts, rotation, translation) |
| `ui/` | GUI/HUD window system (`.gui` script files) |
| `sys/` | Platform layer: `win32/`, `linux/`, `osx/`, `posix/` — windowing, input, threading |
| `tools/` | In-game editors: Radiant level editor, GUI editor, script debugger, decl/particle/AF/sound editors |
| `curl/` | Bundled libcurl for HTTP/FTP downloads |

### Game modules (loaded as DLLs/SOs)

- **`game/`** — Base Doom 3 game: entities (`idEntity`, `idActor`, `idPlayer`), AI, physics, articulated figures (AF), weapons, triggers, AI navigation (AAS)
- **`d3xp/`** — Resurrection of Evil expansion (separate parallel game code tree)

The game interface is defined in `neo/framework/Game.h`. The engine loads `gamex86.dll` (or `game*.so`) at runtime; this is the boundary between engine and game code.

### Key patterns

- **CVars**: Declared with `idCVar` at file scope; accessed globally via `cvarSystem`. Console variables drive most runtime configuration.
- **Commands**: Registered via `cmdSystem->AddCommand()`; console-driven.
- **Declarations**: Assets (materials, sounds, particle effects, entity defs, etc.) are text-based `.def`/`.mtr`/`.prt` files parsed by `idDeclManager`.
- **File system**: Virtual filesystem over `.pk4` (zip) archives and loose files; `fileSystem->OpenFileRead()` etc.
- **SIMD**: Abstracted via `idSIMDProcessor` with platform-specific subclasses (`idSIMD_SSE`, etc.) selected at startup (Win32 only).
- **Memory**: Custom heap (`Heap.cpp`); `Mem_Alloc`/`Mem_Free` macros; `new`/`delete` overridden in debug builds.

### Game data

Game data (maps, textures, sounds) is not included in this repository and is covered by the original EULA. The engine reads from `base/` (base game) or `d3xp/` (expansion) pak files.
