# mod.txt

A mod's `mod.txt` sits in its folder, beside `hsml\`: `<game>\mods\<folder>\mod.txt`. The menu reads it for the
mod's info; the loader (HSML 2.1) reads it before it loads the mod's DLL. Every key is optional. A mod without the
2.1 keys loads and logs as before. Model: `example/mod.txt`.

## Format

- One `key = value` per line. Spaces around both are trimmed.
- A line that starts with `#` is a comment. A line without `=` is ignored.
- The loader matches its keys without case; the menu's keys are written in lower case.
- A UTF-8 byte order mark (as Notepad writes it) is skipped.
- A line longer than 510 characters is skipped with a warning in `hsml.log`.
- A key the loader does not know is left to the menu; a key neither knows is ignored.

## Keys

| Key | Read by | Meaning | Example |
|---|---|---|---|
| `name` | menu | the name in the list and the info. Default: the folder's name | `name = HSML Example` |
| `version` | menu, loader | shown in the info; the loader compares it when another mod `depends` on a version of this one | `version = 2.1.0` |
| `author` | menu | shown in the info | `author = HSML` |
| `about` | menu | the info's text | `about = Logs Link's position every few seconds.` |
| `link` | menu | `<text> \| <address>`, up to 4: the info's Source row; on PC a click or A opens it in the browser (`http://` and `https://` only). Without `\|` the address alone | `link = Source \| https://example.com/source` |
| `url` | menu | the older form: one link, named after its site | `url = https://gamebanana.com/tools/25276` |
| `license` | menu | the info's License row | `license = MIT` |
| `id` | loader | the name other mods use for this one. Default: the folder's name without a leading `_` or `-` (a mod switched off keeps its id). Compared without case | `id = hsml-example` |
| `requires` | loader | `hsml <version>`: the lowest HSML release the mod runs on. Lower: the DLL is not loaded | `requires = hsml 2.1` |
| `depends` | loader | `<id> [<version>]`: that mod must be installed, on, loaded and at least that version; it loads first. Else this mod is skipped. Repeatable | `depends = ragdoll-button 1.2` |
| `optional` | loader | `<id>`: that mod loads first when it is installed and on; nothing happens when it is not. Repeatable | `optional = immersive-camera` |
| `conflicts` | loader | `<id>`: when that mod is installed and on, this mod is skipped. Repeatable | `conflicts = old-camera-mod` |

Images are files, not keys: `banner.png` / `.jpg` / `.jpeg` beside `mod.txt`, then `banner2` to `banner6`, any size;
the info shows them fitted, with arrows when there are several (PC).

The info's Details also show the 2.1 keys: Needs (`requires`, `depends`), Works with (`optional`), Conflicts with
(`conflicts`).

## Versions

- Dotted numbers, compared part by part: `2.10` is newer than `2.9`; missing parts count as 0 (`2.1` = `2.1.0`); a
  leading `v` is allowed.
- A version that can't be read (anything else, or no `version` line) counts as 0.
- In `depends`, the version is the line's last word when it reads as a version. An id whose last word is a number
  (`Mod 2`) needs the version written after it.
- No ranges, only a lowest version.

## Load order

1. Folders under `mods\` with a DLL in `hsml\` (or the old `hookshot\`) are mods. A folder whose name starts with
   `_` or `-` is off.
2. Every `mod.txt` is read before any DLL loads.
3. Mods that may not load are marked with their reason (the table below).
4. The order: dependencies first (`depends` and `optional`), everything else by folder name, compared byte by byte
   (capital letters before small ones). When dependencies change the order, `hsml.log` has a line
   `load order (dependencies first): ...`.
5. A mod that is skipped, whose DLL does not load, or whose `HsmlInit` returns 0 takes every mod that depends on it
   with it.
6. Hook order is not touched: the mod loaded last runs first on a function several mods hook.

A mod that is switched off is no dependency and no conflict. A mod that is on but skipped still counts as a conflict.
Two mods that are on with the same `id`: the second by folder name is skipped. A cycle (a needs b, b needs a), of
`depends` or `optional` lines, skips every mod in it.

## What the log and the menu show

A skipped or failed mod gets a warning or error line in `hsml.log`, a red cross in the menu's list (no text there),
and in its info "Not loaded:" with the reason:

| Case | Reason |
|---|---|
| `requires` too high | `needs HSML 9.0 or newer; this is 2.1.0` |
| `depends`: not there | `needs <id>, which is not installed` |
| `depends`: switched off | `needs <id>, which is switched off` |
| `depends`: too old | `needs <id> 1.2 or newer; the installed one is 1.1` |
| `depends`: no or unreadable version | `needs <id> 1.2 or newer; it has no version line (counted as 0)` / `...; its version "<text>" can't be read (counted as 0)` |
| `depends`: that mod did not load | `needs <id>, which did not load: <its reason>` |
| `conflicts` | `conflicts with <id> (mods\<folder>); remove or switch off one of the two` |
| the same `id` twice | `has the same id (<id>) as the mod in mods\<folder>, which loads instead` |
| a cycle | `is in a dependency cycle: a -> b -> a (each needs the next to load first, so none can)` |
| the DLL does not load | `<dll> did not load (Windows error <n>: <Windows' text>)` |
| `HsmlInit` returned 0 | `<dll> did not start (its HsmlInit returned 0; hsml.log has its lines)` |

A line the loader can't read (`requires` without `hsml <version>`, an empty `id`, `depends` without an id) is a
warning in `hsml.log` and is ignored; the mod loads as if the line were not there.

A crash in `HsmlInit` ends the game: `hsml.log` names the mod, the exception code and the address before it ends.

## Example

```
# mods\Camera Addon\mod.txt
name = Camera Addon
version = 1.0.0
author = someone
about = Adds a preset to Immersive Camera.
link = Source | https://example.com/camera-addon
license = MIT
id = camera-addon
requires = hsml 2.1
depends = Immersive Camera 0.11
conflicts = old-camera-addon
```

`Immersive Camera` is the default id of the folder `mods\Immersive Camera` (an id may hold spaces); `0.11` is the
version, as the line's last word.

## On Switch

The system loads every mod module; HSML loads nothing there, so no key is checked. A Switch mod's info comes from its
`HSML_NX_NAME`, `_VERSION`, `_AUTHOR` and `_ABOUT` defines, and `HSML_NX_META` adds lines in this file's format
(`link`, `url`, `license`, ...). A `requires`, `depends`, `optional` or `conflicts` line there shows as the Needs,
Works with or Conflicts with row of the info, and nothing more: no mod is skipped, no reason is shown.
