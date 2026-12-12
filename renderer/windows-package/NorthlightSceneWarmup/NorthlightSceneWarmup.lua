local delay, deadline = 3.5, 10.0
local steps, stepSeconds, settleSeconds = 72, 0.036, 0.65
local degrees = 360 / steps
local cover = CreateFrame("Frame", "NorthlightSceneWarmupScreen", nil)
cover:SetAllPoints(UIParent)
cover:SetFrameStrata("TOOLTIP")
cover:EnableMouse(true)
cover:Hide()

local background = cover:CreateTexture(nil, "BACKGROUND")
background:SetAllPoints(cover)
background:SetTexture(0, 0, 0, 1)
local title = cover:CreateFontString(nil, "OVERLAY", "GameFontNormalLarge")
title:SetPoint("CENTER", cover, "CENTER", 0, 10)
title:SetText("Preparing scene")
local progress = CreateFrame("StatusBar", nil, cover)
progress:SetWidth(200)
progress:SetHeight(3)
progress:SetPoint("TOP", title, "BOTTOM", 0, -12)
progress:SetStatusBarTexture("Interface\\TargetingFrame\\UI-StatusBar")
progress:SetStatusBarColor(0.78, 0.69, 0.48)
progress:SetMinMaxValues(0, steps)

local start, phaseAt, frameCount, step, phase, result
local events = CreateFrame("Frame")
local function canRotate()
    return type(FlipCameraYaw) == "function" and UnitExists("player")
        and not UnitAffectingCombat("player")
        and not (IsMouselooking and IsMouselooking())
        and not (UnitOnTaxi and UnitOnTaxi("player"))
        and not (UnitInVehicle and UnitInVehicle("player"))
        and not (CinematicFrame and CinematicFrame:IsShown())
end

local function finish(outcome)
    cover:SetScript("OnUpdate", nil)
    cover:EnableKeyboard(false)
    cover:Hide()
    phase = nil
    NorthlightSceneWarmupState = outcome
end

local function restore(outcome)
    if phase == "restoring" then return end
    if step and step > 0 and step < steps then
        local restored = pcall(FlipCameraYaw, -step * degrees)
        if not restored then outcome = "restore-failed" end
    end
    phase, result = "restoring", outcome
    NorthlightSceneWarmupState = phase
    phaseAt, frameCount = GetTime(), 0
end

local function update()
    local now = GetTime()
    frameCount = frameCount + 1
    if phase == "restoring" then
        if frameCount >= 3 and now - phaseAt >= settleSeconds then finish(result) end
        return
    end
    if now - start >= deadline or not canRotate() then
        restore("cancelled")
        return
    end
    if phase == "waiting" then
        if frameCount < 3 or now - start < delay then return end
        phase, phaseAt = "sweeping", now - stepSeconds
        NorthlightSceneWarmupState = phase
        frameCount = 2
    end
    if frameCount < 2 or now - phaseAt < stepSeconds then return end
    if not pcall(FlipCameraYaw, degrees) then
        restore("unsupported")
        return
    end
    step, phaseAt, frameCount = step + 1, now, 0
    progress:SetValue(step)
    if step == steps then restore("ready") end
end

cover:SetScript("OnKeyDown", function(_, key)
    if key == "ESCAPE" and phase then restore("cancelled") end
end)

events:RegisterEvent("PLAYER_ENTERING_WORLD")
events:RegisterEvent("PLAYER_LEAVING_WORLD")
events:RegisterEvent("PLAYER_LOGOUT")
events:RegisterEvent("PLAYER_REGEN_DISABLED")
events:RegisterEvent("CINEMATIC_START")
events:SetScript("OnEvent", function(self, event)
    if event == "PLAYER_ENTERING_WORLD" then
        self:UnregisterEvent(event)
        local api = strlower(GetCVar("gxApi") or "")
        local supported = api == "" or api == "d3d9" or api == "d3d9ex" or api == "vulkan"
        if not supported or not canRotate() then
            NorthlightSceneWarmupState = "skipped"
            return
        end
        NorthlightSceneWarmupState = "preparing"
        start, step, frameCount, phase = GetTime(), 0, 0, "waiting"
        progress:SetValue(0)
        cover:Show()
        cover:EnableKeyboard(true)
        cover:SetScript("OnUpdate", update)
    elseif phase then
        restore("cancelled")
        if event == "PLAYER_LEAVING_WORLD" or event == "PLAYER_LOGOUT" then
            finish(result)
        end
    end
end)
