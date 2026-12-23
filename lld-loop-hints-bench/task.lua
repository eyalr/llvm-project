local train=arg[1]
local function inc(x) return x+1 end
local tasks={
 {"arith",function(n) local s=0 for i=1,n do s=(s+i*3)&65535 end return s end},
 {"tables",function(n) local t={} for i=0,255 do t[i]=i+2 end local s=0 for i=1,n do s=s+t[i&255] end return s end},
 {"calls",function(n) local x=0 for i=1,n do x=inc(x) end return x end},
 {"branch",function(n) local s=0 for i=1,n do if i%2==1 then s=s+i else s=s-i end end return s end},
 {"arrays",function(n) local t={} for i=1,127 do t[i]=i end local s=0 for i=1,n do s=s+t[1+i%127] end return s end},
 {"strings",function(n) local s=0 for i=1,n//32 do s=s+#tostring(i) end return s end}}
for k=1,train and 3 or #tasks do local t=os.clock() local z=tasks[k][2](train and 65000 or 1500000) print(tasks[k][1],os.clock()-t,z) end
