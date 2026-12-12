// video/narration.json (+ the narration timing report, if present) -> src/data.json: lines, spoken lengths, captions.
// Usage: node tools/build-data.mjs [timing_report.md]   (the report and the voice stay in ~/attention-gate-private)
import fs from 'node:fs';
import { captions } from '../src/captions.mjs';

const here = decodeURIComponent(new URL('..', import.meta.url).pathname);
const script = JSON.parse(fs.readFileSync(`${here}../narration.json`, 'utf8'));
// Spoken numbers are words; captions show digits.
const DIGITS = [['ninety-five of ninety-six', '95 of 96'], ['seventy-four', '74'], ['twenty-one percent', '21%']];
const segments = script.segments.map((s, i) => {
  const caption = DIGITS.reduce((t, [w, d]) => t.replace(w, d), s.text);
  return { id: `L${String(i + 1).padStart(2, '0')}`, ...s, ...(caption !== s.text ? { caption } : {}) };
});

// "| 15 | 98.50 | 110.00 | 11.50 | 10.83 | ..." -> speech seconds per line, in order
const report = process.argv[2] ?? `${process.env.HOME}/attention-gate-private/narration/timing_report.md`;
let voice = null;
if (fs.existsSync(report)) {
  voice = fs.readFileSync(report, 'utf8').split('\n')
    .map((l) => l.split('|').map((c) => c.trim()))
    .filter((c) => /^\d+$/.test(c[1] ?? ''))
    .map((c) => Number(c[5]));
  if (voice.length !== segments.length) throw new Error(`report has ${voice.length} lines, script has ${segments.length}`);
}
// L01 is no longer narrated: the driver says it in the opener scene (public/voice/faster.wav, the word at 0.9 s).
Object.assign(segments[0], { start: 0.9, caption: '"Faster."' });
if (voice) voice[0] = 1.0;
const narration = fs.existsSync(`${here}public/voice/narration.wav`);
const theme = { bg: '#0d1117', card: '#161b22', line: '#30363d', ink: '#e6edf3', muted: '#8b949e', bar: '#010409',
  blue: '#58a6ff', green: '#2ea043', red: '#da3633', amber: '#d29922' };
fs.writeFileSync(`${here}src/data.json`, JSON.stringify({ theme, narration, segments, voice, captions: captions(segments, voice) }, null, 1));
console.log(`${segments.length} lines, ${voice ? 'voiced lengths' : 'slot lengths'}, narration ${narration ? 'on' : 'missing'}`);
