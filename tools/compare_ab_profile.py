#!/usr/bin/env python3
"""Compare sealed AB logs. Refuse unmatched routes or incomplete GPU reports."""
import argparse
import csv
import io
import json
import math
import re
from pathlib import Path

def read(path):
    text=path.read_text(encoding="utf-8",errors="replace")
    results=re.findall(r"^AB_RESULT (.*)$",text,re.M)
    routes=re.findall(r"^AB_ROUTE (.*)$",text,re.M)
    if len(results)!=1 or len(routes)!=1: raise ValueError("Need one complete AB run per log")
    # Match complete records, including the empty trailing error. A dict
    # built from arbitrary key/value matches loses duplicate fields.
    result_match=re.fullmatch(
        r"mode=(?P<mode>record|replay) frames=(?P<frames>[1-9][0-9]*) expected=(?P<expected>[1-9][0-9]*) "
        r"valid=(?P<valid>1) saved=(?P<saved>[01]) cancelled=(?P<cancelled>0) error=",results[0])
    route_match=re.fullmatch(
        r"identity=(?P<identity>[0-9a-f]{16}) frames=(?P<frames>[1-9][0-9]*) context=(?P<context>[!-~]+)",routes[0])
    if not result_match or not route_match:raise ValueError("Invalid or incomplete AB route or result")
    result=result_match.groupdict()
    route=route_match.groupdict()
    if not (route['frames']==result['frames']==result['expected']) or int(route['frames'])>6000:
        raise ValueError("Inconsistent AB frame counts")
    if (result['mode']=='record')!=(result['saved']=='1'):
        raise ValueError("Only a completed AB recording can have saved=1")
    tables={}
    required={"CPU":{"frame","tick","ticks","active","work_ms"},
              "GPU":{"frame","tick","valid","total_ms"}}
    for kind,columns in required.items():
        headers=re.findall(r"^AB_"+kind+r"_COLUMNS (.*)$",text,re.M)
        if len(headers)!=1:raise ValueError("Need one "+kind+" header")
        lines=re.findall(r"^AB_"+kind+r" (.*)$",text,re.M)
        rows=csv.DictReader(io.StringIO(headers[0]+"\n"+"\n".join(lines)))
        # Check before DictReader collapses repeated keys. Minimal and
        # detailed traces share these fields but differ in stage timings.
        names=rows.fieldnames
        if not names or len(set(names))!=len(names) or not columns.issubset(names):
            raise ValueError("Missing or duplicate "+kind+" columns")
        table={}
        for row in rows:
            if None in row or any(v is None for v in row.values()):raise ValueError("Truncated row")
            # Both traces report the unsigned simulation step. CPU ticks
            # count the inputs in one AbFrame, including zero-step frames.
            if not re.fullmatch(r"[0-9]+",row["tick"]):raise ValueError("Invalid simulation step")
            if kind=="CPU" and not re.fullmatch(r"[0-8]",row["ticks"]):raise ValueError("Invalid frame ticks")
            row={k:float(v) for k,v in row.items()}
            if not all(math.isfinite(v) for v in row.values()):raise ValueError("Nonfinite row")
            if any(v<0 for k,v in row.items() if k.endswith("_ms")):raise ValueError("Negative duration")
            if kind=="CPU" and row["active"] not in (0,1):raise ValueError("Invalid active flag")
            if not row["frame"].is_integer():raise ValueError("Invalid frame number")
            n=int(row["frame"])
            if n in table:raise ValueError("Duplicate frame")
            table[n]=row
        tables[kind]=table
    if set(tables['CPU'])!=set(range(1,int(result['frames'])+1)):raise ValueError("Missing CPU frames")
    active={n for n,r in tables['CPU'].items() if r['active']==1}
    if not active or set(tables['GPU'])!=active:raise ValueError("Missing/extra GPU frames")
    for n in active:
        if tables['GPU'][n]['valid']!=1 or tables['GPU'][n]['tick']!=tables['CPU'][n]['tick']:
            raise ValueError("Invalid or unpaired GPU report")
    clocks=re.findall(r"^RUN_STATS build=.*CPU_HZ=(\d+) CPU_OK=(\d+) GPU_HZ=(\d+) GPU_OK=(\d+) EMC_HZ=(\d+) EMC_OK=(\d+)",text,re.M)
    if len(clocks)!=1 or any(clocks[0][i]!='1' for i in (1,3,5)):raise ValueError("Missing valid clocks")
    return dict(result=result,route=route,tables=tables,active=active,clocks=clocks[0])

def stats(values):
    v=sorted(values)
    return dict(mean=sum(v)/len(v),p50=v[math.ceil(.50*len(v))-1],
        p95=v[math.ceil(.95*len(v))-1],p99=v[math.ceil(.99*len(v))-1],maximum=v[-1])

def compare(a,b):
    if a['route']!=b['route'] or a['clocks']!=b['clocks'] or a['active']!=b['active']:
        raise ValueError("Route, clocks or driving windows differ")
    if b['result']['mode']!='replay':raise ValueError("B must verify a replay")
    for n,r in a['tables']['CPU'].items():
        other=b['tables']['CPU'].get(n,{})
        if any(r[k]!=other.get(k) for k in ('tick','ticks','active')):raise ValueError("Frame schedule differs")
    result={'valid':True,'route':a['route'],'clocks':a['clocks'],'paired_frames':len(a['active']),
        'limitation':'Paired timing differences require the build manifests for attribution. Detailed diagnostic barriers perturb GPU scheduling; presentation return is not display scanout.',
        'metrics':{}}
    for table in ('CPU','GPU'):
        for key in next(iter(a['tables'][table].values())):
            if not key.endswith('_ms') or key not in next(iter(b['tables'][table].values())):continue
            av=[a['tables'][table][n][key] for n in sorted(a['active'])]
            bv=[b['tables'][table][n][key] for n in sorted(a['active'])]
            result['metrics'][table+'.'+key]={'A':stats(av),'B':stats(bv),
                'paired_delta_B_minus_A':stats([y-x for x,y in zip(av,bv)])}
    result['worst_gpu_delta_frames']=sorted([
        dict(frame=n,tick=a['tables']['CPU'][n]['tick'],
            A_ms=a['tables']['GPU'][n]['total_ms'],B_ms=b['tables']['GPU'][n]['total_ms'],
            delta_ms=b['tables']['GPU'][n]['total_ms']-a['tables']['GPU'][n]['total_ms'])
        for n in a['active']],key=lambda r:r['delta_ms'],reverse=True)[:20]
    return result

if __name__=='__main__':
    parser=argparse.ArgumentParser();parser.add_argument('a',type=Path);parser.add_argument('b',type=Path);parser.add_argument('--output',type=Path,required=True)
    args=parser.parse_args()
    result=compare(read(args.a),read(args.b))
    args.output.write_text(json.dumps(result,indent=2,ensure_ascii=True)+'\n',encoding='ascii')
    print(json.dumps({'paired_frames':result['paired_frames'],'gpu':result['metrics']['GPU.total_ms']},indent=2))
