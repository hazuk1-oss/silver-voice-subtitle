-- VoiceSubtitle - Japanese voice chatter -> Chinese subtitle overlay for Silver Palace
-- Loads the native core; the core starts overlay.exe once and publishes cues via shared memory.
local TAG = "[VoiceSubtitle] "
local function log(msg) print(TAG .. tostring(msg) .. "\n") end

local function script_dir()
    local ok, info = pcall(function() return debug.getinfo(1, "S") end)
    local src = (ok and info and info.source) or ""
    src = src:gsub("^@", ""):gsub("/", "\\")
    return src:match("^(.*)\\[^\\]+$") or "."
end

local SCRDIR = script_dir()
local MODDIR = SCRDIR:match("^(.*)\\[^\\]+$") or SCRDIR
local DLL = MODDIR .. "\\vsub.dll"
local ok, f = pcall(package.loadlib, DLL, "vsub_start")
if ok and type(f) == "function" then
    local ok2, err = pcall(f)
    log("core start=" .. tostring(ok2) .. " err=" .. tostring(err))
else
    log("WARN core load failed: " .. tostring(f))
end
