# Warp each panel frame onto the tracked screen glass (corners smoothed over 5 frames), at 1080p, keeping a
# little of the glass's own reflections so it reads as lit from inside the car.
import cv2, numpy as np, json, sys
src, panel, track, dst = sys.argv[1:5]
Q = np.array(json.load(open(track)), float) * 1.5            # 1280x720 -> 1920x1080
k = 2; Qs = np.array([Q[max(0, i - k):i + k + 1].mean(0) for i in range(len(Q))])
v, p = cv2.VideoCapture(src), cv2.VideoCapture(panel)
w = cv2.VideoWriter(dst, cv2.VideoWriter_fourcc(*'mp4v'), 24, (1920, 1080))
P = np.float32([[0, 0], [1280, 0], [1280, 800], [0, 800]]); last = None
for i in range(len(Qs)):
    ok, f = v.read()
    if not ok: break
    okp, pf = p.read(); pf = pf if okp else last; last = pf
    f = cv2.resize(f, (1920, 1080), interpolation=cv2.INTER_LANCZOS4)
    H = cv2.getPerspectiveTransform(P, np.float32(Qs[i]))
    warped = cv2.warpPerspective(pf, H, (1920, 1080), flags=cv2.INTER_AREA)
    mask = cv2.warpPerspective(np.full((800, 1280), 255, np.uint8), H, (1920, 1080))
    a = cv2.GaussianBlur(mask, (5, 5), 0).astype(np.float32)[..., None] / 255
    lit = np.clip(warped.astype(np.float32) * 0.94 + f.astype(np.float32) * 0.3, 0, 255)
    w.write((lit * a + f * (1 - a)).astype(np.uint8))
w.release()
assert i == len(Qs) - 1, f"stopped at frame {i} of {len(Qs)}"
