"""Locate the paper's dated clear-water still within the three independent gate-camera movies."""
import argparse
import hashlib
import json
from pathlib import Path
import cv2
import numpy as np


def match(figure, videos):
    cv2.setRNGSeed(0)
    page=cv2.resize(cv2.imread(str(figure)),(1092,970),interpolation=cv2.INTER_AREA)
    reference=page[8:253,337:1080]
    gray=cv2.cvtColor(reference,cv2.COLOR_BGR2GRAY)
    sift=cv2.SIFT_create()
    key, descriptors=sift.detectAndCompute(gray,None)
    score_mask=np.zeros(gray.shape,np.uint8)
    score_mask[42:220,430:730]=1
    b,g,r=cv2.split(reference)
    annotation=(r.astype(float)>1.4*g)&(r.astype(float)>1.4*b)
    score_mask[cv2.dilate(annotation.astype(np.uint8),np.ones((5,5),np.uint8))>0]=0
    scores=[]
    for video,start in ((1,110),(4,158),(7,128)):
        cap=cv2.VideoCapture(str(videos/f"Video #{video}.mp4"))
        cap.set(cv2.CAP_PROP_POS_FRAMES,start+8)
        ok,image=cap.read()
        if not ok: raise ValueError("Missing registration frame")
        image=cv2.resize(image,(960,540))
        tags,native=sift.detectAndCompute(cv2.cvtColor(image,cv2.COLOR_BGR2GRAY),None)
        good=[a for a,b in cv2.BFMatcher().knnMatch(descriptors,native,2) if a.distance < .76*b.distance]
        src=np.float32([tags[m.trainIdx].pt for m in good])
        dst=np.float32([key[m.queryIdx].pt for m in good])
        H,inliers=cv2.findHomography(src,dst,cv2.RANSAC,3)
        if H is None: raise ValueError("No provisional registration")
        cap.set(cv2.CAP_PROP_POS_FRAMES,start)
        fits=[]
        for n in range(start,start+28):
            ok,image=cap.read()
            if not ok: raise ValueError("Missing comparison frame")
            warped=cv2.warpPerspective(cv2.resize(image,(960,540)),H,(gray.shape[1],gray.shape[0]))
            pixels=cv2.cvtColor(warped,cv2.COLOR_BGR2GRAY)
            use=score_mask>0
            fits.append((round(float(np.corrcoef(pixels[use],gray[use])[0,1]),5),n))
        scores.append({"video":video,"retained_feature_matches":len(good),
                       "homography_inliers":int(inliers.sum()),"best_correlation_and_frame":sorted(fits,reverse=True)[:4]})
        cap.release()
    return {"figure_sha256":hashlib.sha256(figure.read_bytes()).hexdigest(),"scores":scores}


if __name__=="__main__":
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--figure",type=Path,required=True)
    parser.add_argument("--data",type=Path,required=True)
    parser.add_argument("--output",type=Path,required=True)
    args=parser.parse_args()
    args.output.write_text(json.dumps(match(args.figure,args.data),indent=2)+"\n",encoding="utf-8")
