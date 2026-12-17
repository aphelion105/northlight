# x64 client identity

x64 world reads find client data by code signatures in
`src/world/world_context_x64_layout.h`. Another `WowClient64.exe` build can
break them silently: world GI, AO and Tideglass inputs switch off while the
renderer keeps running.

Before debugging a missing x64 effect, check `northlight-renderer.log` for
`WORLD context rejected` (with `map=""`) or `CITY context rejected camera=Client`,
and note the exe's PE timestamp.

Before any reverse engineering (disassembly, signature hunting, offset or layout
work), look for a PDB beside `WowClient64.exe` (`WowClient64.pdb` or any `*.pdb`
in the client directory), verify its GUID/age matches the exe, and query it with
`scripts/pdb_query.py <pdb> struct|enum|data|func ...` instead of guesswork.
Source-verified layouts in [x64-client-renderer-reference.md](../../docs/x64-client-renderer-reference.md)
win over the PDB when a PDB type has conflicting layouts (e.g. `CGWorldFrame`,
`CM2Scene`). Findings so far:
[wowclient64-pdb-20261215.md](../../docs/investigations/wowclient64-pdb-20261215.md).
