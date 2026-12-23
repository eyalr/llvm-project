import collections
for f in ['sql','lua','py']:
 x=collections.defaultdict(collections.Counter)
 for l in open(f+'.prof'):
  i,j,n=map(int,l.split());x[i][j]=n
 rows=[]
 for i,c in x.items():
  j,n=c.most_common(1)[0]
  rows.append((n,i,j,round(n/sum(c.values()),4)))
 print(f,sum(sum(c.values())for c in x.values()),sorted(rows,reverse=True)[:9])
