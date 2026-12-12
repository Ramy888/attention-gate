import React from 'react';
import { AbsoluteFill, Audio, Composition, Sequence, staticFile } from 'remotion';
import { Breadth, Checker, Close, Doors, Faults, Load, Proof, Question, Timing } from './cards';
import { Captions, CrossFade, D, LowerThird, Mark, Rect, Shot, T } from './kit';
import { LogoIntro } from './logo';

const FPS = 30;
const line = (n: number) => D.segments[n - 1].start as number;
const END = D.segments[D.segments.length - 1].end as number;
const HOLD = 7; // end card
const INTRO = 45; // frames of logo, then the narrated question; the timeline is shifted by both
const QUESTION = 186; // question.wav: 0.36-5.63 s of speech
const f = (s: number) => Math.round(s * FPS);

// Hero stills are 1280x800 fitted to the 1920x960 stage (x1.2, 192 px each side); the diagram is 1600x1000 (x0.96).
const hero = (x: number, y: number, w: number, h: number): Rect => ({ x: 192 + x * 1.2, y: y * 1.2, w: w * 1.2, h: h * 1.2 });
const dia = (x: number, y: number, w: number, h: number): Rect => ({ x: 192 + x * 0.96, y: y * 0.96, w: w * 0.96, h: h * 0.96 });
const call = (from: number, to: number, rect: Rect, label?: string): Mark => ({ kind: 'callout', from, to, rect, label });
const VERDICT = hero(482, 424, 736, 84);
const STRIP = hero(490, 236, 720, 130);

type Scene = { id: string; at: number; el: (beats: number[]) => React.ReactElement; beats?: number[]; third?: string };
// Every scene starts from a narration line, so moving a line in narration.json moves its picture.
const starts: Scene[] = [
  // AI-generated driver shot (Seedance, Ramy's face and voice); the car screen carries the real hero render of
  // replay-A-go, 55.6-60.7 s of log time, where "faster" is declined for looking away (same request as the next shot).
  { id: 'opener', at: 0, third: 'Dramatization · the screen shows a real replay', el: () => <Shot src="opener.mp4" what="" /> },
  { id: 'declined', at: line(2) - 0.3, el: () => <Shot src="declined-away.png" what="" marks={[call(0.4, 3.2, VERDICT)]} /> },
  // Avatar clips (LatentSync on the narration) start exactly on their line, so the lips stay on the voice.
  { id: 'avatar-L03', at: line(3), third: 'Attention Gate · runs on QNX 8.0', el: () => <Shot src="avatar-L03.mp4" what="" /> },
  { id: 'allowed', at: line(3) + 4.1, el: () => <Shot src="allowed-faster.png" what="" marks={[call(0.2, 2.3, VERDICT), { ...call(2.6, 8.2, STRIP, 'from the first word to the decision'), below: true }]} /> },
  { id: 'slower', at: line(5) - 0.3, el: () => <Shot src="slower-reduces.png" what="" marks={[call(0.3, 3.2, VERDICT)]} /> },
  { id: 'qnx-live', at: line(6) - 0.3, third: 'Live on QNX 8.0 Screen, in a UTM VM', el: () => <Shot src="qnx-screen.mp4" what="" /> },
  { id: 'timing', at: line(7) - 0.3, el: () => <Timing /> },
  { id: 'window', at: line(8) - 0.3, el: () => <Shot src="declined-away.png" what="" marks={[call(0.4, 3.4, hero(545, 236, 95, 80), 'voice onset'), call(3.6, 7.0, hero(1092, 236, 100, 80), 'decision')]} /> },
  { id: 'faults', at: line(9) - 0.3, el: () => <Faults /> },
  { id: 'proof', at: line(10) - 0.3, beats: [line(11), line(12)], el: (b) => <Proof beats={b} /> },
  { id: 'qnx-desktop', at: line(13) - 0.3, el: () => <Shot src="qnx-desktop.png" what="" /> },
  { id: 'diagram', at: line(13) + 3.5, el: () => <Shot src="diagram.png" what="" marks={[
    call(1.0, 6.2, dia(1000, 480, 230, 160), 'the decision: plain C'),
    call(6.6, 10.6, dia(1000, 200, 230, 130), 'resource manager'),
    call(10.8, 14.8, dia(590, 515, 410, 60), 'message passing'),
    call(15.0, 20.0, dia(1000, 480, 230, 160), 'every wait has a timeout'),
  ]} /> },
  { id: 'load', at: line(15) - 0.3, beats: [line(16)], el: (b) => <Load beats={b} /> },
  { id: 'doors', at: line(17) - 0.3, el: () => <Doors /> },
  { id: 'checker', at: line(18) - 0.3, el: () => <Checker /> },
  { id: 'breadth', at: line(19) - 0.3, el: () => <Breadth /> },
  { id: 'avatar-L20', at: line(20), el: () => <Shot src="avatar-L20.mp4" what="" /> },
  { id: 'close', at: line(20) + 4.7, beats: [line(20) + 4.7], el: (b) => <Close beats={b} /> },
];
const total = f(END + HOLD); // the timeline after the intro
export const scenes = starts.map((s, i) => ({ ...s, from: f(s.at), to: i + 1 < starts.length ? f(starts[i + 1].at) : total }));
if (scenes.some((s) => s.to <= s.from)) throw new Error('scene order broken: ' + scenes.filter((s) => s.to <= s.from).map((s) => s.id).join());

const Demo: React.FC = () => (
  <AbsoluteFill style={{ background: T.bar }}>
    <Sequence name="logo" durationInFrames={INTRO + 10}><LogoIntro len={INTRO + 10} /></Sequence>
    <Sequence name="question" from={INTRO} durationInFrames={QUESTION + 10}>
      <CrossFade><Question /></CrossFade>
      <Audio src={staticFile('voice/question.wav')} />
    </Sequence>
    <Sequence name="timeline" from={INTRO + QUESTION}>
    {scenes.map((s, i) => {
      const len = s.to - s.from + (i + 1 < scenes.length ? 10 : 0); // stays under the next scene while it fades in
      return (
        <Sequence key={s.id} name={s.id} from={s.from} durationInFrames={len}>
          <CrossFade>
            {s.el((s.beats ?? []).map((b) => f(b) - s.from))}
            {s.third ? <LowerThird text={s.third} from={20} to={Math.min(s.to - s.from, 170)} /> : null}
          </CrossFade>
        </Sequence>
      );
    })}
    <Captions />
    {/* L01 is spoken in the opener scene ("Faster."), so the narrated L01 is muted. */}
    <Audio src={staticFile('voice/faster.wav')} />
    {D.narration ? <Audio src={staticFile('voice/narration.wav')} volume={(fr) => (fr < f(line(2)) - 3 ? 0 : 1)} /> : null}
    </Sequence>
  </AbsoluteFill>
);

export const Root: React.FC = () => <Composition id="Demo" component={Demo} width={1920} height={1080} fps={FPS} durationInFrames={INTRO + QUESTION + total} />;
