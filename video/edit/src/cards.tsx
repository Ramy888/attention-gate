// Cards: every number and log line on screen is copied from the repo's evidence (source line at the bottom of each card).
import React from 'react';
import { AbsoluteFill, useCurrentFrame } from 'remotion';
import { Card, F, In, NumberCard, ramp, STAGE, T, Terminal } from './kit';
import { Lockup } from './logo';

type Beats = { beats: number[] };

/** L07: each reading carries its frame's capture time (readings.log, as the resmgr wrote it). */
export const Timing: React.FC = () => (
  <Card title="Every reading keeps its frame's capture time" source="evidence/replay-A-go/readings.log (resmgr log, QNX)">
    <Terminal size={30} lines={[
      { text: 'R obs=87714698 seq=1336 capture_ns=208359396030 accept_ns=209090145402 state=0', at: 10 },
      { text: 'R obs=87714699 seq=1343 capture_ns=209058195043 accept_ns=209704021987 state=0', at: 22 },
      { text: 'R obs=87714700 seq=1349 capture_ns=209658381048 accept_ns=210294663313 state=0', at: 34 },
    ]} />
    <div style={{ display: 'flex', gap: 40, marginTop: 56 }}>
      <NumberCard at={70} size={96} value="capture_ns" label="when the camera took the frame: what the rule checks" />
      <NumberCard at={95} size={96} value="accept_ns" label="when /dev/attention stored it: never used as its age" color={T.muted} />
    </div>
  </Card>
);

/** L09: the fault run, as printed on QNX. */
export const Faults: React.FC = () => (
  <Card title="Missing, late or frozen: a no" source="evidence/faults-frozen/transcript.txt (QNX, Dec 10) · 30/30 passed">
    <Terminal size={28} lines={[
      { text: 'PASS  F3 frozen picture (same pixels, fresh stamps): DECLINE unknown after 0.61 s', at: 6, color: T.ink },
      { text: 'PASS  F1 no new frames: DECLINE stale after 2.74 s', at: 24 },
      { text: 'PASS  F2 old frame re-delivered: DECLINE stale after 2.74 s', at: 42 },
      { text: 'PASS  Watcher crash: DECLINE stale after 2.74 s', at: 60 },
      { text: 'PASS  resmgr hung (SIGSTOP): DECLINE attention-unavailable after 3.03 s', at: 78 },
      { text: 'PASS  Watcher restarted: allowed again', at: 100, color: '#7ee787' },
    ]} />
  </Card>
);

/** L10-L12: held-out D on QNX, against a naive gate on the same logs; the fault run. */
export const Proof: React.FC<Beats> = ({ beats: [naive = 0, faults = 0] }) => (
  <Card title="Held-out session, replayed on QNX" source="tests/qnx/RESULTS.md: session D unloaded, corrected labels · evidence/faults-frozen">
    <div style={{ display: 'flex', gap: 48, marginTop: 30 }}>
      <NumberCard at={8} size={150} value="95 of 96" label="should-refuse commands refused" color={T.green} />
      <NumberCard at={naive} size={150} value="74 of 96" label="a gate that checks only the newest reading" color={T.red} />
    </div>
    <div style={{ display: 'flex', gap: 48, marginTop: 70 }}>
      <NumberCard at={naive + 20} size={96} value="184 of 199" label="should-allow commands allowed" color={T.ink} />
      <NumberCard at={faults} size={96} value="30 of 30" label="faults declined, then recovered" color={T.blue} />
    </div>
  </Card>
);

const Bar: React.FC<{ label: string; pct: number; at: number; color: string; note: string }> = ({ label, pct, at, color, note }) => {
  const k = ramp(useCurrentFrame(), at, 24);
  return (
    <div style={{ display: 'flex', alignItems: 'center', gap: 28, marginBottom: 34 }}>
      <div style={{ width: 420, fontWeight: 600, fontSize: 36 }}>{label}</div>
      <div style={{ width: (pct / 25) * 900 * k, height: 70, background: color, borderRadius: 8 }} />
      <div style={{ fontWeight: 700, fontSize: 52, color, opacity: k }}>{pct.toFixed(1)}%</div>
      <div style={{ fontSize: 28, color: T.muted, opacity: k }}>{note}</div>
    </div>
  );
};

/** L15-L16: the Dec 12 load test on D. */
export const Load: React.FC<Beats> = ({ beats: [safe = 0] }) => (
  <Card title="Four CPU hogs: false declines on held-out D" source="evidence/load-D-prio, evidence/load-D-equal (QNX, Dec 12) · pidin-during.txt">
    <In at={4}><Bar label="no load" pct={7.5} at={8} color={T.muted} note="" /></In>
    <In at={20}><Bar label="QNX priorities" pct={9.5} at={24} color={T.blue} note="Gatekeeper FIFO 30, Bridge FIFO 29" /></In>
    <In at={48}><Bar label="all equal" pct={20.8} at={52} color={T.red} note="everything RR 20" /></In>
    <In at={safe} style={{ marginTop: 40, display: 'flex', alignItems: 'baseline', gap: 30 }}>
      <span style={{ fontWeight: 700, fontSize: 110, color: T.green }}>0</span>
      <span style={{ fontWeight: 600, fontSize: 42 }}>wrong allows in every setting: under load it says no more often, never yes wrongly</span>
    </In>
  </Card>
);

const col = (s: string) => (s.startsWith('REACHED') ? T.red : s.startsWith('REFUSED') ? '#7ee787' : T.muted);
const door = (text: string, at: number) => ({ text, at, color: col(text) });

/** L17: the intruder program before and after the security policy is pushed. */
export const Doors: React.FC = () => (
  <Card title="One security type per process" source="evidence/sealed/doors-before.txt, doors-after.txt · policy/attention_gate.pol">
    <div style={{ display: 'flex', gap: 36 }}>
      <div style={{ flex: 1 }}>
        <In at={4}><div style={{ fontWeight: 700, fontSize: 36, marginBottom: 14 }}>No policy: any user process</div></In>
        <Terminal size={25} cps={200} lines={[door('REACHED attn-write', 10), door('REACHED attn-read', 16), door('REACHED gate', 22), door('REACHED player (the car acted', 28), { text: '        on a forged FASTER)', at: 28, color: T.red }]} />
      </div>
      <div style={{ flex: 1 }}>
        <In at={90}><div style={{ fontWeight: 700, fontSize: 36, marginBottom: 14 }}>Policy pushed: the same program</div></In>
        <Terminal size={25} cps={200} lines={[door('REFUSED attn-write', 96), door('REFUSED attn-read', 102), door('REFUSED gate', 108), door('REFUSED player', 114), { text: 'only gate_t reaches the car', at: 150, color: T.blue }]} />
      </div>
    </div>
    <In at={170} style={{ marginTop: 26, fontSize: 28, color: T.muted }}>Limit: a root process started without a type is not covered on this stock image (README).</In>
  </Card>
);

/** L18: the independent Checker over the QNX logs, and the forgery test. */
export const Checker: React.FC = () => (
  <Card title="An independent Checker re-verifies every decision" source="make judge · tools/checker/check.py · tools/checker/tamper_test.sh">
    <Terminal size={27} cps={200} lines={[
      { text: 'make judge', prompt: true, at: 6 },
      { text: 'Checker evidence/load-D-equal/: decisions 291 ... violations: 0', at: 24 },
      { text: 'Checker evidence/replay-D-none/: decisions 340 ... violations: 0', at: 30 },
      { text: 'Checker evidence/sealed-live/: decisions 96 ... violations: 0', at: 36 },
      { text: 'caught  a decline rewritten as ALLOW', at: 70, color: '#7ee787' },
      { text: 'caught  an AWAY reading deleted from the resmgr log', at: 80, color: '#7ee787' },
      { text: 'caught  an action logged after its deadline', at: 90, color: '#7ee787' },
      { text: '... 6 of 6 forged logs caught', at: 104, color: '#7ee787' },
    ]} />
  </Card>
);

/** L19: the same gate elsewhere. Cut first if over time. */
export const Breadth: React.FC = () => (
  <Card title="Any command that should run only while someone is watching">
    <div style={{ display: 'flex', gap: 40, marginTop: 60 }}>
      {['a robot\'s "go"', 'starting a pump', 'moving a crane'].map((t, i) => (
        <In key={t} at={10 + i * 14} style={{ flex: 1 }}>
          <div style={{ background: T.card, border: `3px solid ${T.line}`, borderRadius: 20, padding: '70px 30px', textAlign: 'center', fontWeight: 700, fontSize: 50 }}>{t}</div>
        </In>
      ))}
    </div>
  </Card>
);

/** L20 and the hold: the line, then the end card. */
export const Close: React.FC<Beats> = ({ beats: [end = 150] }) => {
  const f = useCurrentFrame();
  const k = ramp(f, end, 16);
  return (
    <AbsoluteFill style={{ background: T.bg, height: STAGE, fontFamily: F.ui, color: T.ink, alignItems: 'center', justifyContent: 'center', textAlign: 'center' }}>
      <div style={{ opacity: 1 - k, position: 'absolute', fontWeight: 700, fontSize: 84, lineHeight: 1.2 }}>
        <In at={4}>AI watches the driver.</In><In at={40}><span style={{ color: T.blue }}>A plain C rule on QNX decides.</span></In>
      </div>
      <div style={{ opacity: k, position: 'absolute' }}>
        <Lockup size={200} draw={ramp(f, end, 30)} tagline={false} />
        <div style={{ fontSize: 40, color: T.muted, marginTop: 10 }}>QNX Global Hackathon · Automotive &amp; Mobility</div>
        <div style={{ fontSize: 34, marginTop: 50, color: T.blue }}>QNX 8.0 · resource manager · message passing · real-time priorities · security policy · Screen</div>
        <div style={{ fontFamily: F.mono, fontSize: 34, marginTop: 40 }}>github.com/Ramy888/attention-gate</div>
      </div>
    </AbsoluteFill>
  );
};

export const stage = STAGE;

/** Before the opener: the question the video answers, in Ramy's voice (public/voice/question.wav: the second
 *  sentence starts at 4.0 s). The card text is the caption. */
export const Question: React.FC = () => (
  <AbsoluteFill style={{ background: T.bg, fontFamily: F.ui, color: T.ink, alignItems: 'center', justifyContent: 'center', textAlign: 'center', padding: '0 160px' }}>
    <In at={8}><div style={{ fontSize: 64, fontWeight: 600, lineHeight: 1.25 }}>Cars today keep voice assistants away from driving.</div></In>
    <In at={118}><div style={{ fontSize: 76, fontWeight: 700, lineHeight: 1.2, color: T.blue, marginTop: 56 }}>What would it take to let one listen?</div></In>
  </AbsoluteFill>
);
