NORTHLIGHT RENDERER __RELEASE_VERSION__ FOR WINDOWS x64

Extract the archive outside the game folder. Close WoW in the folder you plan
to update and run Install.cmd.
Select the folder containing the AMD64 WowClient64.exe and the 3.3.5a Data
archives. The installer backs up files it replaces and can build the world
cache from the local archives. It shows Your game, Your choices, Review and
Install. Press Enter at Review to apply the changes. Updating keeps your
settings, edited appearance presets and dungeon choices. Use --no-tideglass
to omit the water core. It leaves the game executable unchanged.

Run WowClient64.exe -d3d after installation. The Windows x86 client needs a
separate game folder if you want to keep both architectures installed.

The native D3D9 install includes the Northlight Scene Warm-up add-on. On entering
the world it prepares nearby views behind a loading cover and restores the
camera before showing the scene. Press Escape to cancel the warm-up.

Use Uninstall.cmd to restore the original files. For options, run Install.cmd --help.


WINDOWS BACKEND DETECTION

Install.cmd reports its choice before applying it. An explicit --backend value
takes precedence. An existing Northlight setting is otherwise kept. Without
a setting, the installer recognises a matching DXVK d3d9.dll beside the game,
backs it up and keeps using it as legacy. If the matching bundled DXVK 2 slot
is the only installed DXVK slot, the installer selects DXVK 2.7.1. On a
clean D3D9 folder it selects the packaged DXVK 3.2.

Native and legacy installations need no new bundled DXVK files. An existing
third-party proxy is backed up so uninstall can restore it. Use --backend
legacy to select it explicitly after checking that it supports chaining.

If WTF/Config.wtf selects D3D11 or Vulkan, use the separate x64 add-on or
layer advertised in the release. To explicitly prepare the D3D9 path in
that folder, pass --backend native, dxvk, dxvk2 or legacy and start the game
in D3D9 mode. Keep x86 and x64 D3D9 proxies in separate game folders.
