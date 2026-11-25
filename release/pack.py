r"""Pack the HSML release: release/hsml-v<HSML_RELEASE>.zip (run after sh build.sh). Extracted into the game folder:
  hsml\hsml.dll      the loader core
  hsml\hsml-ui.dll   the shared in-game menu (ui/)
  <proxy>.dll         each proxy wherever loader/proxies.txt puts it (game folder and bin\)
  README.txt          release/README.txt (install, controls, links)
  LICENSE, LICENSE-imgui-MIT.txt (hsml-ui.dll links Dear ImGui)
2.0.2: no source in the zip; it is on GitHub (https://github.com/ClaudioSchmidt/hsml, tag v<version>).
"""
import os, re, zipfile
root = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
ver = re.search(r'#define HSML_RELEASE "([^"]+)"', open(os.path.join(root, 'loader', 'core.cpp')).read()).group(1)
out = os.path.join(root, 'release', f'hsml-v{ver}.zip')
files = {'hsml/hsml.dll': 'out/hsml.dll', 'hsml/hsml-ui.dll': 'out/hsml-ui.dll', 'README.txt': 'release/README.txt',
         'LICENSE': 'LICENSE', 'LICENSE-imgui-MIT.txt': 'vendor/imgui/LICENSE.txt'}
for line in open(os.path.join(root, 'loader', 'proxies.txt')):
    f = line.split('#')[0].split()
    for p in f[1:]:
        files[f'{f[0]}.dll' if p == '.' else f'{p}/{f[0]}.dll'] = f'out/{f[0]}.dll'
assert ver in open(os.path.join(root, 'release', 'README.txt'), encoding='utf-8').read(), 'release/README.txt: other version'
with zipfile.ZipFile(out, 'w', zipfile.ZIP_DEFLATED) as z:
    for arc, s in files.items():
        z.write(os.path.join(root, s), arc)
print(out, os.path.getsize(out), 'bytes')
for arc in sorted(files):
    print(' ', arc)
