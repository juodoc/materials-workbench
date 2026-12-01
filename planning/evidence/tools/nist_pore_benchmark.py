"""Score the full frozen NIST Reconstruction 3 using the workbench's native threshold."""
import argparse
from collections import Counter
from contextlib import ExitStack
import hashlib
import io
import json
from pathlib import Path
import re
import struct
import subprocess
import sys
import zipfile

import numpy as np
from PIL import Image
from scipy import ndimage


def file_digest(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


class Stack:
    def __init__(self, files, entry, root, prefix):
        path = root / entry["name"]
        if path.stat().st_size != entry["bytes"] or file_digest(path) != entry["sha256"]:
            raise ValueError(f"Source identity mismatch: {path}")
        self.archive = files.enter_context(zipfile.ZipFile(path))
        pattern = re.compile(re.escape(prefix) + r"(\d{4})\.tif$", re.I)
        self.names = {}
        for name in self.archive.namelist():
            match = pattern.fullmatch(Path(name).name)
            if match:
                idx = int(match[1])
                if idx in self.names:
                    raise ValueError(f"Duplicate native slice {idx} in {path}")
                self.names[idx] = name
        if set(self.names) != set(range(1001)):
            raise ValueError(f"Incomplete slice index in {path}")

    def read(self, first, last, dtype):
        data = np.empty((last-first,1001,1001),dtype=dtype)
        for offset, z in enumerate(range(first,last)):
            with Image.open(io.BytesIO(self.archive.read(self.names[z]))) as image:
                plane = np.asarray(image)
                if plane.shape != data.shape[1:] or plane.dtype != data.dtype or image.tag_v2.get(274,1)!=1:
                    raise ValueError(f"Invalid decoded geometry or native type at {z}")
                data[offset] = plane
        return data


class Components:
    """Local 3D labels joined across touching slab faces, preserving absolute x-fastest identity."""
    def __init__(self):
        self.parent = [0]
        self.size = [0]
        self.first = [0]
        self.category = [0]
        self.last_plane = None

    def root(self, cid):
        while self.parent[cid] != cid:
            self.parent[cid] = self.parent[self.parent[cid]]
            cid = self.parent[cid]
        return cid

    def append(self, mask, z0, diameter_labels=None):
        labels, count = ndimage.label(mask,structure=ndimage.generate_binary_structure(3,1))
        base = len(self.parent)-1
        indices = np.flatnonzero(mask)
        selected = labels.ravel()[indices]
        sizes = np.bincount(selected,minlength=count+1)
        first = np.full(count+1,mask.size,dtype=np.int64)
        np.minimum.at(first,selected,indices)
        self.parent.extend(range(base+1,base+count+1))
        self.size.extend(sizes[1:].tolist())
        self.first.extend((first[1:]+z0*mask.shape[1]*mask.shape[2]).tolist())
        self.category.extend(diameter_labels.ravel()[first[1:]].tolist()
                             if diameter_labels is not None else [0]*count)
        if base:
            labels[mask] += base
        if self.last_plane is not None:
            shared = (self.last_plane!=0)&(labels[0]!=0)
            a=self.last_plane[shared].astype(np.uint64)
            b=labels[0][shared].astype(np.uint64)
            for packed in np.unique((a<<32)|b).tolist():
                lhs, rhs=self.root(packed>>32),self.root(packed & 0xffffffff)
                if lhs!=rhs:
                    self.parent[rhs]=lhs
        self.last_plane=labels[-1].copy()
        return labels

    def collapse(self):
        objects={}
        for cid in range(1,len(self.parent)):
            root=self.root(cid)
            item=objects.setdefault(root,[0,self.first[cid],self.category[cid]])
            item[0]+=self.size[cid]
            item[1]=min(item[1],self.first[cid])
            if item[2]!=self.category[cid]:
                raise ValueError("Merged truth components disagree on size label")
        return objects


def run(args):
    manifest=json.loads(args.manifest.read_text(encoding="utf-8"))
    ds=next(x for x in manifest["datasets"] if x["id"]=="nist-xct-phantom")
    entries={x["id"]:x for x in ds["files"]}
    tt, pp=Components(), Components()
    overlaps=Counter()
    mask_sha=hashlib.sha256()
    hashes={k:entries[k]["sha256"] for k in ("truth-labels","truth-binary","recon-3")}
    with ExitStack() as ctx:
        labels=Stack(ctx,entries["truth-labels"],args.data,"gt_")
        binary=Stack(ctx,entries["truth-binary"],args.data,"gt_binary_")
        intensity=Stack(ctx,entries["recon-3"],args.data,"recon3_")
        child=ctx.enter_context(subprocess.Popen([str(args.segmenter.resolve()),"--nist-segment"],
                                stdin=subprocess.PIPE,stdout=subprocess.PIPE))
        try:
            for z in range(0,1001,args.slab):
                end=min(z+args.slab,1001)
                gt=labels.read(z,end,np.uint8)
                truth=binary.read(z,end,np.uint8)
                if not np.array_equal((gt>0)&(gt<31),truth) or np.any((gt>21)&(gt!=31)):
                    raise ValueError(f"Truth masks or labels misaligned at slab {z}")
                scan=intensity.read(z,end,np.uint16)
                support=(gt>0).astype(np.uint8)
                n=scan.size
                child.stdin.write(struct.pack("<I",n))
                child.stdin.write(memoryview(scan.astype("<u2",copy=False)).cast("B"))
                child.stdin.write(memoryview(support).cast("B"))
                child.stdin.flush()
                raw=child.stdout.read(n)
                if len(raw)!=n:
                    raise EOFError("Incomplete native segmentation")
                mask_sha.update(raw)
                pred=np.frombuffer(raw,dtype=np.uint8).reshape(gt.shape)
                if not np.array_equal(pred,(scan<31500)&(support!=0)):
                    raise ValueError("Native result differs from frozen threshold")
                true_ids=tt.append(truth.astype(bool),z,gt)
                pred_ids=pp.append(pred.astype(bool),z)
                joint=(true_ids>0)&(pred_ids>0)
                pairs=(true_ids[joint].astype(np.uint64)<<32)|pred_ids[joint].astype(np.uint64)
                keys,counts=np.unique(pairs,return_counts=True)
                for key,count in zip(keys.tolist(),counts.tolist()):
                    overlaps[key>>32,key&0xffffffff]+=count
                if z==0 or end==1001 or end//100!=z//100:
                    print(f"{end}/1001 native slices",flush=True,file=sys.stderr)
            child.stdin.close()
            if child.wait()!=0:
                raise RuntimeError("Native segmentation failed")
        finally:
            if child.poll() is None:
                child.kill()
    truths,preds=tt.collapse(),pp.collapse()
    common=Counter()
    for (a,b),n in overlaps.items():
        common[tt.root(a),pp.root(b)]+=n
    size_truth=sum(v[0] for v in truths.values())
    size_pred=sum(v[0] for v in preds.values())
    intersection=sum(common.values())
    ranked=[]
    for (a,b),overlap in common.items():
        iou=overlap/(truths[a][0]+preds[b][0]-overlap)
        if iou>=.10:
            ranked.append((-iou,truths[a][1],preds[b][1],a,b))
    matched_truth=set()
    matched_pred=set()
    for _,_,_,a,b in sorted(ranked):
        if a not in matched_truth and b not in matched_pred:
            matched_truth.add(a)
            matched_pred.add(b)
    sizes=Counter(x[2] for x in truths.values())
    if sizes!={i:20 for i in range(1,22)}:
        raise ValueError(f"Native truth component distribution does not match NIST: {sizes}")
    groups=[]
    for lo,hi in ds["protocol"]["size_groups_diameter_voxels"]:
        group=[a for a,x in truths.items() if lo<=2*x[2]-1<=hi]
        detected=sum(a in matched_truth for a in group)
        groups.append({"diameter_voxels":[lo,hi],"truth":len(group),"detected":detected,"missed":len(group)-detected})
    return {"dataset":ds["id"],"source_version":ds["source_version"],"verified_sha256":hashes,
        "threshold_native_uint16":31500,"full_shape_xyz":[1001]*3,"processed_voxels":1001**3,
        "segmentation_sha256_x_fastest_u8":mask_sha.hexdigest(),"truth_voxels":size_truth,
        "predicted_voxels":size_pred,"intersection_voxels":intersection,
        "signed_volume_error_voxels":size_pred-size_truth,"relative_volume_error":(size_pred-size_truth)/size_truth,
        "dice":2*intersection/(size_pred+size_truth),"iou":intersection/(size_pred+size_truth-intersection),
        "truth_objects":len(truths),"predicted_objects":len(preds),"matched":len(matched_truth),
        "false_positives":len(preds)-len(matched_pred),"by_size":groups}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--data",type=Path,required=True)
    parser.add_argument("--segmenter",type=Path,required=True)
    parser.add_argument("--manifest",type=Path,default=Path("cases/external_data.json"))
    parser.add_argument("--slab",type=int,default=12,choices=range(1,33))
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    result=run(args)
    args.output.write_text(json.dumps(result,indent=2)+"\n",encoding="utf-8")
