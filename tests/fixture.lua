-- Real WirePlumber Conf, State, Pod and Json. No audio connection.
local function device(s,id,profile)
  local d = {properties={["device.serial"]=s}, ["bound-id"]=id, profile=profile, changes=0}
  function d:iterate_params(id)
    local all = {
      {index=1,name="HiFi"}, {index=2,name="pro-audio",classes={1,{"Audio/Source",1,"card.profile.devices",{8}}}}
    }
    if self.unsupported then all[2]=nil end
    local i=0
    return function()
      i=i+1
      local p=all[i]
      if id=="Profile" then p=i==1 and all[self.profile] or nil end
      if p then return {parse=function() return {properties=p} end} end
    end
  end
  function d:set_param(id,pod)
    assert(id=="Profile")
    self.profile=pod:parse().properties.index
    self.changes=self.changes+1
  end
  return d
end
local a=device("A",1,step==0 and 1 or 2)
local b=device("B",2,(step==1 or step==2) and 2 or 1)
local other=device("C",3,1)
local list={a,b,other}
if step==1 then list={a,other} end
local manager={connect=function() end,activate=function() end}
function manager:iterate()
  local i=0
  return function() i=i+1; return list[i] end
end
local states={}
local ObjectManager=function(_) return manager end
local ImplMetadata=function(_)
  return { activate=function(_,_,cb) cb(nil,nil) end,
    set=function(_,id,key,ty,val) states[id]=val and Json.Raw(val):parse() end }
end
local Core={timeout_add=function() return true end}
