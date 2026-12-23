-- Normalize actual source text before case-insensitive literal searches.
local f=assert(io.open("sqlite.c","rb"))
local src=f:read("a")
f:close()
local function count(s,needle)
  local pos,n=1,0
  while true do
    local a,b=s:find(needle,pos,true)
    if not a then return n end
    pos,n=b+1,n+1
  end
end
local t=os.clock()
local doc=src:lower()
local hits=count(doc,"select")+count(doc,"pragma")
print("search",os.clock()-t,hits)
local s=src:sub(1,4096)
for _,op in ipairs({"lower","upper","reverse"}) do
  local func=string[op]
  local x=0
  t=os.clock()
  for k=1,1536 do x=x+func(s):byte(k) end
  print(op,os.clock()-t,x)
end
