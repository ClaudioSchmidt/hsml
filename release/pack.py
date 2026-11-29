r"""Pack the HSML release: two zips, one per platform (2.1.0: a player installs one platform).
  python release/pack.py [pc|switch|all|linux]   (default all: pc and switch; linux only when named)

  pc      release/v<V>/hsml-windows-v<V>.zip    after: sh build.sh                (out/)
  switch  release/v<V>/hsml-mod-menu-switch-v<V>.zip after: sh switch/host/build.sh    (out/switch/HSML/exefs/subsdk3)
  linux   release/v<V>/hsml-linux-v<V>.zip    after: sh build.sh linux          (out/linux/; on Linux or in WSL)

<V> is HSML_RELEASE in loader/core.cpp; the Switch module's HSML_RELEASE (switch/host/main.cpp) and release/texts/README.txt
must say the same. Every built file must exist and be newer than the newest of its sources, else the script stops and
names the build to run.

PC zip, extracted into the port's root folder:
  hsml\hsml.dll      the loader core
  hsml\hsml-ui.dll   the shared in-game menu (ui/)
  <proxy>.dll         each proxy wherever loader/proxies.txt puts it (game folder and bin\)
  README.txt          release/texts/README.txt (install, controls, links)
  LICENSE, LICENSE-imgui-MIT.txt (hsml-ui.dll links Dear ImGui)
Switch zip: the folder HSML goes into the game's mod folder, beside the mods' folders:
  HSML\exefs\subsdk3  the HSML module (switch/host/)
  README.txt          the same release/texts/README.txt
  LICENSE (HSML, MIT-0), LICENSE-imgui-MIT.txt (Dear ImGui is compiled in), LICENSE-fast-travel-MIT.txt (the menu's
  screen path, switch/modmenu_nx.inc), LICENSE-exlaunch-GPL-2.0.txt (the module is built with exlaunch, GPL-2.0: the
  mods' Switch zips carry the same text as their LICENSE; README.txt names where the module's full source is)
2.0.2: no source in the zips; it is on GitHub (https://github.com/ClaudioSchmidt/hsml, tag v<version>).
Linux zip (2.1: not released before a run on Linux), extracted into the port's folder (the one holding bin/):
  hsml/libhsml_preload.so  stage 0, started through LD_PRELOAD (loader/linux/preload.c)
  hsml/libhsml.so          the loader core (loader/core.cpp)
  hsml/hsml-start.sh       the launcher line as a script
  hsml/libhsml-ui.so       the shared in-game menu (ui/ui_vk.cpp + ui/ui_linux.cpp; 2.1 Phase 7c: checked offline, not
                           yet run in a game)
  README.txt               release/texts/README-linux.txt (its own: release/texts/README.txt stays the PC and Switch zips')
  LICENSE, LICENSE-imgui-MIT.txt (libhsml-ui.so links Dear ImGui; its image decoder, stb_image, is public domain)
"""
import os, re, sys, zipfile
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))


def read(rel):
    return open(os.path.join(root, rel), encoding='utf-8').read()


ver = re.search(r'#define HSML_RELEASE "([^"]+)"', read('loader/core.cpp')).group(1)
CODE = ('.cpp', '.hpp', '.h', '.inc', '.S', '.def')


def code(folder):
    """The source files directly in a folder (no sub folders: switch/host is listed by name)."""
    d = os.path.join(root, folder)
    return [folder + '/' + f for f in sorted(os.listdir(d)) if f.endswith(CODE)]


# each built file: the build that makes it, and the sources it is made from (as that build copies or compiles them)
PC_SRC = code('loader') + ['loader/proxies.txt', 'hsml.h']
UI_SRC = code('ui') + code('sdk') + code('loader') + ['hsml.h']
NX_SRC = ['switch/host/main.cpp', 'switch/host/build.sh', 'switch/hsml_nx.h', 'switch/nx_fs.hpp', 'switch/nx_imconfig.h',
          'switch/modmenu_nx.inc', 'ui/menu.cpp', 'ui/menu.hpp', 'ui/ui_paint.cpp', 'ui/ui_paint.hpp',
          'sdk/hsml_kit.hpp', 'hsml.h']


def fresh(built, sources, build):
    p = os.path.join(root, built)
    if not os.path.exists(p):
        sys.exit(f'{built} is missing: run {build}')
    newest = max(sources, key=lambda s: os.path.getmtime(os.path.join(root, s)))
    if os.path.getmtime(p) < os.path.getmtime(os.path.join(root, newest)):
        sys.exit(f'{built} is older than {newest}: run {build}')


def licences(files):
    files.update({'LICENSE': 'LICENSE', 'LICENSE-imgui-MIT.txt': 'vendor/imgui/LICENSE.txt'})


def pc():
    files = {'hsml/hsml.dll': 'out/hsml.dll', 'hsml/hsml-ui.dll': 'out/hsml-ui.dll', 'README.txt': 'release/texts/README.txt'}
    licences(files)
    for line in open(os.path.join(root, 'loader', 'proxies.txt')):
        f = line.split('#')[0].split()
        for p in f[1:]:
            files[f'{f[0]}.dll' if p == '.' else f'{p}/{f[0]}.dll'] = f'out/{f[0]}.dll'
    for s in sorted(set(files.values())):
        if s.startswith('out/'):
            fresh(s, UI_SRC if s == 'out/hsml-ui.dll' else PC_SRC, 'sh build.sh')
    return f'hsml-windows-v{ver}.zip', files


def switch():
    nx = re.search(r'#define HSML_RELEASE "([^"]+)"', read('switch/host/main.cpp')).group(1)
    if nx != ver:
        sys.exit(f'switch/host/main.cpp: HSML_RELEASE "{nx}", loader/core.cpp: "{ver}": make them the same')
    files = {'HSML/exefs/subsdk3': 'out/switch/HSML/exefs/subsdk3', 'README.txt': 'release/texts/README.txt',
             'LICENSE-fast-travel-MIT.txt': 'switch/LICENSE-fast-travel-MIT.txt',
             'LICENSE-exlaunch-GPL-2.0.txt': 'vendor/exlaunch/LICENSE'}
    licences(files)
    fresh('out/switch/HSML/exefs/subsdk3', NX_SRC, 'sh switch/host/build.sh')
    return f'hsml-mod-menu-switch-v{ver}.zip', files


LX_SRC = PC_SRC + code('loader/linux') + ['loader/linux/hsml-start.sh', 'loader/linux/preload.c']
LX_UI_SRC = UI_SRC + code('loader/linux') + ['vendor/stb_image.h']


def linux():
    if ver not in read('release/texts/README-linux.txt'):
        sys.exit(f'release/texts/README-linux.txt does not name {ver}')
    files = {'hsml/libhsml_preload.so': 'out/linux/hsml/libhsml_preload.so', 'hsml/libhsml.so': 'out/linux/hsml/libhsml.so',
             'hsml/hsml-start.sh': 'out/linux/hsml/hsml-start.sh', 'hsml/libhsml-ui.so': 'out/linux/hsml/libhsml-ui.so',
             'README.txt': 'release/texts/README-linux.txt'}
    licences(files)
    for s in ('out/linux/hsml/libhsml_preload.so', 'out/linux/hsml/libhsml.so', 'out/linux/hsml/hsml-start.sh'):
        fresh(s, LX_SRC, 'sh build.sh linux (on Linux or in WSL)')
    fresh('out/linux/hsml/libhsml-ui.so', LX_UI_SRC, 'sh build.sh linux (on Linux or in WSL)')
    return f'hsml-linux-v{ver}.zip', files


def release_dir(name):
    """release/v<V>/ for a zip named ...-v<V>.zip: the current version's folder (what goes on GameBanana). A version
    folder of an older version moves to release/old/ when a newer one is packed (2026-11-27: release/ sorted into
    v<V>/, old/, texts/, gamebanana/)"""
    ver = re.search(r'-v(\d+\.\d+\.\d+)\.zip$', name).group(1)
    rel = os.path.join(root, 'release')
    for d in os.listdir(rel):
        if re.fullmatch(r'v\d+\.\d+\.\d+', d) and d != 'v' + ver and os.path.isdir(os.path.join(rel, d)):
            os.makedirs(os.path.join(rel, 'old'), exist_ok=True)
            os.replace(os.path.join(rel, d), os.path.join(rel, 'old', d))
            print('release/%s -> release/old/%s' % (d, d))
    out = os.path.join(rel, 'v' + ver)
    os.makedirs(out, exist_ok=True)
    return out


def pack(name, files):
    for s in files.values():
        if not os.path.exists(os.path.join(root, s)):
            sys.exit(f'{s} is missing (vendor/: see the Build section of README.md)')
    out = os.path.join(release_dir(name), name)
    with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
        for arc, s in files.items():
            if arc.endswith(('.so', '.sh')):   # (Linux: kept executable, as unzip and file managers read the mode)
                zi = zipfile.ZipInfo.from_file(os.path.join(root, s), arc)
                zi.external_attr = (0o100755 << 16)
                zi.compress_type = zipfile.ZIP_DEFLATED
                with open(os.path.join(root, s), 'rb') as f:
                    z.writestr(zi, f.read())
                continue
            z.write(os.path.join(root, s), arc)
    print(out, os.path.getsize(out), 'bytes,', len(files), 'files')
    for arc in sorted(files):
        print(' ', arc)


if __name__ == '__main__':
    if ver not in read('release/texts/README.txt'):
        sys.exit(f'release/texts/README.txt does not name {ver}')
    what = sys.argv[1] if len(sys.argv) > 1 else 'all'
    if what not in ('pc', 'switch', 'all', 'linux'):
        sys.exit(__doc__)
    for t in (['pc', 'switch'] if what == 'all' else [what]):
        pack(*{'pc': pc, 'switch': switch, 'linux': linux}[t]())
