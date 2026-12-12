"""Turn Caleb's painted MANNA art into a clean background for the live UI.
Removes every painted *value* (knob pointers + arcs, value text, combo text, scope traces, gate steps,
meter segments, toggle LEDs) and keeps everything static (frames, labels, knob caps, scene).
Geometry below is in source pixels (3x the 1280-wide UI base). Also writes plugin/ArtLayout.h so the
C++ editor uses exactly the same numbers.  Run: python3 tools/clean_art.py  (needs numpy, opencv)"""
import numpy as np, cv2, os, json
ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
SRC = {'expanded': 'art/src-expanded.png', 'compact': 'art/src-compact.png'}
U = 3.0  # source px per UI unit

# ---- geometry (source px) ----
EXP = dict(
    knobs={  # name: (cx, cy, capR)
        'low': (168, 1199, 67), 'high': (384, 1199, 67), 'xover': (601, 1199, 67), 'length': (817, 1200, 67),
        'offset': (1029, 1200, 67), 'thresh': (1240, 1199, 67),
        'gateatk': (2904, 497, 119), 'gaterel': (3436, 496, 119), 'depth': (1918, 1303, 268), 'output': (1920, 1790, 70)},
    pills={'low': (88, 1319, 258, 1372), 'high': (302, 1319, 470, 1372), 'xover': (518, 1319, 686, 1372),
           'length': (733, 1319, 902, 1372), 'offset': (945, 1319, 1114, 1372), 'thresh': (1157, 1319, 1326, 1372)},
    combos={'preset': (505, 33, 1133, 139), 'presetsBtn': (55, 33, 461, 139), 'gatediv': (3158, 955, 3717, 1058),
            'mode': (2580, 1210, 3137, 1313), 'division': (3183, 1210, 3750, 1313)},
    text_clear=[(545, 55, 1040, 120), (3190, 975, 3620, 1040), (2610, 1230, 3040, 1295), (3215, 1230, 3640, 1295)],
    scope=(38, 298, 1348, 832), legend=(55, 230, 1345, 296),
    gatesteps=(2580, 770, 3768, 868), gateplate=(2563, 717, 3783, 908),
    meters={'in': (1462, 1145, 1527, 1620), 'out': (2311, 1145, 2376, 1620)},
    toggles={'sololow': (2457, 1471, 2726, 1671), 'preduck': (2747, 1471, 2992, 1671), 'kickfocus': (3007, 1471, 3245, 1671),
             'autogain': (3255, 1471, 3492, 1671), 'autofit': (3526, 1471, 3807, 1671)},
    leds={'sololow': (2589, 1628), 'preduck': (2860, 1628), 'kickfocus': (3126, 1628), 'autogain': (3380, 1628), 'autofit': (3661, 1628)},
    buttons={'save': (3024, 33, 3354, 139), 'load': (3417, 33, 3762, 139), 'view': (2790, 48, 2900, 124)},
    outvalue=(2050, 1712, 2300, 1772),
)
CMP = dict(
    knobs={'depth': (1267, 369, 125), 'low': (2609, 360, 118), 'high': (2980, 360, 118)},
    combos={'mode': (1521, 294, 1927, 409), 'division': (1991, 294, 2394, 409)},
    text_clear=[(1545, 315, 1820, 390), (2020, 315, 2290, 390)],
    buttons={'autofit': (3218, 258, 3742, 430), 'view': (3640, 128, 3740, 218)},
)

def gold_w(img):
    f = img.astype(np.float32); r, g, b = f[..., 2], f[..., 1], f[..., 0]
    return np.clip((r - b - 40) / 60, 0, 1) * np.clip((r - 70) / 60, 0, 1)

def blue_w(img):
    f = img.astype(np.float32); r, g, b = f[..., 2], f[..., 1], f[..., 0]
    blue = np.clip((b - r - 25) / 70, 0, 1)
    white = np.clip((np.minimum(np.minimum(r, g), b) - 120) / 60, 0, 1) * np.clip(1 - (r - b) / 60, 0, 1)
    return np.maximum(blue, white)

def polar_maps(cx, cy, R, shape):
    H, W = shape[:2]; y, x = np.mgrid[0:H, 0:W].astype(np.float32)
    return np.hypot(x - cx, y - cy), np.degrees(np.arctan2(y - cy, x - cx))

def clean_knob(img, cx, cy, capR, log, name):
    H, W = img.shape[:2]; pad = int(capR * 1.9)
    x0, y0, x1, y1 = max(0, cx - pad), max(0, cy - pad), min(W, cx + pad), min(H, cy + pad)
    sub = img[y0:y1, x0:x1].astype(np.float32)
    rr, ang = polar_maps(cx - x0, cy - y0, pad, sub.shape)
    bw = blue_w(sub.astype(np.uint8)); gw = gold_w(sub.astype(np.uint8))
    # radial profiles
    radii = np.arange(int(capR * 0.6), pad)
    prof_b = np.array([bw[(rr >= q) & (rr < q + 1)].mean() for q in radii])
    prof_g = np.array([gw[(rr >= q) & (rr < q + 1)].mean() for q in radii])
    out_mask = radii > capR * 1.05
    arcR = int(radii[out_mask][np.argmax(prof_b[out_mask])])
    # cap outer edge: last radius below arc where gold is strong
    gi = [q for q, v in zip(radii, prof_g) if q < arcR - 4 and v > 0.25]
    rimR = (max(gi) if gi else capR) + 1
    bandIn, bandOut = rimR + 2, int(arcR + (arcR - rimR) * 0.9) + 6
    log[name] = dict(cx=cx, cy=cy, capR=capR, rimR=int(rimR), arcR=arcR, bandOut=bandOut)
    # 1) pointer removal on the cap: angular-median outlier replacement
    k = 12  # degrees half-window
    cap = rr < rimR - 2
    pol_w = int(2 * np.pi * rimR); pol = cv2.warpPolar(sub, (rimR, pol_w), (cx - x0, cy - y0), rimR, cv2.WARP_POLAR_LINEAR)
    win = max(3, int(pol_w * k / 360) | 1)
    padded = np.concatenate([pol[-win:], pol, pol[:win]], 0)
    med = np.stack([np.median(np.stack([padded[i:i + pol_w, :, c] for i in range(0, 2 * win + 1, 2)]), 0) for c in range(3)], -1)
    diff = np.abs(pol - med).max(-1, keepdims=True)
    fix = np.where(diff > 16, med, pol).astype(np.float32)
    back = cv2.warpPolar(fix, (sub.shape[1], sub.shape[0]), (cx - x0, cy - y0), rimR, cv2.WARP_POLAR_LINEAR | cv2.WARP_INVERSE_MAP)
    sub = np.where(cap[..., None], back, sub)
    # 2) ring band: replace arc + glow + ticks with a dark machined track; keep gold
    track = np.array([22, 13, 7], np.float32)  # BGR dark navy
    t = np.clip((rr - bandIn) / 3.0, 0, 1) * np.clip((bandOut - rr) / 10.0, 0, 1)
    core = (rr > arcR - (arcR - rimR) * 0.55) & (rr < arcR + (arcR - rimR) * 0.55)
    w = np.maximum(bw * 1.2, core * 0.97) * t * (1 - gw * 0.9)
    shade = 0.75 + 0.5 * np.clip(-(np.sin(np.radians(ang))) * 0.5 + 0.5, 0, 1)[..., None] * 0.3
    sub = sub * (1 - w[..., None]) + (track * shade) * w[..., None]
    img[y0:y1, x0:x1] = np.clip(sub, 0, 255).astype(np.uint8)

def inpaint_text(img, box, thresh=95):
    x0, y0, x1, y1 = box; sub = img[y0:y1, x0:x1]
    lum = cv2.cvtColor(sub, cv2.COLOR_BGR2GRAY)
    bg = cv2.medianBlur(lum, 31)
    m = ((lum.astype(int) - bg.astype(int)) > 25) | (lum > thresh)
    m = cv2.dilate(m.astype(np.uint8) * 255, np.ones((7, 7), np.uint8))
    img[y0:y1, x0:x1] = cv2.inpaint(sub, m, 9, cv2.INPAINT_TELEA)

def synth_fill(img, box, pct=25, feather=14, darken=1.0):
    """replace a rect by a smooth background built from each row's dark percentile (removes traces/cells)"""
    x0, y0, x1, y1 = box; sub = img[y0:y1, x0:x1].astype(np.float32)
    rows = np.percentile(sub, pct, axis=1)  # (h,3)
    rows = cv2.GaussianBlur(rows[None], (1, 0), sigmaX=0.1, sigmaY=9)[0] if False else cv2.blur(rows, (1, 15))
    fill = np.broadcast_to(rows[:, None, :] * darken, sub.shape).copy()
    # gentle horizontal vignette sampled from left/right edge columns
    h, w = sub.shape[:2]; yy, xx = np.mgrid[0:h, 0:w]
    e = np.minimum.reduce([xx, w - 1 - xx, yy, h - 1 - yy]).astype(np.float32)
    a = np.clip(e / feather, 0, 1)[..., None]
    img[y0:y1, x0:x1] = np.clip(sub * (1 - a) + fill * a, 0, 255).astype(np.uint8)

def fill_tb(img, box, band=8, feather=10, hblur=61):
    """replace a rect with a vertical blend of the rows just above and below it (per column, smoothed)"""
    x0, y0, x1, y1 = box; f = img.astype(np.float32)
    top = f[y0 - band:y0, x0:x1].mean(0); bot = f[y1:y1 + band, x0:x1].mean(0)
    top = cv2.blur(top[None], (hblur, 1))[0]; bot = cv2.blur(bot[None], (hblur, 1))[0]
    h = y1 - y0; t = np.linspace(0, 1, h)[:, None, None]
    fill = top[None] * (1 - t) + bot[None] * t
    sub = f[y0:y1, x0:x1]; w = x1 - x0; yy, xx = np.mgrid[0:h, 0:w]
    e = np.minimum(xx, w - 1 - xx).astype(np.float32); a = np.clip(e / feather, 0, 1)[..., None]
    img[y0:y1, x0:x1] = np.clip(sub * (1 - a) + fill * a, 0, 255).astype(np.uint8)

def kill_led(img, cx, cy, face_box):
    x0, y0, x1, y1 = cx - 60, cy - 32, cx + 60, cy + 32
    sub = img[y0:y1, x0:x1].astype(np.float32); bw = blue_w(sub.astype(np.uint8))
    fx0, fy0, fx1, fy1 = face_box; face = np.median(img[fy0 + 40:fy0 + 60, fx0 + 40:fx1 - 40].reshape(-1, 3), 0)
    w = np.clip(bw * 1.6, 0, 1)[..., None]
    img[y0:y1, x0:x1] = np.clip(sub * (1 - w) + face * w, 0, 255).astype(np.uint8)

def run():
    log = {}
    img = cv2.imread(os.path.join(ROOT, SRC['expanded']))
    for n, (cx, cy, r) in EXP['knobs'].items(): clean_knob(img, cx, cy, r, log, 'exp.' + n)
    for b in EXP['pills'].values(): fill_tb(img, (b[0] + 8, b[1] + 7, b[2] - 8, b[3] - 4), 3, 8, 21)
    for b in EXP['text_clear']: fill_tb(img, b, 6, 12, 31)
    fill_tb(img, EXP['scope'], 10, 6, 151)
    fill_tb(img, EXP['gatesteps'], 8, 20, 151)
    for b in EXP['meters'].values(): synth_fill(img, b, 5, 8, 0.6)
    for n, (cx, cy) in EXP['leds'].items(): kill_led(img, cx, cy, EXP['toggles'][n])
    cv2.imwrite(os.path.join(ROOT, 'plugin/art/bg_expanded.jpg'), img, [cv2.IMWRITE_JPEG_QUALITY, 93])
    imc = cv2.imread(os.path.join(ROOT, SRC['compact']))
    for n, (cx, cy, r) in CMP['knobs'].items(): clean_knob(imc, cx, cy, r, log, 'cmp.' + n)
    for b in CMP['text_clear']: fill_tb(imc, b, 6, 12, 31)
    cv2.imwrite(os.path.join(ROOT, 'plugin/art/bg_compact.jpg'), imc, [cv2.IMWRITE_JPEG_QUALITY, 93])
    write_header(log)
    print(json.dumps(log, indent=0))

def write_header(log):
    L = ['// GENERATED by tools/clean_art.py from Caleb\'s painted art. Do not edit by hand.',
         '// UI units: expanded 1280 x 640, compact 1280 x 226.67 (art is 3x).', '#pragma once',
         '#include <juce_graphics/juce_graphics.h>', 'namespace mannaart {',
         'constexpr float kW = 1280.0f, kExpH = 640.0f, kCmpH = 226.6667f;',
         'struct Knob { float cx, cy, capR, rimR, arcR; };']
    def k(prefix, n):
        d = log[prefix + '.' + n]; return f'{{{d["cx"]/U:.2f}f, {d["cy"]/U:.2f}f, {d["capR"]/U:.2f}f, {d["rimR"]/U:.2f}f, {d["arcR"]/U:.2f}f}}'
    def rect(b): return f'juce::Rectangle<float>({b[0]/U:.2f}f, {b[1]/U:.2f}f, {(b[2]-b[0])/U:.2f}f, {(b[3]-b[1])/U:.2f}f)'
    L.append('namespace exp {')
    for n in EXP['knobs']: L.append(f'inline const Knob k_{n} {k("exp", n)};')
    for n, b in EXP['pills'].items(): L.append(f'inline const juce::Rectangle<float> pill_{n} = {rect(b)};')
    for n, b in EXP['combos'].items(): L.append(f'inline const juce::Rectangle<float> combo_{n} = {rect(b)};')
    for n, b in EXP['toggles'].items(): L.append(f'inline const juce::Rectangle<float> tog_{n} = {rect(b)};')
    for n, (cx, cy) in EXP['leds'].items(): L.append(f'inline const juce::Point<float> led_{n} {{{cx/U:.2f}f, {cy/U:.2f}f}};')
    for n, b in EXP['meters'].items(): L.append(f'inline const juce::Rectangle<float> meter_{n} = {rect(b)};')
    for n, b in EXP['buttons'].items(): L.append(f'inline const juce::Rectangle<float> btn_{n} = {rect(b)};')
    L += [f'inline const juce::Rectangle<float> scope = {rect(EXP["scope"])};', f'inline const juce::Rectangle<float> gatesteps = {rect(EXP["gatesteps"])};',
          f'inline const juce::Rectangle<float> outvalue = {rect(EXP["outvalue"])};', '}', 'namespace cmp {']
    for n in CMP['knobs']: L.append(f'inline const Knob k_{n} {k("cmp", n)};')
    for n, b in CMP['combos'].items(): L.append(f'inline const juce::Rectangle<float> combo_{n} = {rect(b)};')
    for n, b in CMP['buttons'].items(): L.append(f'inline const juce::Rectangle<float> btn_{n} = {rect(b)};')
    L += ['}', '} // namespace mannaart', '']
    open(os.path.join(ROOT, 'plugin/ArtLayout.h'), 'w').write('\n'.join(L))

if __name__ == '__main__': run()
