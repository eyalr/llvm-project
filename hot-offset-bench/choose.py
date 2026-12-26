from direct import *
import json
rows=list(csv.DictReader(open('results/train.csv')))
assert len(rows)==960
profile={}
for name,apps in zip(targets,[['sql_scan','sql_sort','sql_lookup'],['compress'],['json']]):
 scores={}
 for phase in (0,16,32,48):
  data=[r for r in rows if r['work'] in apps and int(r['requested'])==phase]
  g=[st.geometric_mean(float(r['speed']) for r in data if int(r['trial'])==j) for j in (0,1)]
  scores[phase]=min(g)
 best=max(scores,key=scores.get)
 if scores[best]>1.002:profile[name]=best
print(json.dumps(profile))
