#pragma once
// Settings-panel session steps shared by the Vulkan hosts (the native client in renderer.cpp and the x64 Vulkan layer):
// the [Renderer] panel keys of northlight-renderer.ini and the Ctrl+Shift+F10 / F12 polling.
// Include after <windows.h> and settings_overlay.h.
#include <filesystem>
#include "key_edge.h"

namespace NorthlightOverlay {
struct PanelConfig {
    bool enabled=true;      // [Renderer] SettingsOverlay (default on)
    char hotkey[64]={};     // [Renderer] SettingsOverlayKey as UTF-8 (empty: the overlay's default key)
};
inline PanelConfig readPanelConfig(const std::filesystem::path& rendererIni){
    PanelConfig config;
    config.enabled=GetPrivateProfileIntW(L"Renderer",L"SettingsOverlay",1,rendererIni.c_str())!=0;
    wchar_t key[64]={};
    if(GetPrivateProfileStringW(L"Renderer",L"SettingsOverlayKey",L"",key,64,rendererIni.c_str()))
        WideCharToMultiByte(CP_UTF8,0,key,-1,config.hotkey,sizeof config.hotkey,nullptr,nullptr);
    return config;
}
inline bool keyDown(int key){return (GetAsyncKeyState(key)&0x8000)!=0;}
// Ctrl and Shift held, Alt not: the chord every Northlight debug key uses.
inline bool chordModifiersDown(){return keyDown(VK_CONTROL)&&keyDown(VK_SHIFT)&&!keyDown(VK_MENU);}
// Ctrl+Shift+F10, once per press: the panel's window hook owns the key when it works (overlay may be null),
// otherwise `edge` polls it. Returns whether the key was pressed.
inline bool masterHotkeyPressed(Overlay* overlay,KeyEdge& edge,bool foreground,bool modifiers){
    bool pressed=false;
    if(overlay&&overlay->masterHotkey(foreground,pressed)){
        edge.held=false;
        return pressed;
    }
    return edge.press(foreground&&modifiers&&keyDown(VK_F10));
}
}
