-- The route server advances only after the client has turned in both directions.
if not NorthlightStressRoute then return end

local frame = CreateFrame("Frame")
local visit, began, phase
local speed = 100 / (tonumber(GetCVar("cameraYawMoveSpeed")) or 180)
local function send(value)
    SendChatMessage(("NorthlightBench:stress:%d:%s"):format(visit, value), "SAY")
end

frame:RegisterEvent("CHAT_MSG_SYSTEM")
frame:SetScript("OnEvent", function(self, _, message)
    local nextVisit = tonumber(message and message:match("^NorthlightStressReady:(%d+)$"))
    if not nextVisit or (visit and nextVisit ~= visit + 1) then return end
    visit, phase = nextVisit, 0
    began = GetTime() + (visit == 0 and 16 or 1.5)
end)

frame:SetScript("OnUpdate", function(self)
    if not began then return end
    local now = GetTime()
    if now < began then return end
    if phase == 0 then
        send("ready")
        began = now + 1.5
    elseif phase == 1 then
        MoveViewLeftStart(speed)
        send("left")
        began = now + 4
    elseif phase == 2 then
        MoveViewLeftStop()
        MoveViewRightStart(speed)
        send("right")
        began = now + 4
    else
        MoveViewRightStop()
        send("depart")
        began = nil
    end
    phase = phase + 1
end)
