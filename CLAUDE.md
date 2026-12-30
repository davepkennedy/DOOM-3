# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## User Preferences

- Apply fixes automatically when asked (do not just describe what to do).

## Building

### Windows (primary)

Open `neo/doom.sln` in Visual Studio and build. The solution targets Win32 and supports these configurations: `Debug`, `Release`, `Dedicated Debug`, `Dedicated Release`, and variants with inlines/memory logging.

Requirements: MSVC build tools, Microsoft DirectX SDK (June 2010). If the SDK is not at `C:\Program Files (x86)\Microsoft DirectX SDK (June 2010)`, update the project files.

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

## Known Build Issues (MSVC / Modern Build Tools)

The codebase was originally written for VS 2010 and has several issues with modern MSVC:

1. **`neo/idlib/math/Simd.h` line ~96** — `idSIMDProcessor` lacks a virtual destructor (C5205 warning, UB risk when deleting through base pointer).
2. **`neo/idlib/math/Simd.cpp` lines ~1501, 1527** — Invalid adjacent string literal from `S_COLOR_RED` macro (C3688, compile error).
3. **`neo/TypeInfo/main.cpp` lines ~272–280** — `SOURCE_CODE_BASE_FOLDER` macro produces invalid adjacent literal tokens (C3688, compile error).
4. **`neo/framework/FileSystem.cpp` lines ~3598, 3644** — Accesses `_iobuf::_file` (CRT internal not exposed in modern UCRT). Replace with `_fileno(FILE*)`.
5. **`neo/game.vcxproj`** — MSBuild post-build event command fails (MSB3073); inspect and fix the command's quoting/paths.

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
- **SIMD**: Abstracted via `idSIMDProcessor` with platform-specific subclasses (`idSIMD_SSE`, etc.) selected at startup.
- **Memory**: Custom heap (`Heap.cpp`); `Mem_Alloc`/`Mem_Free` macros; `new`/`delete` overridden in debug builds.

### Game data

Game data (maps, textures, sounds) is not included in this repository and is covered by the original EULA. The engine reads from `base/` (base game) or `d3xp/` (expansion) pak files.
