/** Music gain 0.25, down to 0.32 of that under each line: 14 frames down before it, 30 frames up after it. */
export function musicGain(frame, lines, fps, total) {
  let under = 0;
  for (const { start, end } of lines) {
    const a = start * fps, b = end * fps;
    const k = frame < a ? 1 - (a - frame) / 14 : frame > b ? 1 - (frame - b) / 30 : 1;
    under = Math.max(under, k);
  }
  const fade = Math.min(1, frame / 75, (total - frame) / (3 * fps));
  return Math.max(0, 0.25 * (1 - 0.68 * Math.max(0, under)) * Math.max(0, fade));
}
