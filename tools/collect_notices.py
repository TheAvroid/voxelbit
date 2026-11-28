"""Collect the third-party licence texts the shipped game carries into C:/voxelbit/notices/.

    python tools/collect_notices.py

package.py ships notices/ as third-party-notices/ beside the game. LICENSE section 6 says WHAT is in the game; this
folder is the licences' own texts, which BSD, Apache, MIT and the NVIDIA SDK licences require to travel with the
binaries (2026-11-18, user: "fix all the notice items now" -- Falcor's notice used to be "in this repository", and the
repository is private). Rerun after adding a DLL or an SDK; a source that is missing is reported and skipped, and the
run fails so a gap is not silently shipped.
"""
import os
import shutil
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'notices')
EXT = os.path.join(ROOT, 'engine', 'external')
PACKMAN = os.path.join(EXT, 'falcor', 'external', 'packman')
VCPKG = r'C:/packman-repo/chk/falcor_dependencies/f80dd590-windows-x86_64/share'
USD = r'C:/packman-repo/chk/nv-usd/22.11.nv.0.2.424.27f22922-win64_nopy_release-dev_omniverse/PACKAGE-LICENSES'
HOME = os.path.expanduser('~')

# (file in notices/, source) -- one per component in app/
FILES = [
    ('falcor.md', os.path.join(EXT, 'falcor', 'LICENSE.md')),
    ('physx-flow-blast.md', os.path.join(EXT, 'physx', 'LICENSE.md')),
    ('jolt-physics.txt', os.path.join(EXT, 'jolt', 'LICENSE')),   # (physics.bat's V2_JOLT, 2026-11-26 -- MIT)
    ('cef.txt', os.path.join(EXT, 'cef', 'LICENSE.txt')),
    ('chromium-credits.html', os.path.join(EXT, 'cef', 'CREDITS.html')),
    ('slang.txt', os.path.join(PACKMAN, 'slang', 'LICENSE')),
    ('d3d12-agility-sdk.txt', os.path.join(PACKMAN, 'agility-sdk', 'LICENSE.txt')),
    ('d3d12-agility-sdk-code.txt', os.path.join(PACKMAN, 'agility-sdk', 'LICENSE-CODE.txt')),
    ('nvidia-dlss.txt', os.path.join(PACKMAN, 'dlss', 'LICENSE.txt')),
    ('nvidia-nrd.txt', os.path.join(PACKMAN, 'nrd', 'LICENSE.txt')),
    ('nvidia-nvapi.txt', os.path.join(PACKMAN, 'nvapi', 'License.txt')),
    ('nvidia-texture-tools.txt', os.path.join(PACKMAN, 'nvtt', 'LICENSE.TXT')),
    ('nvidia-texture-tools-information.txt', os.path.join(PACKMAN, 'nvtt', 'license_information.txt')),
    ('nvidia-rtxdi.txt', os.path.join(PACKMAN, 'rtxdi', 'LICENSE.txt')),
    ('nvidia-streamline.txt', os.path.join(HOME, 'Streamline', 'license.txt')),
    ('nvidia-streamline-ngx.txt', os.path.join(HOME, 'Streamline', 'external', 'ngx-sdk', 'license.txt')),
    ('nvidia-streamline-json.txt', os.path.join(HOME, 'Streamline', 'external', 'json', 'LICENSE.MIT')),
    ('nvidia-rtxgi-nrc.md', os.path.join(HOME, 'RTXGI', 'License.md')),
    ('nvidia-rtxgi-sharc.md', os.path.join(HOME, 'RTXGI', 'Libraries', 'Sharc', 'License.md')),
    ('nvidia-rtxgi-ddgi.txt', os.path.join(HOME, 'RTXGI-DDGI', 'License.txt')),
    ('nvidia-cuda-runtime-eula.txt', r'C:/Program Files/NVIDIA GPU Computing Toolkit/CUDA/v13.3/EULA.txt'),
    ('amd-fidelityfx.md', os.path.join(EXT, 'fidelityfx', 'license.md')),
    ('pix-event-runtime.txt', os.path.join(PACKMAN, 'pix', 'ThirdPartyNotices.txt')),
    ('python.txt', os.path.join(PACKMAN, 'python', 'PACKAGE-LICENSES', 'python-LICENSES.txt')),
    ('usd-stack-boost-openexr-tbb.txt', os.path.join(USD, 'nv-usd-LICENSES.txt')),
    ('freeglut.txt', r'C:/packman-repo/chk/freeglut-windows/3.4_1.1/COPYING'),
    ('glfw.md', os.path.join(EXT, 'falcor', 'external', 'glfw', 'LICENSE.md')),
    ('lucide-icons.txt', os.path.join(ROOT, 'engine', 'src', 'ui', 'lucide-LICENSE.txt')),   # (the [Y] panel's tab icons, 2026-11-20)
    ('imgui.txt', os.path.join(EXT, 'falcor', 'external', 'imgui', 'LICENSE.txt')),
    ('fmt.rst', os.path.join(EXT, 'falcor', 'external', 'fmt', 'LICENSE.rst')),
    ('pybind11.txt', os.path.join(EXT, 'falcor', 'external', 'pybind11', 'LICENSE')),
    ('args.txt', os.path.join(EXT, 'falcor', 'external', 'args', 'LICENSE')),
    ('vulkan-headers.txt', os.path.join(EXT, 'falcor', 'external', 'vulkan-headers', 'LICENSE.txt')),
    # DXC 1.7.2207's own texts, fetched from github.com/microsoft/DirectXShaderCompiler at that tag (none on disk)
    ('directx-shader-compiler.txt', os.path.join(ROOT, 'tools', 'notices-src', 'dxc-LICENSE.TXT')),
    ('directx-shader-compiler-third-party.txt', os.path.join(ROOT, 'tools', 'notices-src', 'dxc-ThirdPartyNotices.txt')),
    # Water Surface Wavelets (render/wavelets.h, shaders/Wavelets.cs.slang -- 2026-11-27): a port of Tomas Skrivan's MIT
    # C++ (github.com/lecopivo/WaterSurfaceWavelets @ 69c88a7), its LICENSE kept here
    ('water-surface-wavelets.txt', os.path.join(ROOT, 'tools', 'notices-src', 'water-surface-wavelets-LICENSE.txt')),
]
# vcpkg's own copyright files for everything in Falcor's dependency set (assimp, FreeImage and its codecs, OpenEXR,
# OpenVDB, HDF5, TBB, zlib ...): one file each, the boost-* modules as one (they share the Boost licence).
VCPKG_SKIP = {'opengl', 'glut'}

README = """THIRD-PARTY NOTICES

voxelbit carries software and data by other people. This folder holds the
licences of the software components that ship beside voxelbit.exe, in their
own words, as those licences require. What each component is, and the
credits for the models, sounds, music and map data, are in license.txt
(section 6) beside the game.

  vcpkg/        the libraries Falcor is built with (assimp, FreeImage,
                OpenEXR, OpenVDB, HDF5, TBB, zlib, Boost and others)
  chromium-credits.html   Chromium's own credits, for the web panel (CEF)

The map data shown in the game: Map data (c) OpenStreetMap contributors,
available under the Open Database License (https://opendatacommons.org/licenses/odbl/,
https://www.openstreetmap.org/copyright).
"""


def main():
    if os.path.isdir(OUT):
        shutil.rmtree(OUT)
    os.makedirs(os.path.join(OUT, 'vcpkg'))
    missing = []
    for name, src in FILES:
        if os.path.isfile(src):
            shutil.copyfile(src, os.path.join(OUT, name))
        else:
            missing.append((name, src))
    n = 0
    boost = False
    for pkg in sorted(os.listdir(VCPKG)):
        src = os.path.join(VCPKG, pkg, 'copyright')
        if pkg in VCPKG_SKIP or not os.path.isfile(src):
            continue
        if pkg.startswith('boost'):
            if boost:
                continue
            boost, pkg = True, 'boost'
        shutil.copyfile(src, os.path.join(OUT, 'vcpkg', pkg + '.txt'))
        n += 1
    with open(os.path.join(OUT, 'README.txt'), 'w', encoding='utf-8', newline='\r\n') as f:
        f.write(README)
    print('notices: %d files, %d vcpkg packages -> %s' % (len(FILES) - len(missing), n, OUT))
    for name, src in missing:
        print('  MISSING %s <- %s' % (name, src))
    sys.exit(1 if missing else 0)


if __name__ == '__main__':
    main()
