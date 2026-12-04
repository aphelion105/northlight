#pragma once
// Edge detection for a polled hotkey: a press is reported once, on the poll where the key goes from up to down.
// Backend-neutral (no OS calls); the Vulkan hosts feed it GetAsyncKeyState results.
struct KeyEdge {
    bool held=false;
    // `down`: the key chord is down now (modifiers and window focus already folded in). True only on the first such poll.
    bool press(bool down){
        const bool pressed=down&&!held;
        held=down;
        return pressed;
    }
};
