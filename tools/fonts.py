from pathlib import Path
from PIL import ImageFont
import re,zlib
import sys
base=Path(__file__).resolve().parent
root=base.parent/'firmware/PopkaWatch'
font_path=sys.argv[1] if len(sys.argv)>1 else 'NotoSansSC-VF.ttf'

text=''.join((root/n).read_text(encoding='utf8') for n in ('EnergyView.h','KikiFrame.h','ride_ui.h','bike.h','bikehud.h','bikehud_draw.h'))
chars=set(''.join(re.findall(r'"([^"\n]*)"',text)))
chars={c for c in chars if '\u4e00'<=c<='\u9fff'}|set('0123456789 .:+-%?/kmhAVWBikeHudPopaWtcGPSNEWS▶·')
out=['// Noto Sans SC, screen-size glyphs. Alpha4, high nibble first.','#pragma once']
for size in [17,22,29,38,94]:
 f=ImageFont.truetype(font_path,size)
 f.set_variation_by_axes([600 if size<22 else 700])
 table=sorted(chars if size<38 else set('0123456789 .:+-%kmh准备骑行等待手机连接定位蓝牙已断开结束暂停记录速度分析海拔轨迹回放设置?') if size==38 else set('0123456789.-'))
 bits=[]; desc=[]
 for c in table:
  mask,(ox,oy)=f.getmask2(c,mode='L',anchor='ls')
  w,h=mask.size
  desc.append((ord(c),len(bits),w,h,ox,oy,round(f.getlength(c))))
  for y in range(h):
   for x in range(0,w,2):
    alpha=lambda i:round(mask[y*w+i]/17) if i<w else 0
    bits.append(alpha(x)*16+alpha(x+1))
 out.append('static constexpr unsigned raw%d=%d;'%(size,len(bits)))
 packed=zlib.compress(bytes(bits),9)
 assert zlib.decompress(packed)==bytes(bits)
 print('font bytes saved',len(bits)-len(packed))
 bits=list(packed)
 out.append('static const uint8_t ink%d[]={'%size)
 for i in range(0,len(bits),48):out.append(','.join(map(str,bits[i:i+48]))+',')
 out.append('};\nstatic const BikeGlyph glyph%d[]={'%size)
 out.extend('{'+','.join(map(str,r))+'},' for r in desc)
 out.append('};')
 print(size,len(table),len(bits),max(r[1] for r in desc))
 assert len(bits)<2**32
(root/'bike_ink.h').write_text('\n'.join(out)+'\n',encoding='utf8')


# Regenerate Halo's 15px Chinese masks from a user-supplied Noto Sans SC variable font.
font=ImageFont.truetype(font_path,15)
font.set_variation_by_axes([500])
codes=sorted(set(map(ord,(base/'cjk.txt').read_text(encoding='utf8'))))
bits,edges,glyphs=[],[],[]
for cp in codes:
    c=chr(cp)
    mask,(x,y)=font.getmask2(c,mode='L',anchor='ls')
    w,h=mask.size
    glyphs.append('{%d,%d,%d,%d,%d,cn16_bits+%d,cn16_ext+%d},'%(w,h,x,y+16,round(font.getlength(c)),len(bits),len(edges)))
    for j in range(h):
        row=[mask[j*w+i]>>4 for i in range(w)]
        nz=[i for i,v in enumerate(row) if v]
        edges.extend([nz[0],nz[-1]] if nz else [1,0])
        row.append(0)
        bits.extend(row[i]*16+row[i+1] for i in range(0,w,2))
with (root/'src/cjk_font.cpp').open('w',encoding='utf8') as out:
    print('#include "cjk_font.h"',file=out)
    for key,values in [('bits',bits),('ext',edges),('codes',codes)]:
        print('static const uint%d_t cn16_%s[] = {'%(32 if key=='codes' else 8,key),file=out)
        for i in range(0,len(values),40):
            print(','.join(map(str,values[i:i+40]))+',',file=out)
        print('};',file=out)
    print('static const HaloMask cn16_glyphs[] = {',*glyphs,'};',sep='\n',file=out)
    print('extern const HaloFont cn16 = {15,20,16,%d,cn16_codes,cn16_glyphs};'%len(codes),file=out)
