"""Score the frozen clear-water solver on the publisher's pooled station-depth observations.
Usage: python score_water.py Dataset.docx model-front.csv model-arrivals.csv scores.json
"""
import csv
import hashlib
import json
import math
import statistics
import sys
import xml.etree.ElementTree as ET
from pathlib import Path
from zipfile import ZipFile

def depths(path):
    if hashlib.sha256(path.read_bytes()).hexdigest() != "8fb811944cae8094104cd45a8022e97c397a3feea1a0f569db0312d7647205c8":
        raise ValueError("Wrong version of the publisher's measured depth table")
    ns = {"w": "http://schemas.openxmlformats.org/wordprocessingml/2006/main"}
    with ZipFile(path) as archive:
        table = ET.fromstring(archive.read("word/document.xml")).find(".//w:tbl", ns)
    rows = [["".join(c.itertext()).strip() for c in r.findall("w:tc", ns)] for r in table.findall("w:tr", ns)]
    if rows[0][0] != "DWL (cm)" or any(float(x) != 0 for x in rows[0][1:]):
        raise ValueError("Expected dry downstream depth condition in Table 1")
    times = [float(t) for t in rows[1][1:]]
    values = {round(float(r[0]) / 100 - 1.52, 6): [float(x) / 100 if x else None for x in r[1:]] for r in rows[3:]}
    return times, values

def residual(value, lower, upper):
    return value - min(max(value, lower), upper)

def summary(rows):
    return {"count":len(rows), "rms_interval_distance":math.sqrt(statistics.mean(r["residual"]**2 for r in rows)),
            "max_abs_interval_distance":max(abs(r["residual"]) for r in rows),
            "median_interval_width":statistics.median(r["upper"]-r["lower"] for r in rows)}

def main():
    source, front_csv, arrival_csv, destination = map(Path,sys.argv[1:])
    times, stations = depths(source)
    front = {(r["case"],float(r["threshold_m"]),round(float(r["time_s"]),6)):float(r["front_m"])
             for r in csv.DictReader(front_csv.open())}
    arrivals = {(r["case"],float(r["threshold_m"]),float(r["station_m"])):float(r["arrival_s"])
                for r in csv.DictReader(arrival_csv.open())}
    runs = sorted({(case,h) for case,h,t in front}); reports = {}
    for case,h in runs:
        positions, crossings = [], []
        for i,t in enumerate(times):
            # All times shown, with the early gate-clearance interval explicitly marked unqualified.
            # Once the last camera is wet, the front can no longer be bounded from above.
            wet=[x for x,series in stations.items() if x>=0 and series[i] is not None and series[i]>0]
            if not wet:continue
            lo=max(wet)
            dry=[x for x,series in stations.items() if x>lo and series[i]==0]
            if not dry:break
            hi=min(dry); estimate=front[case,h,round(t,6)]
            positions.append(dict(time_s=t,predicted=estimate,lower=lo,upper=hi,residual=residual(estimate,lo,hi)))
        for x in (1,2,3):
            series=stations[x]; idx=next(i for i,y in enumerate(series) if y is not None and y>0)
            if idx==0 or series[idx-1]!=0:raise ValueError("No bracketing station observation")
            lo,hi=times[idx-1],times[idx]; prediction=arrivals[case,h,x]
            crossings.append(dict(station_m=x,predicted=prediction,lower=lo,upper=hi,residual=residual(prediction,lo,hi)))
        reports[f"{case}-{h}"]={"position_rows":positions,"station_rows":crossings,"positions":summary(positions),"arrivals":summary(crossings)}
    # Table 2, dry bed/clear water, four consecutive 1 m intervals. Reconstruct nominal arrival
    # times from reported interval celerities. Published precision is not measurement uncertainty.
    times_from_speed=[];elapsed=0
    for speed in (2.36,2.48,2.28):
        elapsed+=1/speed;times_from_speed.append(elapsed)
    primary=reports["primary-0.0001"]
    reference=[{"station_m":row["station_m"],"speed_derived_arrival_s":obs,"predicted_s":row["predicted"],
                "signed_difference_s":row["predicted"]-obs} for row,obs in zip(primary["station_rows"],times_from_speed)]
    destination.write_text(json.dumps({"series_role":"published aggregate","source":"doi:10.1016/j.dib.2021.107082","table2_check":reference,"results":reports},indent=2)+"\n")
    print(json.dumps({k:primary[k] for k in ("positions","arrivals")}));print(json.dumps(reference))

if __name__=="__main__":main()
