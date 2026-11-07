#!/usr/bin/env python3
"""SD카드용 사진 변환: 세로 높이 240px로 축소, baseline JPEG 저장.
사용: python prepare_photos.py <원본폴더> <출력폴더>   (pip install pillow)"""
import sys, os
from PIL import Image, ImageOps
src, dst = sys.argv[1], sys.argv[2]
os.makedirs(dst, exist_ok=True)
n = 0
for f in sorted(os.listdir(src)):
    if not f.lower().endswith(('.jpg', '.jpeg', '.png', '.heic', '.webp')):
        continue
    try:
        im = ImageOps.exif_transpose(Image.open(os.path.join(src, f))).convert('RGB')
    except Exception as e:
        print('skip', f, e); continue
    w, h = im.size
    if w >= h:   # 가로 사진: 높이 240 (폭 최대 ~427)
        im = im.resize((max(1, round(w * 240 / h)), 240), Image.LANCZOS)
    else:        # 세로 사진: 높이 240 (전체가 보이도록)
        im = im.resize((max(1, round(w * 240 / h)), 240), Image.LANCZOS)
    n += 1
    im.save(os.path.join(dst, '%05d.jpg' % n), 'JPEG', quality=88, progressive=False, optimize=False)
print(n, 'photos done')
