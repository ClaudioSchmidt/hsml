HSML 2.1.5 for Linux - mod loader for native Linux builds of the PC ports of Ocarina of Time (Switch 2), game 1.1.1
For a port's own Linux build (an x86-64 program in bin/, e.g. Hookshot v2.3.2's bin/hookshot; glibc 2.35 or newer).
Tested in WSL with a software renderer (Hookshot v2.3.2, Triforce v0.8.3, Longshot v3.2.0): mods load, the menu opens.
The Mod Menu (hsml/libhsml-ui.so) is the same as on Windows: Insert or R3 twice opens it, the mouse and the pad work
it, the keyboard keeps playing the game. Its keyboard and mouse use the port's own input calls: where a port lacks
them hsml.log has a line starting "input:" and the menu stays closed; the mods then run from their settings files. Its open key does not also
open Hookshot's own Insert menu (F1 still does). Without hsml/libhsml-ui.so hsml.log says "no hsml/libhsml-ui.so: mods
run without the shared menu", and a mod's page and menu key do nothing.

INSTALL
1. Extract this zip into the port's folder (the one holding bin/). Gives hsml/libhsml_preload.so, hsml/libhsml.so,
   hsml/libhsml-ui.so, hsml/hsml-start.sh.
2. Extract each mod's Linux zip into the same folder (gives mods/<name>/hsml/<mod>.so).
   A mod with only a Windows build (mods/<name>/hsml/<mod>.dll) may load too, through a fallback with limits:
   hsml.log says "loaded through the PE loader" or why not. HSML_LINUX_DLL=0 in front of the start line turns it off.
3. Start the game with HSML, from a terminal:
     sh /path/to/the/game/hsml/hsml-start.sh
   It is the same as this line, run in the game folder:
     LD_PRELOAD="$PWD/hsml/libhsml_preload.so" ./bin/hookshot
   (Another port: sh hsml/hsml-start.sh bin/<its program>. A game folder whose path has a space in it: use the
   script, it handles that; LD_PRELOAD itself can't.)
4. hsml.log in the game folder lists each mod as "loaded", or why not. The two runs before: hsml/hsml-1.log, -2.log.
   The menu: "layer active" and "input: the port's SDL events and key table hooked". No "layer active": start once
   with VK_LOADER_DEBUG=layer in front of the line above and send the terminal's output.
Started without that line (the port's own launcher, the AppImage's Play button), the game runs without HSML.
Uninstall: delete the folder hsml/ and the mods.

STEAM (the game added as a non-Steam game)
Target: the port's bin/hookshot. Launch options (the full path, without spaces; Steam's own LD_PRELOAD stays):
  LD_PRELOAD="/full/path/to/the/game/hsml/libhsml_preload.so:$LD_PRELOAD" %command%

THE WINDOWS BUILD UNDER PROTON OR WINE (a try, not tested)
Install the PC zip as on Windows, then start hookshot.exe with
  WINEDLLOVERRIDES="mfplat=n,b"
(Steam: Proton forced, launch options WINEDLLOVERRIDES="mfplat=n,b" %command%). hsml.log in the game folder says
whether HSML ran. The menu probably can't draw there; it then never opens and never takes the controller.

LINKS
Page:   https://gamebanana.com/tools/25276
Source: https://github.com/ClaudioSchmidt/hsml (MIT-0, see LICENSE; SDK and example mods for authors)
The menu links Dear ImGui (MIT, LICENSE-imgui-MIT.txt) and stb_image (Sean Barrett, public domain).
