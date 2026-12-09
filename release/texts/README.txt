HSML 2.1.5 - mod loader (PC) and shared Mod Menu (PC and Switch emulator) for Ocarina of Time (Switch 2), game 1.1.1
PC ports: Hookshot, Longshot, Triforce, ReLink, ReKarina (Windows; Linux has its own zip). Switch: tested in the emulators
Fritchii v6.5 and Lichii build-410 only.
Install the zip of your platform once; mods that need HSML say so.

PC INSTALL (Windows)
1. Find your port's game folder:
   Hookshot, ReLink, Longshot 3.x ... the folder that holds bin\
   Triforce ......................... the folder that holds Triforce.exe
   ReKarina ......................... game\ (holds Rekarina.exe)
   Longshot 4.x (launcher) .......... Launcher > Versions > open your version's folder > builds\ > the one folder
                                      in it (holds longshot-game.exe)
2. Extract this zip there. Then extract each mod into the same folder (its files go to mods\<mod name>\).
3. Start the game.
   Longshot 4.x: start it with Longshot.exe in the version's folder (a desktop shortcut helps). The launcher's
   Play button starts the game without mods. A new Longshot version has a new folder: install again.
4. hsml.log in the game folder lists each mod as "loaded", or says why not. No hsml.log: HSML is in the wrong folder.
Update: extract over the old version. From 1.2 or older: first delete dbghelp.dll and winmm.dll (game folder and bin\).
Uninstall: delete mfplat.dll (game folder and bin\), dwmapi.dll, the folder hsml\ and the mods.

SWITCH (EMULATOR) INSTALL
1. Copy the Switch zip's folder HSML (it holds exefs\subsdk3) into the game's mod folder
   (fritchii: %APPDATA%\fritchii\load\0400486024DEC000\).
2. Enable HSML once in the game's Add-Ons list (a new mod folder starts disabled).
3. Each mod goes in its own folder beside HSML.
If a mod's log says "no Mod Menu: HSML not installed", or a mod is missing: another mod folder uses subsdk3 too.
Rename HSML\exefs\subsdk3 to a slot no other folder uses (subsdk0 to subsdk9, e.g. subsdk5).
Uninstall: delete the folder HSML.

CONTROLS
R3 twice or Insert (PC) .... open / close the menu (change it: HSML Settings > Controls)
R / L, Page Down / Up ...... next / previous mod
A or double click .......... the mod's settings
B or Esc ................... back
Minus or F2 ................ mod list at the side or in the top line
Title bar arrow (PC) ....... fold the menu to its bar
Title bar X ................ close the menu
Touch (Switch) ............. works the menu; drag its title bar to move it, its right or bottom edge to resize
Log: HSML Settings > Show log. A mod that did not load has a red cross; its info says why.
Turn a mod off (PC): untick Enabled in its info, or rename its folder to start with _

LINKS
Page:   https://gamebanana.com/tools/25276
Source: https://github.com/ClaudioSchmidt/hsml (MIT-0, see LICENSE; SDK and example mods for authors)
Switch module: built with exlaunch (https://github.com/shadowninja108/exlaunch, commit f9f4b0d; GPL-2.0, see
  LICENSE-exlaunch-GPL-2.0.txt). Its full source: https://github.com/ClaudioSchmidt/hsml, tag v2.1.5 (switch/host/).
