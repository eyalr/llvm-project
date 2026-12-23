local s=string.rep('Red,Yellow,Blue,01234\n',128)
local a={}
for i=1,64 do a[i]=i*3 end
local tasks={
 {"lower",function() return string.lower(s) end,2500},
 {"upper",function() return string.upper(s) end,2500},
 {"reverse",function() return string.reverse(s) end,2500},
 {"pack",function() return table.pack(table.unpack(a)) end,12000},
 {"unpack",function() return table.unpack(a) end,40000}}
for i,x in ipairs(tasks) do
 local start=os.clock()
 local v
 for k=1,x[3] do v=x[2]() end
 local t=os.clock()-start
 if type(v)=='table' then v=table.concat(v,',') end
 if type(v)=='string' then v=#v..':'..string.byte(v,1) end
 print(x[1],t,v)
end
