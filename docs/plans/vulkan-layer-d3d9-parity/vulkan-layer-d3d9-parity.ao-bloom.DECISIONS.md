# Decisions log: AO and bloom slice

- 1.1: The `GATE evidence=` log line prints `Family` enumerator tokens (e.g. `AoBloom,Sky`), not `familyName` display text, because display names contain commas; `accepted=` keeps display names. Added `familyToken(Family)` (static_assert on table size) used by `parseEvidence` and the log.
- 1.2: `launch_vulkan_layer.ps1` keeps `-Evidence` a switch (bare `-Evidence` still means `1`) and adds a positional `-EvidenceFamily` (default `1`), so `-Evidence AoBloom` works; PowerShell cannot take an optional-value string parameter. The benchmark also records the value as `evidence_family` in the run report.
