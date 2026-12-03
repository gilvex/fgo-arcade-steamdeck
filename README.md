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

## Steam shortcut and controls

In Desktop Mode, open Steam and choose **Games → Add a Non-Steam Game to My Library → Browse**. Select the installed **FGO Arcade Launcher.sh**. Leave Steam's forced compatibility tool disabled so the script can use your existing Wine installation and prefix. The script looks for Wine in `~/.local/opt/wine/bin` before checking the normal path.

The **FGO Arcade - Deck** layout uses Scooby's **XInput** mode. The right trackpad moves the pointer and clicks, L4 also left-clicks, and holding R4 sends Enter to scan the Aime card. To install the layout, copy [FGO Arcade - Deck.vdf](steam/FGO%20Arcade%20-%20Deck.vdf) into the Steam Input config directory for this shortcut, under `~/.local/share/Steam/steamapps/common/Steam Controller Configs/<account>/config/fgo arcade launcher/`. Then look for **FGO Arcade - Deck** in **Controller Settings → Current Layout → Your Layouts**.

Cabinet startup, Aime sign-in, and rendering to the in-game terminal were verified in Desktop Mode on a Steam Deck OLED with Wine 11.18 and Mesa 26.1.2. The Steam shortcut opened Scooby in Desktop Mode. The layout file was installed and checked, with controller play in Gaming Mode still to be tested.

The patch and helper files require an existing game installation, Wine prefix, and local cabinet networking. English resource and executable translations are separate from this compatibility patch.
