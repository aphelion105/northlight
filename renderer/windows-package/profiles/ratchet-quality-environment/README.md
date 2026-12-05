# Windows Photo Mode

Install the Northlight Tideglass package for your client architecture. The optional launcher works with your existing settings on native D3D9 and DXVK. It changes CPU placement only.

For a new Photo Mode client, copy the supplied `northlight-quality.ini` beside the game executable. It uses full Quality, including Northlight directional, moving-caster and grass shadows and enhanced model materials, and renders every frame.

If you installed an earlier Ratchet crowd profile, edit the existing `[Quality]` section to preserve your other custom settings. Set `Preset=Quality` and `StreamFrameSkip=0`. Remove the old `ShadowProvider=0`, `ActorShadows=0` and `AutoBumpModels=0` overrides so these effects inherit their Quality values. Restart the client.

The optional launcher selects the larger L3 cache on supported asymmetric-cache CPUs. Copy `x86/northlight-photo-launch.exe` beside `Wow.exe` or `x64/northlight-photo-launch.exe` beside `WowClient64.exe`. Start your Photo Mode server and run the matching command from the client directory.

```text
northlight-photo-launch.exe Wow.exe
northlight-photo-launch.exe WowClient64.exe
```

On symmetric or unsupported CPU layouts the launcher uses the inherited scheduler settings. You can also start the client directly.
