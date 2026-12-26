from direct import *
rows=list(csv.DictReader(open('results/train.csv')))
for name,apps in zip(targets,[['sql_scan','sql_sort','sql_lookup'],['compress'],['json']]):
 for phase in (0,16,32,48):
  matched=[r for r in rows if r['work'] in apps and int(r['requested'])==phase]
  moved=[r for r in matched if r['before']!=r['after']]
  assert all(int(r['after'])%64==phase for r in moved)
  def gm(x):return round(st.geometric_mean(float(r['speed']) for r in x),5) if x else None
  print(name,phase,len(moved),len(matched),gm(matched),gm(moved),*[gm([r for r in matched if int(r['trial'])==j]) for j in (0,1)],*[gm([r for r in moved if r['work']==a]) for a in apps])
