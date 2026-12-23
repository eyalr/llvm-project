"""Per-layout median main/candidate and main/copy ratios for the final run."""
from finalreport import data,st
with open("medians.tsv","w") as f:
    print("workload","seed","candidate","copy",sep="\t",file=f)
    for n,by in data.items():
        for seed in sorted(by):
            print(n,seed,*[round(st.median(z),8) for z in zip(*by[seed])],sep="\t",file=f)
