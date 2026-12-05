# Decisions log: AO and bloom slice

- 1.1: The `GATE evidence=` log line prints `Family` enumerator tokens (e.g. `AoBloom,Sky`), not `familyName` display text, because display names contain commas; `accepted=` keeps display names. Added `familyToken(Family)` (static_assert on table size) used by `parseEvidence` and the log.
