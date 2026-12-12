import cv2, json, sys, numpy as np
cap = cv2.VideoCapture(sys.argv[1]); Q = json.load(open(sys.argv[2])); i = 0; tiles = []
while True:
    ok, f = cap.read()
    if not ok: break
    if i % 12 == 0 or i == len(Q) - 1:
        cv2.polylines(f, [np.array(Q[i], np.int32)], True, (0, 255, 0), 3); tiles.append(cv2.resize(f, (480, 270)))
    i += 1
while len(tiles) % 4: tiles.append(np.zeros_like(tiles[0]))
cv2.imwrite(sys.argv[3], np.vstack([np.hstack(tiles[r:r + 4]) for r in range(0, len(tiles), 4)]))
