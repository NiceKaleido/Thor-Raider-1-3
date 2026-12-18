# Thor Raider

Native Android port of Tomb Raider I-III Remastered for the AYN Thor. The bottom screen works as a companion screen.

The APK contains no game assets and no code derived from the game. The user's own Steam files are downloaded inside the app or imported from a folder. The x86-64 game binaries are then translated to ARM64 on the device and cached.

## User guide

### What you need

- **Device:** an AYN Thor (Android 13). The app runs on the top screen and uses the bottom screen as a companion. It also runs without the bottom screen.
- **The game:** your own copy of **Tomb Raider I-III Remastered on Steam** (app 2478970). This exact build is required:
  - **Steam build 25209630** (depot 2478971, manifest 8119698525739072643).
  - The app translates the game's own Windows binaries on the device, and the lower-screen features read game memory at addresses specific to each build. Besides Steam build 25209630 the app knows the Challenge Mode Patch 3 binaries that the Gold Edition mod ships. Other builds run, but without the lower-screen features. The SHA-256 hashes are listed under [Supported builds](#supported-build-i-iii).
  - Versions from other stores (GOG, Epic, consoles) are not supported.
  - The app can download this exact build from your Steam library (see [Steam](#steam)). You can also copy the game folder from a PC (it holds `tomb123.exe` and the folders `1`, `2`, `3`).
- **Storage:** about 6.2 GB for the game files plus a few hundred MB for the translation cache.

### First start

1. Install the APK and open Thor Raider.
2. On the bottom screen, open Options and set the game folder (the folder containing `tomb123.exe`, or an empty folder to download into). Allow file access when asked.
3. To download: sign in under Steam, then press Download from Steam. Otherwise copy the files into the folder yourself.
4. Press Prepare. The first translation of the game binaries takes about 1.5 minutes on the Thor. Later starts load the cache in under a second.
5. Press Play.

### Steam

- **Sign-in:** Options → Steam. Either scan the QR code with the Steam app on your phone (Steam Guard tab), or enter your account name and password and then the Steam Guard code if asked.
  - Thor Raider talks to Steam directly through [JavaSteam](https://github.com/Longi94/JavaSteam). It is not an official Valve client.
  - Your password is never stored. Steam returns a refresh token, which is encrypted with a key in the Android Keystore and kept in the app's private storage. Sign out deletes it.
- **Download:** downloads depot 2478971 at manifest 8119698525739072643 (build 25209630) into the game folder, about 6.2 GB. It only works if your account owns the game. Interrupted downloads resume, and existing files are checked against the manifest, so the same button also repairs a broken install. Keep the app open while it runs.
- **Saves:** Options → Save file.
  - Import file / Export file copy `savegame.dat` from or to any folder you pick, for example to move saves from a PC (`%APPDATA%\TRX\<SteamID>\savegame.dat`).
  - From Steam Cloud downloads your cloud `savegame.dat`, shows how many saves it holds and when it changed next to the local file, and replaces the local file only after you confirm.
  - Every replace backs up the old file next to it as `savegame.dat.bak-<date>` (the last five are kept). Importing is disabled while the game runs, because the game would overwrite the file.
  - To Steam Cloud uploads the save on this device after a confirmation. With "Upload saves to Steam Cloud while playing" on, it uploads a few seconds after the game saves. The current cloud file is backed up first in `cloud-backups/` (last five kept). Automatic uploads stop instead of overwriting cloud saves that changed on another device.
- **Playing status:** while a game runs, Steam shows you as playing Tomb Raider I-III Remastered and counts the playtime. Turn it off under Options → Steam.

### Updates

Options → App updates shows the installed version and checks this repository's latest GitHub release (also on app start, unless turned off). "Download and install" fetches the release APK and hands it to Android's installer, which asks you to confirm; the first time, Android asks you to allow Thor Raider to install apps. An update only installs over an app signed with the same key. If the release was signed with a different key, the app says so instead of installing, because the only way round it is uninstalling, which deletes the app data and your saves (export them first).

### During play

- **Back** on the Thor (or **Guide** on an external controller) opens the options, which include Resume and Exit game.
- **Bottom screen:**
  - A status strip with health, air, TR3 sprint and the equipped weapon with its ammo.
  - Tabs: Inventory, Map, Saves, Stats, Photo and Options, plus an optional Trophies tab (Options → Achievements) that lists your Steam achievements.
  - **Achievement sync:** with "Send unlocks to my Steam account" on, achievements you earn here are added to your Steam profile while you play. It is off by default, needs the Steam sign-in, and never removes achievements.
- **Inventory:** weapons, key items and other items, shown with the game's own 3D icons. Tap an item, then Equip or Use. Keys and puzzle items still have to be used through the in-game ring.
- **Restart warning:** skip logos, boot into and game folder only apply when the game starts. If you change one during play, the options show "Restart required" with a Restart game button. Restarting ends the game process (progress since your last save is lost) and boots straight back in through a small helper activity running in its own process.
- **Options:** theme, controller layout (Nintendo by default, matching the Thor; Xbox and PlayStation change the on-screen button prompts), frame rate (60, 120, Unlimited), vibration feedback, hiding the game's own bars, and startup shortcuts.

- **Photo tab:** Photo mode enters and leaves the game's photo mode; its settings (roll, field of view, vignette, pose, face, outfit, weapon) are set on the lower screen and the camera moves with the sticks. Screenshot saves the upper screen without the menu to Pictures/Screenshots/Tomb Raider I-III.

### Gold Edition

Options → System → Gold Edition installs the [Gold Edition](https://www.nexusmods.com/tombraidertrilogyremastered/mods/945) mod (v1.4) into the game folder. Download either package on another device (Nexus needs an account), copy the zip to the Thor, then choose it with "Choose zip…" (or the unpacked folder with "Choose folder…") and tap Install. The official installer package is unpacked directly from its MSI and cabinets, so nothing has to run on Windows. Installing takes several minutes for about 15 GB; the files it replaces (3.6 GB) are moved to `.thor-gold-backup` in the game folder. The first game start translates the mod's binaries once. "Remove Gold Edition" restores the original files and deletes the added ones.

### No game content in the app

The APK contains no game files and no code derived from the game. All game data, fonts, textures and models are read from your own installation at runtime.

### AI use

This project is developed with heavy use of AI. Most of the code, the reverse-engineering notes and this documentation were written by Anthropic's Claude (through Claude Code), working under the direction of the project owner. The owner set the goals and design, made the decisions, and did the testing on real hardware.

Expect AI-made mistakes. Please report bugs with your game build and steps to reproduce.

## Repositories

- This repository holds the app plus the shared translator and platform layers under `shared/`.
- `shared/` contains no game-specific knowledge. Game-specific facts (hashes, struct offsets, hook addresses) live in the app's profile.

## Layout

| Path | Purpose |
| --- | --- |
| `shared/xlate` | x86-64 PE → ARM64 translator: PE parser, image mapper, discovery, LLVM lifter, AArch64 backend, test tools |
| `build/` | Local build output (ignored) |

## Supported build (I-III)

| Item | Value |
| --- | --- |
| Steam app / depot / manifest | 2478970 / 2478971 / 8119698525739072643 |
| Build id | 25209630 |
| `tomb123.exe` | `614f9578215a213a0950b0cb1533d7d416fb5eb1daac6e6375da0e08c8e2b729` |
| `1/tomb1.dll` | `979990f9a2db7474e2b18f204d748cecb5aae2b72cec5ed05e0a2353683a1687` |
| `2/tomb2.dll` | `c91e8fe752d765f0ee6b52bf0cc5016c33ee9d850fe001272f17a302c6253d1a` |
| `3/tomb3.dll` | `067a18610ea06f28ae63e615d8b0986cf2a87383e2acb61f1faf37a175102e30` |

Gold Edition v1.4 replaces the binaries with the Challenge Mode Patch 3 build (PE time stamps `6a4b7c28` / `6a4b7c3f` / `6a4b7c37` for the DLLs). The app tells builds apart by the DLL's PE time stamp; the Patch 3 addresses in `game_state.cpp` were ported from 25209630 by matching the code around every use (structure layouts are identical, data moved by about −0x1000).

| Gold Edition v1.4 | SHA-256 |
| --- | --- |
| `tomb123.exe` | `b0c53c7716c674c1a3277c067b8ca35effe802374a9a9f138ffad7766ac7b098` |
| `1/tomb1.dll` | `36e236dfb9c9028cbefa60e3c8ff6aeaef31853a6957a5de9b647f7c1016f909` |
| `2/tomb2.dll` | `23ba618551e8de9bae24e5e969f8b34db95a84a73e92a7aa5626e5f30ea05170` |
| `3/tomb3.dll` | `001e2fd100557bd3b18885cfd3ec484cc67f062c73cd1964ffe420cba53916ba` |

## Binary structure

- `tomb123.exe` is the host. It contains the OpenGL 3.2 core renderer, WINMM waveOut audio, XInput/HID input, the Steam API (`ISteamUserStats` v013), PlayFab/EOS, TLS and delay imports.
  - Image base `0x140000000`, SizeOfImage `0xc973000` (`.data` is ~200 MB of BSS).
- `tombN.dll` contains the per-game logic. It imports only KERNEL32 and exports `run(Host*)` and `patchSaveIfNeeded`.
  - Image base `0x180000000`.
  - All engine services are reached through the host table passed to `run` (for example `call [rcx+0x40]`, `jmp [rax+0x2f8]`).

## Building the translator tools (macOS host)

Requirements: CMake, Ninja, LLVM 23 (`brew install llvm`) and Rosetta 2 (for the differential tests). Zydis v4.1.1 is fetched by CMake.

```sh
cmake -S shared/xlate -B build/xlate-host -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DCMAKE_PREFIX_PATH=/opt/homebrew/opt/llvm
cmake --build build/xlate-host
```

The build produces these tools:

| Tool | Purpose |
| --- | --- |
| `xlate-report` | Discovery and coverage report |
| `xlate-lift` | Lifts a whole binary, verifies the IR, optimizes and emits AArch64 objects in parallel chunks, and reports timing. Supports `--profile N`, `--function HEX`, `--ll`, `--obj-dir`, `--triple`, `--cpu` and `-O0`..`-O3` |
| `xlate-difftest` + `xlate-diffref` | Differential tester: lifted code against real x86-64 execution under Rosetta |

## Translator design

### Discovery

- Recursive descent from the entry point, exports, `.pdata` roots and every relocated pointer into code.
- Direct calls and tail jumps add new functions.
- Jumps into another function's range (CRT routines with shared tails) are followed and duplicated.
- **MSVC jump tables:** recognises `cmp idx, N / ja`, then an optional `movzx idx, byte [base+idx+IDX]`, `mov r, [base+idx*4+TAB]`, `add r, base` and `jmp r`. The image base may sit in the base or the index slot.
- **`--map`:** maps the image at its preferred base, or relocates it via `.reloc` if that range is taken. On arm64 macOS the dyld shared cache occupies `0x180000000`, so the DLLs relocate there. On Android they load at their preferred base.

### Lifting (x86-64 → LLVM IR)

- **Functions:** each guest function becomes `void x_<addr>(CpuState*)`, where `CpuState` is defined in `include/xlate/cpu.h`.
- **Registers:** kept in per-function allocas, so SROA promotes them to SSA. They are synced to `CpuState` only around calls, returns and runtime helpers.
- **Calls:** after a call only the Win64 volatile registers are reloaded (rax, rcx, rdx, r8-r11, rsp, xmm0-5). The ABI guarantees the rest are preserved.
- **Flags:** CF/ZF/SF/OF/PF are function-local `i1` values. The ABI never passes flags across calls, so unused flag computations are dead code and vanish. AF is not modelled. `syncFlags` (tests only) stores flags into `CpuState.flags`.
- **Addresses:** RIP-relative addresses and relocated `imm64` values are computed from a runtime image-base global (`<prefix>_image_base`), so translated code works at any load address.
- **Calls and jumps:**
  - Calls push the real return address onto the guest stack, so stack layouts match the original.
  - Direct calls become direct LLVM calls.
  - Indirect calls and jumps go through `xrt_dispatch(state, target)`.
  - Tail jumps to known functions are `musttail` calls.
  - Jump tables become `switch` instructions with a dispatch fallback.
- **Atomics:** `lock` read-modify-write instructions, `cmpxchg`, `xadd` and memory `xchg` become LLVM atomics.
- **Runtime helpers:**
  - CPUID, RDTSC and XGETBV call `xrt_helper`.
  - String instructions call `xrt_string`.
  - Traps call `xrt_trap`.
  - Unimplemented instructions call `xrt_unimplemented`.
- **SSE coverage:** SSE through SSE4.1 is implemented as used by the binaries: scalar and packed float/double arithmetic, compares, conversions with x86 "integer indefinite" semantics, shuffles, unpacks, packs, integer SIMD, `round*`, `blend*`, `pshufb`, `ptest`, insert/extract.
- **VEX/AVX/FMA:** not implemented. These occur only in CRT routines dispatched on CPU features, and translated CPUID reports no AVX.
- **Inlining:** lifted functions are `noinline`. Inlining one lifted function into another duplicates the full state sync and made the optimizer explode, so each function is compiled on its own.

### Backend

- LLVM O2 plus AArch64 codegen to an object file in memory (`src/compile.cpp`).
- The default target is `aarch64-linux-android29` with CPU `cortex-x3` (Snapdragon 8 Gen 2).
- Work is split into chunks and compiled on all cores.
- LoopStrengthReduce is disabled. In LLVM 23 it never finishes on the lifted Vorbis bit reader in `tomb123.exe` (it spins inside a ScalarEvolution GCD computation).

### Pitfall: never let `ConstantInt::get` truncate

LLVM no longer truncates oversized values implicitly when it builds `APInt`, and release builds skip the assertion.

- Passing a sign-extended 64-bit immediate to an `i32`/`i16` constant produced non-canonical constants.
- Such a constant prints correctly, so reparsed `.ll` files look fine, but it makes the optimizer fold unsigned compares wrongly.
- All lifter constants go through `cst()`, which truncates explicitly.

### Current results (build 25209630, Apple M5 Pro, 15 jobs)

| Binary | Functions | Lifted insns | Implemented | Compile wall | Compile CPU | Object |
| --- | --- | --- | --- | --- | --- | --- |
| tomb123.exe | 1207 | 102,131 | 98.73% | 1.4 s | 15 s | 2.6 MB |
| tomb1.dll | 1428 | 183,057 | 99.47% | 1.7 s | 22 s | 3.7 MB |
| tomb2.dll | 1576 | 225,681 | 99.57% | 10.0 s | 38 s | 5.0 MB |
| tomb3.dll | 1818 | 299,691 | 99.67% | 8.0 s | 53 s | 6.4 MB |

- Discovery reaches 97.5–98.6% of `.text` with no decode errors.
- Everything still unimplemented is VEX/AVX/FMA in the CRT's CPU-dispatched paths, plus a handful of `rcr`, `pcmpistri` and `pmuldq` instructions.
- Total translation is about 130 s of CPU. On the Thor this should mean roughly 1–2 minutes on first launch.
- tomb2's wall time is dominated by one heavy chunk; size-balanced chunking is planned.

## Differential testing

`xlate-difftest` checks lifted code against real x86-64 execution.

1. It collects every decoded instruction of a binary, groups them by shape (mnemonic, prefixes, operand kinds and sizes), and lifts N instances per shape in single-instruction mode.
2. It builds random CPU states:
   - GPRs: biased toward small and edge values.
   - XMM lanes: mixed random floats, specials and raw bits.
   - Memory operands are steered into a scratch page at `0x300000000`, which both processes map identically.
3. `xlate-diffref`, an x86-64 binary running under Rosetta, executes the original instruction bytes natively, with MXCSR reset per test, and records registers, flags and a scratch-memory hash.
4. The lifted functions are compiled with the production `compileModule` path (O2), loaded into ORC, and run on the same states.
5. Registers, defined flags (Zydis undefined-flag masks), XMM (NaN payloads tolerated, `rcp`/`rsqrt` approximated) and memory must match.

```sh
build/xlate-host/xlate-difftest --ref build/xlate-host/xlate-diffref --work /tmp \
    --per-shape 6 --per-insn 24 --seed 7 tomb123.exe
```

Current result: **0 failures across about 285,000 cases** over all four binaries (283,073 pass). The 679 skipped cases are ones where the reference itself faulted, for example `#DE` from `div`.

Known reference quirk: Rosetta computes `cmpxchg`'s CF/SF/OF/PF from `dest − acc`, while Intel/AMD hardware uses `acc − dest`. The lifter follows hardware, and the tester compares only ZF for `cmpxchg`.

What it does not cover yet: control flow (branches, calls, jump tables), string instructions, RIP-relative and segment addressing, and multi-instruction sequences. Function-level tests come with the runtime.

## Runtime (`shared/xrt`) and macOS harness

`xrt` loads the translated binaries and stands in for Windows:

- **Loader:**
  - Maps the PE images.
  - Binds normal and delay imports to thunks, which are fake addresses in a reserved area that the dispatcher maps to native functions.
  - Sets up implicit TLS (TEB `0x58` array plus the module TLS index), runs TLS callbacks, and calls DllMain.
- **Translation:**
  - Lifts and compiles the modules in parallel, size-balanced chunks.
  - Caches the objects on disk, keyed by binary hash, translator version, triple and CPU.
  - Links them in-process with ORC/JITLink and fills the guest→host dispatch table.
- **Guest threads:** each has its own 8 MB stack, a fake TEB (stack bounds, TLS array, PEB pointer with ProcessParameters) and a `CpuState`. `callGuest()` enters guest code from native code with Win64 conventions.
- **ABI bridge:** `thunk<F>()` (in `abi.h`) turns a plain C++ function into a Win64-callable thunk: integer and float arguments from registers and stack, results in rax/xmm0, plus the return-address pop.
- **Shims:**
  - KERNEL32: heap, critical sections/SRW/condition variables, events, semaphores, threads, TLS/FLS, files with case-insensitive path mapping, find, locale and code pages, modules, LoadLibrary/GetProcAddress.
  - USER32/GDI32: window classes and windows, message queue fed by platform events, `WM_*` dispatch to the game's WndProc, pixel formats.
  - OPENGL32/WGL: a GL bridge with BC7 → RGBA8 decoding (via `bcdec`) when the platform lacks BPTC, and a GLSL 150 → ES 320 rewrite for GLES.
  - WINMM: waveOut streaming through the platform audio queue, timers.
  - XInput.
  - Steam:
    - Context init, interface objects with vtables, callbacks.
    - Achievements are persisted to `steam_achievements.txt` and forwarded through `steam::onAchievement`.
    - The SteamID is still a placeholder; it will become the logged-in user's real ID.
  - SetupAPI/HID report no devices.
  - PlayFab/EOS/libHttpClient are inert.
- **Path mapping:**
  - `C:\TR\` maps to the install directory.
  - `C:\Users\Thor\` maps to the writable data directory.
  - Saves land in `<data>/AppData/Roaming/TRX/<SteamID>/savegame.dat`.
- **Platform interface:** `xrt/platform.h` covers window, GL context, events, audio and gamepad. It is implemented by `tools/platform_sdl.cpp` (macOS harness) and will be implemented by the Android app.

Run the harness:

```sh
build/host/xrt/thor-host --data /tmp/thor-data --cache /tmp/thor-cache "<Steam install dir>"
```

| Environment variable | Effect |
| --- | --- |
| `XRT_LENIENT=1` | Unimplemented imports log and return 0 instead of aborting |
| `XRT_TRACE_FILES=1` | Logs file opens |
| `XRT_DUMP_SHADERS=1` | Prints shader sources |
| `XRT_SCREENSHOT_DIR` + `XRT_SCREENSHOT_FRAMES=30,600` | Saves PPM frame captures |

The harness logs FPS every 5 s, and on a crash it reports the guest function and a guest stack.

Current state: `tomb123.exe` and all three game DLLs translate, link and run. On an M5 Pro the macOS harness plays through:

- the EULA (scrolled and accepted with scripted input), studio logos, and the TR1 title screen with the 3D passport ring;
- Lara's Home, where Lara is controllable at 120 fps with remastered graphics.

Scripted input for tests: `XRT_INPUT="ms:vk[:holdms],..."`, for example `3000:0d,27000:26:1500`.

## Android app

The I-III app lives in `app/`: Kotlin and Compose, with the native code in `app/src/main/cpp`.

- **Native side:**
  - `libthorraider.so` contains the translator, the runtime, LLVM (AArch64 only), glslang and SPIRV-Cross.
  - `platform_android.cpp` implements `xrt::Platform` with EGL/GLES 3.2, AAudio (ring buffer) and input/pad state from Kotlin.
  - `jni_bridge.cpp` handles pretranslation with progress callbacks, the game thread (64 MB stack), surface hand-over, and stderr mirrored to logcat (tag `ThorRaider`).
- **Kotlin side:**
  - `LauncherActivity`: classic-styled launcher with the game folder (All-files access), Prepare (translation with progress and timing) and Play.
  - `GameActivity`: fullscreen SurfaceView, with gamepad buttons and axes mapped to XInput and keyboard keys mapped to VK codes.
  - `CompanionActivity`: opened on the secondary display; currently a placeholder.
- **Shaders on GLES:** GLSL 1.50 is transpiled to GLSL ES 3.20 with glslang (GL SPIR-V) and SPIRV-Cross, with explicit locations stripped so names keep linking. All 97 unique game shaders validate (`xrt-shadertest`).

Build:

```sh
ANDROID_NDK=<ndk 28.2> LLVM_TBLGEN=$(brew --prefix llvm)/bin/llvm-tblgen scripts/build-llvm-android.sh   # once, ~2.4 GB
JAVA_HOME=<JDK 21> ./gradlew :app:assembleRelease
```

- The LLVM location defaults to `build/deps/llvm-android-23.1.6`. Override it with `-Pthor.llvmDir=` or `THOR_LLVM_DIR`.
- The APK is about 83 MB and contains no game files or game-derived code.

### On-device status (AYN Thor, Snapdragon 8 Gen 2, Adreno 740)

- **First-launch translation:** 87 s for all four binaries (exe 10 s, tomb1 14 s, tomb2 29 s, tomb3 34 s). Later launches load the cached objects in under 1 s.
- **CPU features:** code is compiled for the features the kernel actually reports. The Cortex-X3 implies SVE2, but Qualcomm leaves SVE disabled, so SVE/SME are forced off; otherwise translated code hits SIGILL.
- **GPU:** the Qualcomm GLES driver exposes `GL_EXT_texture_compression_bptc`, so BC7 uploads natively with no CPU decode.
- **Running:** the game runs on the top screen (EULA screen verified), the companion placeholder runs on the bottom screen, controller input arrives via XInput, and audio streams through AAudio.
- **Fixed from device testing:**
  - **Audio:** the game opens waveOut with `CALLBACK_WINDOW` and refills only when `MM_WOM_DONE` is posted to its window. The runtime now posts it.
  - **Gamma:** the game renders linear and enables `GL_FRAMEBUFFER_SRGB`, so the Android EGL surface is now created with `EGL_GL_COLORSPACE_SRGB_KHR`; `GL_EXT_sRGB_write_control` lets the game toggle conversion as on PC.
  - **Classic graphics:** these use `BGRA` + `UNSIGNED_INT_8_8_8_8_REV` uploads, which GLES lacks. The bridge swizzles them to RGBA8. Unsized `GL_DEPTH_COMPONENT` textures get sized depth formats.
  - **Launcher layout:** the top screen is only about 834×469 dp. The launcher keeps Play and Prepare there, and all options (game folder, re-translate, clear cache, Play) live on the bottom screen's Options tab.
  - **Cache:** stale translation-cache entries are pruned after each Prepare.
- **Test hook:** `adb shell am start -n dev.thorraider.tr123/.LauncherActivity --ez auto true` translates and starts the game without touching the screen. Logs go to `adb logcat -s ThorRaider`.

### Launch options and lower-screen theme

- **Command line:** the exe understands `-nolegal` (skip logos and legal screens), `-1`/`-2`/`-3` (boot straight into TR I/II/III), `-novsync`, `-width`/`-height`, `-noload` and `-dev`. The app's "Skip logos" and "Start with" settings map onto these, and the harness passes them with `--args "-nolegal -2"`.
- **Frame rate:** 60, 120 or Unlimited.
  - 60 and 120 use vsync, a frame limiter in `AndroidPlatform::swapBuffers` and `Surface.setFrameRate`.
  - Unlimited passes `-novsync` with swap interval 0.
  - The game's own `wglSwapIntervalEXT` calls are overridden by the setting.
- **Current game:** the runtime wraps each game DLL's `run` export, so `xrt::currentGame()` reports which game is running (exposed to Kotlin).
- **Theme:** Automatic follows the running game, or the theme can be fixed to I (bronze), II (green) or III (silver/blue).
- **Game font:** the lower screen uses the game's own font, loaded at runtime from `<install>/<game>/TEX/FONT0.DDS`; nothing is bundled.
  - `game_font.cpp` decodes the BC7 atlas and skips the icon band.
  - It splits the remaining bands into glyphs (a two-cluster gap threshold joins multi-part glyphs) and maps them onto the ASCII sequence `!`…`~` with a per-row baseline.
  - This works for all three fonts: TR1 bronze, TR2 green, TR3 white serif.

### Companion data

`XRT_PROBE="module+rva:i16|i32|u64|p16@OFF,..."` prints watched values every 2 s in the macOS harness. `p16@OFF` follows a pointer and reads the int16 at `+OFF`.

Lara state (build 25209630). Addresses are RVAs from the DLL's image base; all three games share the struct layout.

| | TR1 `tomb1.dll` | TR2 `tomb2.dll` | TR3 `tomb3.dll` |
| --- | --- | --- | --- |
| `Lara` struct | `0x33E8E0` | `0x37CA00` | `0x3D6920` |
| Item array base (from the host) | `0x420D78` | `0x532700` | `0x4C0D28` |

| Field | Offset |
| --- | --- |
| `item_number` | `+0x00` |
| `gun_status` | `+0x02` |
| `gun_type` | `+0x04` |
| `request_gun_type` | `+0x06` |
| `air` | `+0x16` (int16, max 1800, or 2700 with a game option) |
| TR3 sprint/dash | `+0x34` (int16, max 120) |
| `LaraItem` pointer | `+0x1B0` |
| Hit points | `LaraItem + 0x26` (int16, max 1000) |

Items are `0xE50` bytes each.

Ammo slots are int32 at the following offsets, found by decoding each game's weapon-firing jump table:

| gun_type | TR1 | TR2 | TR3 |
| --- | --- | --- | --- |
| 1 | pistols `+0x140` (refilled to 1000, i.e. unlimited) | pistols `+0x140` | pistols `+0x140` |
| 2 | magnums `+0x148` | automatic pistols `+0x148` | Desert Eagle `+0x148` |
| 3 | uzis `+0x150` | uzis `+0x150` | uzis `+0x150` |
| 4 | shotgun `+0x158` | shotgun `+0x158` | shotgun `+0x158` |
| 5 | — | M16 `+0x178` | MP5 `+0x178` |
| 6 | — | grenade launcher `+0x168` | rocket launcher `+0x168` |
| 7 | — | harpoon `+0x160` | grenade launcher `+0x170` |
| 8 | — | — | harpoon `+0x160` |

Shotgun counts are shown divided by 6 (shells), as the games' HUD does.

- `app/src/main/cpp/game_state.cpp` reads these values. The Status tab and the always-visible status strip poll them at 10 Hz.
- Verified on the Mac in all three games' Lara's Home, and live on the Thor (TR3).

### Inventory (lower screen)

The Inventory tab reads the game's own ring lists and runs item actions through the game's own code.

| | TR1 | TR2 | TR3 |
| --- | --- | --- | --- |
| Main ring list (23 × item pointer) | `0x11BD10` | `0x15A5F0` | `0x1B3930` |
| Main ring count (int16) | `0x105ABC` | `0x13FEDC` | `0x1933F8` |
| Main ring quantities (int16[23]) | `0x11BDC8` | `0x15A6A8` | `0x1B39E8` |
| Keys ring list | `0x11C590` | `0x15A8F0` | `0x1B3C30` |
| Keys ring count | `0x120D44` | `0x15F254` | `0x1B888C` |
| Keys ring quantities | `0x11BFE0` | `0x15A8C0` | `0x1B3C00` |
| Object name table (`char*[]`) | `0xC7EA0` | `0xFB2A0` | `0x14B650` |
| `UseItem(int16 object)` | `0x2A620` | `0x54420` | `0x77970` |
| `SoundEffect(id, pos, flags)` | `0x88480` | `0xA6DD0` | `0xF2AD0` |
| Per-frame HUD routine (command hook, never hidden) | `0x6FF60` | `0xA11C0` | `0xEE1B0` |
| Health bar draw (`percent`) | `0x70BA0` | `0xA1E00` | `0xEEDF0` |
| Air bar draw | `0x71300` | `0xA2560` | `0xEF750` |
| Ammo counter (returns 1 when shown) | `0x1B5C0` | `0x365F0` | `0x49FE0` |
| Ammo text pointer / active text count | `0x120D10` / `0x12664C` | `0x15F220` / `0x16512C` | `0x1B8858` / `0x1BE90C` |
| Host struct pointer (graphics flag at `host+0x854` bit 0: 1 = modern) | `0x420D70` | `0x434EB0` | `0x496C58` |
| Level statistics block | `0x4F4BD0` | `0x532D2C` | `0x594E28` |
| Build save data `(0)` | `0x3C3C0` | `0x67F00` | `0xA3EC0` |
| Save to slot `(slot)` (calls host `+0xD8`) | `0x1AAC0` | `0x26720` | `0x3E540` |
| Passport load flag / slot | `0x120D90` / `0x120D94` | `0x15F2A8` / `0x15F2AC` | `0x1B88E0` / `0x1B88E4` |
| Per-frame control phase (game loop exits when it returns non-zero) | `0x8CF0` | `0xC7D0` | `0x21390` |

- **Item records:** each ring entry points at an item record with the object ID as int16 at `+0x08`.
- **Names and models:**
  - Object names come from the game's name table at runtime, e.g. `GUN_OPTION` or `KEY_OPTION1`.
  - The runtime records every `<game>\ITEM\*.TRM` the game opens. An item's 3D icon is `<NAME>.TRM`, or the most recently opened `<NAME>_<LEVEL>.TRM` for level-specific keys and puzzles. Nothing is bundled.
- **Item actions:**
  - Equipping weapons and using medipacks or flares are queued from the UI, then run on the game thread inside a hook on the health-bar draw function (called every in-level frame), via `UseItem`. This is the same path the ring inventory takes.
  - Lower-screen actions give vibration feedback, which can be switched off in Options. `SoundEffect` stays wired up (harness command `s<id>`) but the app no longer plays sounds for lower-screen actions.
- **Statistics block:** timer `+0x00` (frames at 30 per second), ammo used `+0x04`, hits `+0x08`, distance `+0x10` (419 units per metre), kills `+0x14` (int16), secret flags `+0x16` (byte), medipacks used `+0x17` (counted in halves).
- **Saves:**
  - `savegame.dat` = `0x2004`-byte header + 96 slots of `0x6800` bytes, 32 per game in game order (TR1 0–31, TR2 32–63, TR3 64–95).
  - Each slot is a copy of the game's savegame block. Byte `+0` = 1 means the slot is used, `+8` is the save number the passport shows, the statistics block sits at the same offset as in memory, and the level index is at `+0x628` / `+0x624` / `+0x8D2`.
  - Level names come from the game's tables at `0x2C58B8` / `0x303A50` / `0x35D9B0`.
- **Save and load from the lower screen:**
  - Saving calls the game's own "build save data" and "save to slot" functions on the game thread, as the passport does.
  - Loading sets the passport slot global, clears the load flag (0 = load a saved game) and makes the control phase return 1 for one frame. That matches what the passport produces when you pick a slot, as traced in a real TR2 level; it reloads the level from the slot. Setting the flag to 1 instead makes the remaster exit.
  - The remaster's own hotkeys are F5 (Save Game page) and F9 (Load Game page). The lower screen's "Save game" and "Load game" buttons send these keys.
- **Lower screen as a Presentation:**
  - The companion UI is an `android.app.Presentation` on the second display, owned by the current top-screen activity (launcher or game), the same approach as melonDS DualScreen.
  - On the AYN Thor, audio is routed to the speaker of the screen an app's activity lives on. With the companion as its own activity on display 4, game audio came out of the bottom speaker; as a Presentation, the app only has activities on the top screen and audio plays from the top.
  - While a game runs, the presentation window is not focusable, so input focus stays on the game; controller events that reach it are forwarded to the game.
- **Map:**
  - Rooms: pointer to an array of `0xA8`-byte rooms at TR1 `0x420D68` / TR2 `0x45EEE0` / TR3 `0x496D00`, with the room count (int16) at `0x420C30` / `0x434D30` / `0x495E30`.
  - Room fields: floor-grid pointer `+0x10`, world x/y/z `+0x28/+0x2C/+0x30`, sector counts `+0x3C` (z) and `+0x3E` (x).
  - Sectors are 12 bytes, indexed `z + x * zCount`. Byte `+9` is the floor height in units of 256, with −127 = wall.
  - Lara's room is item `+0x1C`, her position `+0x58`, her heading `+0x66`.
  - The lower screen reads every room when a level loads and builds a world grid of floor heights.
  - The area Lara can walk to is found by a flood fill from her cell, accepting steps of up to 768 units, and drawn bright with an outline. Everything else is shaded by its height relative to Lara and gets faint outlines at drops over 1024 units.
  - The map image is rendered natively (`renderLevelMap` in `classic_model.cpp`) from the level file the game has open: room sectors give floor heights, each sector is textured with the room's floor polygon lying on it (its object texture mapped across the tile), walls use the darkened floor colour, and water rooms are tinted blue. The walkable-area flood fill also runs natively, and the image is only re-rendered when that area or Lara's height band changes.
  - The static map layer is drawn into a cached bitmap. It is rebuilt only when Lara enters a different walkable area or the level changes; Lara's marker, the items and the status bars update every display frame.
  - Default view is isometric: each sector is a raised tile at its floor height, with front faces dropping to the neighbouring floor, painted back to front. Floors more than 1.5 sectors above Lara are left out so upper storeys don't hide her. A button switches to the flat 2D view.
  - Doors, trapdoors, key holes, puzzle holes and switches come from the level's item array (TR1 `0x420D78` / TR2 `0x532700` / TR3 `0x4C0D28`, `0xE50` bytes per item, object `+0x10`, state `+0x12`). They are classified by the game's object names, and doors show red when closed (state 0) and green when open.
- **Lower-screen Saves tab:** a quick slot you choose (default 32), quick save/load, and a browser of all 32 slots with level, play time and save number, plus Load, Save here and Use as quick slot.
- **Loading from the main menu:** the title ring runs inside the inventory function's own loop. The per-frame ring control (TR1 `0x1B7B0` / TR2 `0x36910` / TR3 `0x4AC70`) is hooked. To load from the title, it sets the chosen item to the passport (object 71 / 120 / 145), clears the load flag, sets the slot and returns non-zero, so the loop ends exactly as if the passport's Load Game had been used.
- **Icon orientation:** each ring entry stores the ring tilt (`+0x18`), the item tilt (`+0x1C`) and the item rotation (`+0x20` in TR1, `+0x22` in TR2/TR3), in 65536-per-turn units. Classic icons apply them the way the game does: object tilt first, then rotation (+180°), then the ring tilt, with the classic model mirrored on X to match the game's view. Modern icons use fixed views.
- **Classic item icons:**
  - In classic look, the lower screen renders items from the original level file the game has open (`<game>/DATA/*.PHD` or `*.TR2`, recorded when the game opens it).
  - `classic_model.cpp` parses the TR1/TR2/TR3 level formats: 8-bit textures with palette (TR1), 16-bit ARGB1555 textures (TR2/TR3), mesh data and pointers, mesh trees, frames, moveables and object textures. TR3 stores object textures after the animated textures.
  - It builds the moveable for the item's object ID from its first animation frame (rotations applied Y, X, Z; TR1 packs the rotation words in swapped order) and converts it into the same triangle model the modern icons use, with an alpha test for transparent texels.
  - Every gameplay level of all three games parses. Lara's Home and cutscene levels lack some items, and those icons fall back to the modern model.
- **Classic/modern look:** the lower screen reads `host+0x854` and switches between `FONT0.DDS` and `FONT0_OG.DDS`. The classic fonts are uncompressed 32-bit DDS files. HUD digits sit on a fixed grid in every font atlas (one digit every 40/1024 of the width in the top row).
- **Hiding the game's bars:** the bar draw functions return early, and TR3's exposure (`0xEFF10`) and sprint (`0xEFC50`) bars are hidden too. The ammo counter is hidden by taking the game's own "no weapon drawn" path, which removes the text object and returns 0.
- **Keys and puzzle items:** the ring's chosen-item global (int16) is at TR1 `0x106B28` / TR2 `0x13FF14` / TR3 `0x194D98`. Lock and puzzle-hole handlers consume it when Lara stands at them. The lower screen's Use button sets it to the item's object ID on the game thread and clears it again after 2 s if nothing used it.
- **Draw/holster:** `UseItem` on the equipped weapon draws it. Holstering sets `gun_status` (`Lara+0x02`) from 4 (ready) to 3 (undraw) on the game thread, as the draw key does.
- **Pause:** while the options overlay covers the top screen, the game thread blocks after `eglSwapBuffers`. `QueryPerformanceCounter`, `timeGetTime` and message times run on a game clock that stops while paused, so the game doesn't jump forward on resume.
- **Harness test:** `XRT_TEST_USE="20:s109,22:u185"` plays a sound or uses an object at the given second and prints the inventory. `h1`/`h0` hide/show the HUD, `H` holsters, `p` takes a screenshot (with `XRT_SCREENSHOT_DIR`), `k<module>@<rva>` makes a function return immediately, and `w<module>@<rva>=<v>` / `W<module>@<rva>=<v>` write an int16 directly or into the item a pointer points to (`+0x26`). `XRT_HOOK_EXTRA="tomb1.dll:70ba0,..."` adds hookable functions for such experiments. `XRT_DUMP="22/40:dir"` dumps all module images at those seconds.

### Discovery fix

A TR2 callback (`tomb2.dll+0x7ABF0`) was only referenced through `lea r9, [rip+…]` inside a function without unwind info, so discovery missed it. `lea` targets outside known functions now count as function entries when they are 16-byte aligned or follow `int3`/`ret` padding. This added 29–55 functions per binary. The translator cache version is now `xlate-3`.

## Release workflow

- `.github/workflows/build.yml` builds the APK on every push to `main`, on pull requests and on version tags. The APK is kept as a build artifact.
- LLVM for Android is built once from the pinned version (`scripts/build-llvm-android.sh`, with a host `llvm-tblgen` built first) and cached. The first run takes about an hour; later runs only build the app.
- The workflow fails if the APK contains any game-like file (`.dds`, `.phd`, `.tr2`, `.trm`, `.ogg`, `.exe`, `.dll` and so on).
- **Releases:** a push to `main` publishes a GitHub release `vX.Y.Z` when `versionName` in `app/build.gradle.kts` has no release yet (so raising the version releases it); pushing a tag `vX.Y.Z` does the same. The release holds the APK and the matching section of `CHANGELOG.md` as notes.
- **Signing:** with the repository secrets `KEYSTORE_BASE64` (a base64-encoded keystore with the key `thorraider`) and `KEYSTORE_PASSWORD` (store and key password), release APKs are signed with that key, so later releases install as updates (also through the in-app updater, which checks the key before installing). Without them the APK is signed with the runner's temporary debug key, and the release notes say so.

## Roadmap

1. Translator front end ✔.
2. Lifter and AArch64 backend ✔, differential tests ✔. Still to do: runtime (`xrt_*`: dispatcher, string ops, CPUID, traps), translation cache, and an LLVM build for Android.
3. Win32/GL/audio shims; game select menu and TR1 running in a macOS desktop harness.
4. Android app: EGL/GLES 3.2, Oboe, gamepad, on-device translation with progress screen; TR1-3 playable on the Thor.
5. Companion screen: status (health, air, TR3 sprint, ammo), discovered-area map, inventory, save/load, settings.
6. Steam: login ✔, pinned depot download ✔, cloud save import ✔. achievements tab and achievement sync ✔, playing status ✔, cloud upload ✔.
7. Release workflow ✔. Still to do: polish and full playthrough validation.
