#!/usr/bin/env python3
"""v110 settings skin atlas from Nelliel's UI-element sheet
(~/workspace/user/files/1000255666_10_bloj.jpg, 2048x1152).
4x5 atlas of 512x256 cells, shared in-game (embedded) + launcher asset:
 0 panel brown texture  1 frame corner TL  2 rope knot TR  3 edge strip
 4 active tab  5 inactive tab  6 banner  7 resume gold  8 off  9 on
10 checkbox checked 11 checkbox empty 12 gold plate 13 brown plate
14 capture cream 15 quit red 16 slider track 17 slider knob
18 rope divider 19 red ribbon bow
Baked English text blanked with interior gradient sampled from plate,
borders/ornaments/sakura kept; localized labels draw on top.
No seigaiha/wave/cloud backdrop cells (v110 clean dark behind panel).
"""
from PIL import Image
import numpy as np, os
SRC='/home/hatch/workspace/user/files/1000255666_10_bloj.jpg'
src=Image.open(SRC).convert('RGB'); assert src.size==(2048,1152), src.size
def key_dark(im, thresh=26, soft=50):
    a=np.asarray(im).astype(np.float32)
    bg=np.median(np.concatenate([a[:6,:6].reshape(-1,3),a[:6,-6:].reshape(-1,3),a[-6:,:6].reshape(-1,3),a[-6:,-6:].reshape(-1,3)]),axis=0)
    d=np.sqrt(((a-bg)**2).sum(axis=2)); alpha=np.clip((d-thresh)/soft,0,1)
    out=np.clip((a-bg*(1-alpha[...,None]))/np.maximum(alpha[...,None],0.05),0,255)
    return Image.fromarray(np.dstack([out,alpha*255]).astype(np.uint8),'RGBA')
def blank_text(im, box):
    """Fill box with the per-row median colour across the box (robust to
    baked text): vertical plate shading kept, no horizontal streaks."""
    a=np.asarray(im).astype(np.float32); h,w=a.shape[:2]
    x0,y0,x1,y1=int(box[0]*w),int(box[1]*h),int(box[2]*w),int(box[3]*h)
    rowmed=np.median(a[y0:y1,x0:x1,:3],axis=1)
    a[y0:y1,x0:x1,:3]=rowmed[:,None,:]
    if a.shape[2]==4: a[y0:y1,x0:x1,3]=255
    return Image.fromarray(np.clip(a,0,255).astype(np.uint8),'RGBA')
def cell(im, fit='stretch'):
    im=im.convert('RGBA')
    if fit=='stretch': return im.resize((512,256),Image.LANCZOS)
    sc=min(500/im.width,244/im.height); im=im.resize((max(1,int(im.width*sc)),max(1,int(im.height*sc))),Image.LANCZOS)
    c=Image.new('RGBA',(512,256),(0,0,0,0)); c.alpha_composite(im,((512-im.width)//2,(256-im.height)//2)); return c
def plate(box, blank, pad=6):
    x0,y0,x1,y1=box
    return cell(blank_text(key_dark(src.crop((x0-pad,y0-pad,x1+pad,y1+pad))),blank))
cells=[None]*20
cells[0]=cell(src.crop((455,115,830,490)))
cells[1]=cell(key_dark(src.crop((880,105,1020,285))),'contain')
cells[2]=cell(key_dark(src.crop((1300,105,1475,285))),'contain')
cells[3]=cell(key_dark(src.crop((1060,112,1265,152))))
cells[4]=plate((1532,108,1742,182),(0.07,0.14,0.90,0.88))
cells[5]=plate((1762,108,1988,182),(0.06,0.14,0.95,0.88))
cells[6]=plate((1512,232,1865,288),(0.12,0.16,0.90,0.86))
cells[7]=plate((1528,428,1752,508),(0.15,0.18,0.82,0.82))
cells[8]=plate((58,638,208,732),(0.11,0.16,0.90,0.86))
cells[9]=plate((232,638,388,732),(0.11,0.24,0.84,0.86))
cells[10]=cell(key_dark(src.crop((452,635,552,738))),'contain')
cells[11]=cell(key_dark(src.crop((575,635,682,738))),'contain')
cells[12]=plate((772,638,998,732),(0.07,0.16,0.94,0.86))
cells[13]=plate((1022,638,1288,732),(0.06,0.16,0.95,0.86))
cells[14]=plate((1368,618,1588,678),(0.07,0.16,0.94,0.86))
cells[15]=plate((1368,688,1588,752),(0.09,0.16,0.92,0.86))
tr=key_dark(src.crop((1650,700,2035,750))); a=np.asarray(tr).copy(); a[:,165:265]=a[:,55:155]; a[:,165:265,3]=255
_t=np.asarray(blank_text(Image.fromarray(a,'RGBA'),(0.05,0.32,0.95,0.68))).copy(); _t[:6,:,3]=0; _t[-6:,:,3]=0
cells[16]=cell(Image.fromarray(_t,'RGBA'))
_k=np.asarray(key_dark(src.crop((1756,616,1816,676)))).copy()
_yy,_xx=np.mgrid[0:_k.shape[0],0:_k.shape[1]]; _k[((_xx-30)/29.0)**2+((_yy-30)/29.0)**2>1,3]=0
cells[17]=cell(Image.fromarray(_k,'RGBA'),'contain')
cells[18]=cell(key_dark(src.crop((1325,965,1705,1015))))
cells[19]=cell(key_dark(src.crop((1865,1005,2000,1105))),'contain')
atlas=Image.new('RGBA',(2048,1280),(0,0,0,0))
for i,c in enumerate(cells): atlas.alpha_composite(c,((i%4)*512,(i//4)*256))
out='/home/hatch/workspace/senran-kagura-android/nativ-SP/runtime/ui/settings_skin.png'
atlas.quantize(colors=256,method=Image.FASTOCTREE).save(out,optimize=True)
print(out,os.path.getsize(out))
prev=Image.new('RGBA',atlas.size,(18,14,10,255)); prev.alpha_composite(atlas); prev.thumbnail((1024,640)); prev.save('/tmp/skin_preview110.png')
print('preview /tmp/skin_preview110.png')
