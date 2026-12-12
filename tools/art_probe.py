import sys, numpy as np, cv2
from scipy import ndimage as nd
a = cv2.imread(sys.argv[1])[..., ::-1].astype(int)
r, g, b = a[..., 0], a[..., 1], a[..., 2]
m = (b > 190) & (g > 110) & (r < 130) & (b - r > 90)
lab, n = nd.label(nd.binary_closing(m, iterations=4))
for i, s in enumerate(nd.find_objects(lab)):
    h = s[0].stop - s[0].start; w = s[1].stop - s[1].start; cnt = (lab[s] == i + 1).sum()
    if cnt > float(sys.argv[2]) if len(sys.argv) > 2 else 600:
        print(f'blue x={s[1].start} y={s[0].start} w={w} h={h} cx={s[1].start+w/2:.0f} cy={s[0].start+h/2:.0f} px={cnt}')
