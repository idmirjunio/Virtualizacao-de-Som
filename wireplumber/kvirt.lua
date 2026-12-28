-- WirePlumber 0.5. Only enabled definitions in the private user drop-in
-- authorize profile changes. Graph names alone never authorize them.
local base = os.getenv("XDG_CONFIG_HOME")
if not base or base == "" then base = os.getenv("HOME") .. "/.config" end
local path = base .. "/pipewire/pipewire.conf.d/80-kcm-virtualizacao.conf"
local store = State("kvirt-previous-profiles")
local previous = store:load()
local devices = ObjectManager {
  Interest { type = "device", Constraint { "device.api", "=", "alsa", type = "pw" } }
}
local metadata = ImplMetadata("kvirt.policy")
local ready = false
local published = {}
local function identity(dev)
  local props = dev.properties
  local s = props["device.serial"]
  if s and s ~= "" then return "serial:" .. s end
  local p = props["device.bus-path"] or props["device.bus-id"]
  if p and p ~= "" then return "path:" .. p end
end

local function readWanted()
  local conf = Conf(path)
  if conf:open() then return nil end
  local private = conf:get_section_as_json("kcm.virtualizacao")
  local objects = conf:get_section_as_json("context.objects")
  if not private or not objects then conf:close(); return nil end
  local data, nodes = private:parse(), objects:parse()
  conf:close()
  if type(data) ~= "table" or data.version ~= 1 or type(nodes) ~= "table" then return nil end
  local wanted, seen = {}, {}
  for _, obj in ipairs(nodes) do
    local a = obj.args
    if obj.factory ~= "adapter" or not a or a["kvirt.owner"] ~= "kcm_virtualizacao"
       or a["factory.name"] ~= "support.null-audio-sink" or a["node.virtual"] ~= true then return nil end
    local id = a["kvirt.uuid"]
    if type(id) ~= "string" or #id ~= 36 or seen[id] then return nil end
    local prefix = a["media.class"] == "Audio/Sink" and "kvirt.sink."
                or a["media.class"] == "Audio/Source/Virtual" and "kvirt.source."
    if not prefix or a["node.name"] ~= prefix .. id then return nil end
    seen[id] = true
    local keys = (data.bindings or {})[id] or {}
    for _, key in ipairs(keys) do
      if type(key) ~= "string" or not (key:match("^serial:.+") or key:match("^path:.+")) then return nil end
      wanted[key] = true
    end
  end
  return wanted
end

local function publish(dev, key, active, profile)
  if not ready then return end
  local id = dev["bound-id"]
  local value = nil
  if active then
    local ids = {}
    for _, class in ipairs(profile.classes or {}) do
      if type(class) == "table" and (class[1] == "Audio/Source" or class[1] == "Audio/Sink") then
        for i = 3, #class, 2 do
          if class[i] == "card.profile.devices" and type(class[i+1]) == "table" then
            for _, n in ipairs(class[i+1]) do ids[#ids+1] = tostring(n) end
          end
        end
      end
    end
    value = Json.Object { key = key, active = true, interfaces = Json.Array(ids) }:to_string()
  end
  if published[id] ~= value then
    metadata:set(id, "kvirt.lock", value and "Spa:String:JSON" or nil, value)
    published[id] = value
  end
end

local function apply(dev, key, needed)
  local current
  for pod in dev:iterate_params("Profile") do current = pod:parse().properties end
  local target = needed and "pro-audio" or previous[key]
  if not current or not current.name or not target then publish(dev,key,false); return end
  local selected
  for pod in dev:iterate_params("EnumProfile") do
    local p = pod:parse().properties
    if p.name == target and p.available ~= "no" then selected = p; break end
  end
  if not selected then publish(dev,key,false); return end
  if needed and not previous[key] then
    previous[key] = current.name
    if not store:save(previous) then
      previous[key] = nil
      publish(dev,key,false)
      return
    end
  end
  if current.name ~= target then
    publish(dev,key,false)
    dev:set_param("Profile", Pod.Object {
      "Spa:Pod:Object:Param:Profile", "Profile", index = tonumber(selected.index), save = not needed
    })
  elseif needed then
    publish(dev,key,true,current.classes and current or selected)
  else
    publish(dev,key,false)
    previous[key] = nil
    if not store:save(previous) then previous[key] = target end
  end
end

local function refresh()
  local wanted = readWanted()
  local index = {}
  for dev in devices:iterate() do
    local key = identity(dev)
    if key then
      index[key] = index[key] or {}
      table.insert(index[key], dev)
    end
  end
  for key, matches in pairs(index) do
    if wanted and #matches == 1 and (wanted[key] or previous[key]) then
      apply(matches[1],key,wanted[key])
    else
      for _, dev in ipairs(matches) do publish(dev,key,false) end
    end
  end
end

local function check()
  local ok, err = pcall(refresh)
  if not ok then Log.warning("kvirt: " .. tostring(err)) end
  return true
end
local scheduled
local function schedule()
  if scheduled then return end
  scheduled = Core.timeout_add(200, function() scheduled = nil; check(); return false end)
end
devices:connect("object-added", function(_,dev)
  dev:connect("params-changed",function(_,id)
    if id=="Profile" or id=="EnumProfile" then schedule() end
  end)
  schedule()
end)
devices:connect("object-removed", function(_,dev)
  published = {}
  schedule()
end)
metadata:activate(Features.ALL, function(_, err)
  if err then Log.warning("kvirt: " .. tostring(err)); return end
  ready = true
  devices:activate()
  -- Conf is immutable once opened. Reopen after atomic file replacement,
  -- including when the KCM closes immediately after saving.
  kvirtTimer = Core.timeout_add(2000,check)
  schedule()
end)
