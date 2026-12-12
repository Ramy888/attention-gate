// Plain JS so the data builder and the node tests share it with Remotion.
export function stripFillers(text) {
  return text
    .replace(/\b(and|but|so|or),\s+(?:um|uh|hmm),\s*/gi, '$1 ') // "And, um, no idea" -> "And no idea"
    .replace(/,\s*(?:um|uh|hmm),\s*/gi, ', ')
    .replace(/([.?!])\s+(?:um|uh|hmm)[.,…]*\s*$/i, '$1') // a line that ends on "Hmm."
    .replace(/(^|[.?!]\s+)(?:um|uh|hmm)[.,…]+\s*(.)/gi, (_, a, c) => a + c.toUpperCase())
    .replace(/\s+/g, ' ')
    .trim();
}

// Chunks of at most two 44-character lines, cut at a sentence, then a comma, then a word.
export function chunk(text, max = 88) {
  const out = [];
  let rest = text;
  while (rest.length > max) {
    const head = rest.slice(0, max);
    const cut = [/.*[.?!:](?=\s)/, /.*,(?=\s)/, /.*(?=\s)/].map((r) => r.exec(head)?.[0].length ?? 0).find((n) => n > 20) ?? max;
    out.push(rest.slice(0, cut).trim());
    rest = rest.slice(cut).trim();
  }
  return [...out, rest];
}

/** [{start,end,text}] in seconds: the spoken part of each line, split in proportion to its length. */
export function captions(segments, voice) {
  return segments.flatMap((s, i) => {
    const speech = voice?.[i] ?? s.end - s.start;
    const end = Math.min(s.start + speech + 0.25, segments[i + 1]?.start ?? Infinity, Math.max(s.end, s.start + speech));
    const parts = chunk(stripFillers(s.caption ?? s.text));
    const total = parts.reduce((n, p) => n + p.length, 0);
    let t = s.start;
    return parts.map((text) => {
      const c = { start: t, end: t + ((end - s.start) * text.length) / total, text };
      t = c.end;
      return c;
    });
  });
}
