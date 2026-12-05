# Windows Photo Mode

Install the Northlight Tideglass package for your client architecture first. To try the Ratchet crowd profile, copy `northlight-quality.ini` into a separate Photo Mode client folder, beside the game executable. Back up any existing file with the same name before replacing it. The profile works with native D3D9 and DXVK.

The profile keeps Quality environment lighting, contact AO, terrain materials, fog and local lights. The game supplies character materials and directional shadows. Northlight moving-caster shadows and their dependent grass shadows are disabled.

The optional launcher selects the larger L3 cache on supported asymmetric-cache CPUs. Copy `x86/northlight-photo-launch.exe` beside `Wow.exe` or `x64/northlight-photo-launch.exe` beside `WowClient64.exe`. Start your Photo Mode server and run the matching command from the client directory.

```text
northlight-photo-launch.exe Wow.exe
northlight-photo-launch.exe WowClient64.exe
```

On symmetric or unsupported CPU layouts the launcher uses the inherited scheduler settings. You can also start the client directly.
