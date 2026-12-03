# FGO Arcade on Steam Deck

Compatibility changes for an existing Fate/Grand Order Arcade 11.51 installation with FGOAC Scooby 1.3.0 and `swit33/fgoa-wine` 0.1.1 at commit `b788b218313adf783cc3367a2d0d07c7c4fcb599`.

The patch updates Scooby’s PowerShell dispatch, preserves database-only startup, and generates the 11.51 AMDaemon settings. It disables Thinca and AimePay to resolve ERROR 0087 and disables cabinet accounting to clear `ALL.Net WAIT (A, BUSY)` in standalone play. ALL.Net authentication and the Aime reader stay enabled. The patch also enables the bundled graphics compatibility layer, sets Mesa options for the 11.51 shaders, and handles Wine's missing window-feedback API in memory.

## Apply the changes

From your game directory, set `support` to the absolute path of this checkout, then run:

```bash
support=/path/to/fgo-arcade-steamdeck
git -C fgoa-wine rev-parse HEAD
git -C fgoa-wine apply --check "$support/patches/fgoa-wine-0.1.1.patch"
git -C fgoa-wine apply "$support/patches/fgoa-wine-0.1.1.patch"
install -Dm755 "$support/compat/fgoa-window-feedback.dll" fgoa-wine/shim/game/fgoa-window-feedback.dll
install -m755 "$support/steam/FGO Arcade Launcher.sh" './FGO Arcade Launcher.sh'
```

Back up local launcher edits before applying the patch. The first command must show the commit listed above. If the applicability check fails, examine the local diff and keep any existing customizations.

The 11.51 game hook checks the original executable hash. The tested original `App/ago.exe` has SHA-256 `852119518ebf1244ead307d1bd7e0ce5ce7a2efcd820136e03810419dd827240`. If the old Linux installer changed the executable's imports, preserve the modified copy and restore your own matching pristine backup. Check both files with `sha256sum` first. The legacy 11.00 executable translation and robust-access patches are unsuitable for this build.

The Linux English installer skips its legacy overlay on 11.51. If it ran before this update, check `App/rom/mst_data/arms_mst_flavor.farc` against your 11.51 resource manifest. A legacy copy can cause a white-screen crash after leaving the title screen. The matching original for the tested build has SHA-256 `7b5e9f426a2ec0f8938594d38a2f02f4e8377a0d026473018f820a0123ef906c`. The legacy installer saves backups under `_en-overlay-backup/`. Preserve the active file before restoring a backup that matches your manifest.

If `ERROR 8404` appears after a crash, check `ss -ltnp 'sport = :30000'` with the game closed. A listener left open by FGO's Wine server can block the cabinet's Location Server. Stop the local server and close Scooby before stopping Wine in the FGO prefix. For the default installation, run `WINEPREFIX="$HOME/.local/share/fgoa-wine/prefix" "$HOME/.local/opt/wine/bin/wineserver" -k`, then reopen the launcher.

## Missing character bodies and hair on Steam Deck

On 11.51, Gilgamesh can appear as a floating face in Formation. On the Deck, the Cloud23333 layer translated the shaders for skeletal and facial animation but left their vertex buffers unbound during instanced point draws. The Wine OpenGL proxy resolves the buffer addresses supplied by the game, binds the input and output ranges for the draw, and restores the game's OpenGL state afterward.

This setup uses the original 11.51 graphics layer in `App/fgoglcompat.dll` (SHA-256 `272d11fd71b36b4169eb522790e72046a7515d318939ed6f38a28100ab42ff07`) and the 64-bit OpenGL DLL from the Wine installation running the game. The commands below assume the default Wine 11.18 location. For the per-game Wine 11.0 setup described below, set `wine_gl` to its matching DLL. With the game closed, run the commands from the game directory after applying the compatibility patch above. If another OpenGL proxy already occupies either link name, back it up first.

```bash
wine_gl="$HOME/.local/opt/wine/lib/wine/x86_64-windows/opengl32.dll"
test -f "$wine_gl" &&
  install -Dm644 "$support/compat/skinning/opengl32.dll" fgoa-wine/shim/game/fgoa-skinning.dll &&
  ln -s "$wine_gl" App/opengl32real.dll &&
  ln -s ../fgoa-wine/shim/game/fgoa-skinning.dll App/opengl32.dll
```

Press **Play** in Scooby. To switch back, close the game and move the `App/opengl32.dll` link out of `App`. The launcher enables this fix when the link points to the supplied skinning DLL. The proxy source and rebuild script are in `compat/skinning/`.

## My Room and Training Ground

In Desktop Mode on the tested Steam Deck OLED, all three waves of **Training Ground → Saber-Rider Training Ground (Katsushika Hokusai) Novice** cleared and the game awarded the quest reward. A subsequent graphics repair restored the walls, bed, plant and lighting in My Room. Archer Gilgamesh’s Enuma Elish played through its dark opening, gold portal, purple star field and red spiral before returning to the battlefield.

Before the background and anti-aliasing changes, with stock 64-bit Wine 11.0 in a dedicated prefix, lower scene and character detail, 1280×720 output and a 90 FPS cap, Training Ground combat averaged **39.02 presented FPS** in wave 1. Full seconds ranged from 33 to 44 FPS. A 25-second wave 2 sample averaged **35.27 FPS**, with full seconds ranging from 31 to 41 FPS. Tamamo's Noble Phantasm animation held 90 FPS for several seconds. With the same Wine and graphics settings, the earlier combat baseline was 24.57 FPS before enabling the proxy's uniform-buffer optimization.

To enable the optimization, add `export FGO_SKIN_RING=1` to `~/.config/fgoa-wine/config.env` and relaunch Scooby. On the tested 11.51 build, the proxy keeps a CPU copy of the game's published animation parameters and periodically compares it with the driver's copy. It uses the driver when it cannot verify a requested range or detects a mismatch. For optional diagnostics, set `FGO_SKIN_RING_TRACE` in the same file with an `export` line and a writable Windows log path. The trace records how often the proxy serves parameters and checks them against the driver. Leave it unset for normal play.

The OpenGL proxy assigns compatible texture units to conflicting samplers and binds the game's light data for both the shader that builds the tile list and the shaders that draw the scene. The shader patch checks tile counts and offsets. It also uses the model-to-clip transform for static scenery with vertex colors. This allows the original bedroom meshes and Gilgamesh’s backdrop to render with their authored textures and vertex colors. The launcher sets `radeonsi_no_infinite_interp=true` for the game process when the proxy is active.

The tested image-quality settings use native 1280×720 output, SMAA Ultra, 8× anisotropic filtering and full-resolution scene textures. Scooby stores these in `App/fgo-launcher.json` as `smaa: 2`, `anisotropy: 8`, `sceneTexture: 0` and `renderScale: 100`. The launch log confirms that all three SMAA passes initialized. An 18-second field sample with Archer Gilgamesh in wave 1 averaged 44.47 presented FPS, with full seconds ranging from 32 to 58. Leave shadow percentage at zero on this Deck. Enabling the full shadow pass caused the compatibility layer to crash when entering My Room.

For the optional per-game Wine 11.0 setup, the tested Deck uses the contents of the signed Arch package's `usr/` directory under `~/.local/opt/fgoa-wine-11.0/`. Its `~/.config/fgoa-wine/config.env` puts `~/.local/opt/fgoa-wine-11.0/bin` first on `PATH`, sets `WINEPREFIX` to `~/.local/share/fgoa-wine/prefix-11.0-deck` and exports `DOTNET_SYSTEM_GLOBALIZATION_USENLS=1` for Scooby. The game’s `App/opengl32real.dll` points to `~/.local/opt/fgoa-wine-11.0/lib/wine/x86_64-windows/opengl32.dll`. The earlier prefix is still available at `~/.local/share/fgoa-wine/prefix`. [Arch Linux Wine 11.0-1 package](https://archive.archlinux.org/packages/w/wine/wine-11.0-1-x86_64.pkg.tar.zst)

Apply the launcher patch and install the proxy as above. If the proxy links already exist, update `fgoa-wine/shim/game/fgoa-skinning.dll` from `$support/compat/skinning/opengl32.dll`. Close the game, then run these commands from its directory with Python 3.14 or later. The shader patcher checks that its input matches the tested 11.51 archive and verifies the contents of all 170 members before writing its output.

```bash
original=backup/steamdeck-11.51/shader.farc.pre-room-training
patched=App/rom/shader.farc.room-training-new
mkdir -p "$(dirname "$original")" &&
  { test -e "$original" || cp -p App/rom/shader.farc "$original"; } &&
  python3 "$support/compat/patch_tiled_lights.py" "$original" "$patched" &&
  mv "$patched" App/rom/shader.farc
```

To restore the earlier shaders, close the game and copy `$original` back to `App/rom/shader.farc`.

## Steam shortcut and controls

In Desktop Mode, open Steam and choose **Games → Add a Non-Steam Game to My Library → Browse**. Select the installed **FGO Arcade Launcher.sh**. Leave Steam's forced compatibility tool disabled so the script can use your existing Wine installation and prefix. The script looks for Wine in `~/.local/opt/wine/bin` before checking the normal path.

The **FGO Arcade - Deck** layout uses Scooby's **XInput** mode. The right trackpad moves the pointer and clicks, L4 also left-clicks, and holding R4 sends Enter to scan the Aime card. To install the layout, copy [FGO Arcade - Deck.vdf](steam/FGO%20Arcade%20-%20Deck.vdf) into the Steam Input config directory for this shortcut, under `~/.local/share/Steam/steamapps/common/Steam Controller Configs/<account>/config/fgo arcade launcher/`. Then look for **FGO Arcade - Deck** in **Controller Settings → Current Layout → Your Layouts**.

Cabinet startup, Aime sign-in, and rendering to the in-game terminal were verified in Desktop Mode on a Steam Deck OLED with Wine 11.18 and Mesa 26.1.2. Scooby’s Play button loaded the skinning proxy. Gilgamesh rendered with hair and armor in Terminal and Formation, and his face stayed visible in all 160 sampled Formation frames. The Steam shortcut opened Scooby in Desktop Mode. The layout file was installed and checked, with controller play in Gaming Mode still to be tested.

On 11.51, **English Text** in Scooby loads the installed language pack through the platform's resource and text modules. If `App/Localization/en-deck/language.json` exists, Play uses that English pack. Otherwise it uses Scooby's selected language. The game reports the active language and translation counts in `logs/fgozh.log`.

The patch and helper files require an existing game installation, Wine prefix, and local cabinet networking. Language packs come from the game installation and Scooby.
