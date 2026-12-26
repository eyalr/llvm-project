import statistics as st,collections,csv
for site in ['cell','index']:
 d=collections.defaultdict(list)
 for row in csv.reader(open(site+'.csv')):
  op,x,y=map(int,row)
  d[op].append((x,y,x-y))
 for op,v in d.items():
  a,b,c=zip(*v)
  print(site,op,len(v),'medians',st.median(a),st.median(b),st.median(c),'excess p90 p95 p99',*[sorted(c)[int(len(c)*q)] for q in (.9,.95,.99)],'extra >=64',sum(i>=64 for i in c),'<=-64',sum(i<=-64 for i in c))
