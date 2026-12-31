import csv,sys,string
from pathlib import Path
def analyze(path):
    with path.open(encoding="utf-8-sig",errors="replace",newline="") as src:
        reader=csv.DictReader(src)
        if "used_mAh" in (reader.fieldnames or []):
            groups=[]
            bad=0
            group=None
            for row in reader:
                try:
                    event=row["event"]
                    t,lit,ms=[int(row[k]) for k in ("elapsed_s","screen_s","covered_ms")]
                    used=float(row["used_mAh"])
                    if event not in ("start","sample","removed","stop") or not (0<=lit<=t and 0<=ms<=t*1000+5000 and 0<=used<1e7): raise ValueError
                except (KeyError,TypeError,ValueError):
                    bad+=1
                    continue
                if group is None or event=="start" or t<group[-1][0] or ms<group[-1][2] or used<group[-1][3]:
                    group=[]
                    groups.append(group)
                group.append((t,lit,ms,used,event,row.get("current_mA","")))
                if event in ("stop","removed"): group=None
            print(path,"放电记录",len(groups),"异常行",bad)
            for i,g in enumerate(groups,1):
                t,lit,ms,used,event,ma=g[-1]
                avg=f"{used*3600000/ms:.1f} mA" if ms else "--"
                end="已结束" if event in ("stop","removed") else "截至最后写入"
                print(f"第{i}段 {end}  运行 {t} 秒  亮屏 {lit} 秒  有效采样 {ms/1000:.1f} 秒  累计耗电 {used:.2f} mAh  平均电流 {avg}")
                if ms:
                    print(f"  采样覆盖 {min(100,ms/max(1,t*10)):.1f}%")
                gap=t*1000-ms
                if gap>6000:
                    previous=g[-2] if len(g)>1 else g[-1]
                    if (event=="stop" and ma and ma.isdigit() and int(ma)>10 and
                        gap<=8500 and previous[0]*1000-previous[2]<=2500 and
                        t-previous[0]<=16):
                        print(f"  末段约 {gap/1000:.1f} 秒未计入，可能是插线确认时间")
                    else:
                        print(f"  缺测约 {gap/1000:.1f} 秒，缺失时段未计入耗电")
            return groups
    print("旧日志没有电流，只可参考时间。")
    return legacy(path)
def legacy(path):
    groups=[]
    current=None
    bad=0
    with path.open(encoding="utf-8-sig",errors="replace",newline="") as src:
        for r in csv.DictReader(src):
            try:
                event=r["event"]
                t,lit,p=map(int,(r["elapsed_s"],r["screen_s"],r["percent"]))
                if event not in ("start","sample","stop","removed","plug") or not(0<=lit<=t and 0<=p<=100): raise ValueError()
            except (ValueError,KeyError,TypeError):
                bad+=1
                current=None
                continue
            if event=="start" or (current and t<current[-1][0]):
                current=[]
                groups.append(current)
            if current is None:
                current=[]
                groups.append(current)
            current.append((t,lit,p,event))
            if event not in ("start","sample"): current=None
    print(path,"有效片段",len(groups),"异常行",bad)
    for i,g in enumerate(groups,1):
        t,screen,p,end=g[-1]
        delta=g[0][2]-p
        span=t-g[0][0]
        print(f"第{i}段 记录至 {t//3600}:{t//60%60:02}:{t%60:02}  亮屏 {screen//60} 分钟  电量 {g[0][2]}% → {p}%  "+("未记录结束，仅代表已观察时长" if end in ("start","sample") else "已结束"))
    return groups
def readable(p):
    try: return p.is_file()
    except OSError: return False
if __name__=="__main__":
    paths=[Path(a) for a in sys.argv[1:]] or [p for x in string.ascii_uppercase for p in [Path(x+":/bike/power_v2.csv"),Path(x+":/bike/battery.csv")] if readable(p)]
    if not paths: print("请用读卡器连接 SD 卡，或把 power_v2.csv 拖到 Battery-Report.cmd 上。")
    for path in paths: analyze(path)
