# Changelog

All notable changes to Thor Raider I-III. Versions follow [Semantic Versioning](https://semver.org/); each version is published as a GitHub release (`vX.Y.Z`) by the workflow when `versionName` is raised.

## [Unreleased]

## [1.2.0] - 2026-12-24

### Changed
- The lower screen follows the Thor's second display while the app runs: switching the lower screen off (or a device with one screen) closes it and brings the game's own HUD and menus back to the upper screen; switching it on again reopens it. Only the built-in lower screen counts, and only while it is on.
- Entering photo mode in the game (L3+R3) switches the lower screen to the Photo tab, and back afterwards.

### Fixed
- Loading a save from the lower screen while the Select screen (inventory ring) was open only happened after closing it; it now loads right away.

## [1.1.1] - 2026-12-18

### Fixed
- Opening Options, System on the lower screen crashed the app (the Gold Edition file pickers had no activity to report back to).
- Gold Edition: a zip or folder chosen from the lower screen was ignored (the lower screen is rebuilt while the file browser covers the app, which dropped the answer). Files picked from Recent, Downloads or a search are accepted too.
- Save file Import and Export on the lower screen did nothing (Export left an empty file) for the same reason.
- The lower screen stays up while the file browser is open instead of falling back to the system home screen.

## [1.1.0] - 2026-12-18

### Changed
- Smaller inventory tiles; a selected item no longer takes up most of a row.
- The game's photo menu is hidden on the upper screen whenever the lower screen's Photo tab is on (it was tied to "Hide the game's bars"). With the Photo tab switched off, or without the lower screen, the menu always shows on the upper screen.

### Fixed
- Lower-screen text no longer turns into garbled glyphs while the game is downloading (the game font was read from half-written files).
- Long item names wrap on the highlighted inventory card instead of being cut off.
- Inventory models: about 330 item models that use several textures or render passes (passports, map compass, several keys and puzzle items) failed to load and showed no picture; they now load with their textures.

## [1.0.0] - 2026-12-08

### Added
- Photo tab: enters and leaves the game's photo mode and mirrors all its settings on the lower screen (camera roll and field of view as sliders, vignette, pose, face, outfit, weapon). Choices go through the game's own menu, so they behave as in the game; outfits you have not unlocked are skipped. With "Hide the game's bars" on, the photo menu is hidden on the upper screen.
- Screenshot button (Photo tab): saves the upper screen without the photo menu as a PNG in Pictures/Screenshots/Tomb Raider I-III.
- Vignette: the remaster has no vignette effect, so the app draws it over the upper screen while photo mode is on.
- Gold Edition (Nexus mod 945): Options → System → Gold Edition installs it from its zip (either package: "No Installer" or the official installer, whose MSI and cabinets are unpacked directly) or from the unpacked folder, chosen in the file browser. The files it replaces are moved to a backup inside the game folder, and "Remove Gold Edition" puts the original game back exactly. Verify/repair on the Steam tab is off while it is installed.
- Gold Edition ships its own game binaries (Challenge Mode Patch 3 build); all lower-screen features (inventory, map, saves, stats, status, photo mode) support that build too. Builds the app does not know still run, with those features switched off.

### Changed
- Options are split into sub-tabs (Display, Controls, Startup, Steam, System); Resume, Exit and the restart notice stay on top. Explanations under settings are smaller and faded.

### Fixed
- Translating changed game binaries on the device (first start after installing a mod or a new game version) crashed when reporting progress.

## [0.3.0] - 2026-12-06

### Fixed
- The lower screen now closes when the app goes to the background (Home or app switcher) and comes back with the game; before, it stayed on the second screen.
- Stats tab: kills, distance, ammo, hits, secrets and health packs now come from the same values the level-end card shows, and distance uses the game's own formula (it was about 15% off, and "kills" showed the pickup count).
- Map: picked-up items disappear, found secrets are marked found, and items that are not in the level (TR1's save crystals) or not spawned yet are no longer shown.

### Changed
- Map: floors are drawn from the level's own floor textures in sepia ink, with contour lines on steps, shaded cliffs and hatching where another floor lies above (diagonal) or below (dots). Pickups show as their in-game sprites, doors, locks and switches as ink symbols, Lara as a white arrow with a view cone, and a compass marks north.
- The game's own font is used throughout the lower screen and launcher (options, Steam, saves, achievements, item names), and the medikit counts use the game's HUD digits.
- Map: doors, locks, puzzle slots and switches are parchment tokens stamped in the map's sepia ink (red closed door, green open door, keyhole, slot, lever); Lara is a plain white arrow; the compass is gone and the map buttons are smaller.
- Lower-screen bars look like the games' own: TR1 bronze health and sea-green air; TR2 and TR3 with their shaded teal-grey frame, red-to-green health, teal-to-green air and TR3's red-to-yellow sprint, measured from the games.
- Panel frames: a metal rim with an inner line, corner ornaments per game and clasps.
- Options are grouped by topic (lower screen, look, controls, startup, Steam, achievements, updates, game files, translation), every lower-screen tab can be switched off, and all buttons share one style.

## [0.2.0] - 2026-12-04

### Upgrading
- This is the first release signed with the project's permanent key, so it cannot install over 0.1.x or self-built copies. Upload your saves to Steam Cloud (Options → Steam → To Steam Cloud) or export them first, uninstall the old app, then install this one. Later releases install as normal updates, also from inside the app (Options → App updates).

### Added
- Optional achievements tab on the lower screen (Options → Achievements → Show the achievements tab). It lists every achievement with its Steam name, description, icon and unlock date, and marks the ones unlocked here that Steam does not have yet.
- Optional Steam achievement sync (Options → Achievements → Send unlocks to my Steam account, off by default). New unlocks are sent to your Steam account while you play; Thor Raider only adds achievements and never removes them. Needs the Steam sign-in.
- Shows you as playing Tomb Raider I-III Remastered on Steam while a game runs, so friends see it and Steam counts the playtime (Options → Steam, on by default).
- Upload saves to Steam Cloud: a "To Steam Cloud" button, and an optional automatic upload a few seconds after the game saves. The cloud file is backed up on the device before each upload, and automatic uploads never overwrite cloud saves that changed on another device.
- In-app updater (Options → App updates): checks the latest GitHub release, downloads its APK and installs it through Android's installer. It checks on app start (can be turned off), and refuses releases signed with a different key, which Android could only install after an uninstall that would delete your saves.

### Changed
- Faster dispatch of indirect calls in translated code: the lookup no longer takes a lock. Threads running at the same time (game, audio, video) no longer contend on it.

## [0.1.1] - 2026-12-03

### Fixed
- Game audio no longer goes silent when the audio output changes while playing, for example when a mirroring app such as Bifrost Link starts capturing, or when headphones or Bluetooth connect. The audio stream now reopens on the new output.

## [0.1.0] - 2026-12-03

First public test release. Requires your own Steam copy of Tomb Raider I-III Remastered at **build 25209630**.

### Game
- Tomb Raider I, II and III Remastered run natively on the AYN Thor. The game's x86-64 binaries are translated to ARM64 on the device (about 80 seconds on first start, cached afterwards).
- OpenGL 3.2 rendering on the Qualcomm GLES driver, audio through AAudio on the top-screen speaker, built-in controls and external controllers through XInput.
- Frame rate choice (60, 120, unlimited), Nintendo, Xbox or PlayStation button prompts, optional skipping of logos and launcher, boot straight into a game.

### Steam
- Sign in with a QR code from the Steam app or with account name, password and Steam Guard. The password is never stored; the sign-in token is encrypted with an Android Keystore key.
- Download the supported build (about 6.2 GB) straight from your Steam library, with resume and verification.
- Import your `savegame.dat` from Steam Cloud, or import and export it as a file. Every replace keeps a backup.

### Lower screen
- Status strip with health, air, TR3 sprint, the equipped weapon with ammo, and one-tap medi packs.
- Inventory with the game's own 3D item models in classic or remastered look, filters for weapons, key items and other items, use, equip, draw and holster.
- Map: a 2D automap of the whole level with stone styling per game, the area Lara can reach highlighted, doors, locks, switches, pickups and nearby secrets, floor up and down, zoom and follow.
- Saves: quick save and quick load to a slot of your choice, a save browser for all slots, loading from the title screen, and the game's own save and load menus.
- Stats for the current level, and all options, also reachable on the top screen with a controller (Back or Guide) when the lower screen is off.
- Themes for I, II and III that follow the running game, including the classic and remastered fonts.

### Known limitations
- Saves are not uploaded back to Steam Cloud yet, and Steam achievements are only recorded locally.
- Only build 25209630 is supported; other builds will not get the lower-screen features.
