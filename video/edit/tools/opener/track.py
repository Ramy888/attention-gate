# Track the car's centre-screen glass: saturated dark navy, opened to drop thin dash strips; pick the most
# rectangular big blob nearest the last one; corners from a 4-point fit of its hull.
import cv2, numpy as np, json, sys
cap = cv2.VideoCapture(sys.argv[1]); prev_c = np.array([1000, 490.]); out = []
def corners(hull):
    for eps in np.linspace(0.005, 0.08, 60):
        a = cv2.approxPolyDP(hull, eps * cv2.arcLength(hull, True), True).reshape(-1, 2)
        if len(a) == 4: break
    else:
        a = hull.reshape(-1, 2)
    a = a.astype(float); s, d = a.sum(1), a[:, 0] - a[:, 1]
    return np.array([a[s.argmin()], a[d.argmax()], a[s.argmax()], a[d.argmin()]])
while True:
    ok, f = cap.read()
    if not ok: break
    m = cv2.inRange(cv2.cvtColor(f, cv2.COLOR_BGR2HSV), (100, 150, 12), (122, 255, 90))
    m = cv2.morphologyEx(m, cv2.MORPH_CLOSE, np.ones((7, 7), np.uint8))
    m = cv2.morphologyEx(m, cv2.MORPH_OPEN, np.ones((31, 31), np.uint8))
    best = None
    for c in cv2.findContours(m, cv2.RETR_EXTERNAL, cv2.CHAIN_APPROX_SIMPLE)[0]:
        a = cv2.contourArea(c)
        if a < 20000: continue
        (w, h) = cv2.minAreaRect(c)[1]; rect = a / (w * h)
        mo = cv2.moments(c); cen = np.array([mo['m10'] / a, mo['m01'] / a])
        score = rect - np.linalg.norm(cen - prev_c) / 2000
        if rect > 0.8 and (best is None or score > best[0]): best = (score, c, cen)
    if best is None: out.append(out[-1]); continue
    q = corners(cv2.convexHull(best[1])); prev_c = best[2]
    out.append(q.round(1).tolist())
json.dump(out, sys.stdout)
