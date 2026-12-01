"""Blind reader-2 audit of the nine edited source videos, independent of model output."""
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import numpy as np
from scipy.signal import butter, correlate, sosfilt


def decode(path, options):
    return subprocess.check_output(["ffmpeg","-v","error","-i",str(path),*options,"-"])


def audit(data, manifest):
    reg=json.loads(manifest.read_text("utf-8"))
    ds=next(d for d in reg["datasets"] if d["id"]=="shiraz-clear-water-release")
    sources={v["id"]:v for v in ds["files"]}
    report={"coordinate":"zero-based presentation frame; edited presentation seconds only","clips":[],"audio":[]}
    audio={}
    for i in range(1,10):
        info=sources[f"video-{i}"]; path=data/info["name"]
        with path.open("rb") as f:
            if hashlib.file_digest(f,"sha256").hexdigest()!=info["sha256"]:
                raise ValueError(f"Source digest mismatch: {path}")
        meta=json.loads(subprocess.check_output(["ffprobe","-v","error","-show_streams","-of","json",str(path)]))
        video=next(s for s in meta["streams"] if s["codec_type"]=="video")
        sound=next(s for s in meta["streams"] if s["codec_type"]=="audio")
        gray=decode(path,["-vf","crop=1700:550:100:410,scale=340:110","-an","-pix_fmt","gray","-f","rawvideo"])
        frames=np.frombuffer(gray,np.uint8).reshape(-1,110,340)
        region=np.arange(180,270)
        dif=np.abs(np.diff(frames.astype(np.int16),axis=0)).mean(axis=(1,2))
        waveform=np.frombuffer(decode(path,["-map","0:a:0","-ac","1","-ar","8000","-f","s16le"]),"<i2").astype(float)
        audio[i]=sosfilt(butter(3,[300,3300],btype="bandpass",fs=8000,output="sos"),waveform)
        report["clips"].append({"id":i,"release":info["release"],"camera":info["camera"],
            "size":[video["width"],video["height"]],"frames":len(frames),"presentation_fps":video["avg_frame_rate"],
            "video_time_base":video["time_base"],"audio_sampling_hz":int(sound["sample_rate"]),
            "audio_rms_0_to_3s":float(np.sqrt(np.mean(waveform[:24000]**2))),
            "median_frame_MAD_grouped_by_n_modulo_6_180_to_269":[round(float(np.median(dif[region[region%6==r]])),4) for r in range(6)]})
    for base,center in ((1,3.73),(4,5.33),(7,4.32)):
        for other in (base+1,base+2):
            checks=[]
            for dt in (0,.5,1.2,2.8,4.2):
                start=round((center+dt-.1)*8000)
                # Consume an independent copy for each window; no modification to original samples.
                x=audio[base][start:start+2400].copy()
                x-=x.mean()
                first=max(24000,start-8000)
                y=audio[other][first:start+10400]
                raw=correlate(y,x,mode="valid",method="fft")
                den=np.sqrt(np.maximum(1,np.convolve(y*y,np.ones(len(x)),mode="valid"))*np.dot(x,x))
                norm=np.abs(raw)/den; p=int(np.argmax(norm))
                checks.append({"window_start_pts_s":start/8000,"lag_s":(first+p-start)/8000,"normalized_peak":round(float(norm[p]),4)})
            report["audio"].append({"from":base,"to":other,"checks":checks})
    return report


if __name__=="__main__":
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--data",type=Path,required=True)
    p.add_argument("--manifest",type=Path,default=Path("cases/external_data.json"))
    p.add_argument("--output",type=Path,required=True)
    args=p.parse_args()
    args.output.write_text(json.dumps(audit(args.data,args.manifest),indent=2)+"\n",encoding="utf-8")
