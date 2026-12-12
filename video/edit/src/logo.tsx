import React from 'react';
import { AbsoluteFill, interpolate, useCurrentFrame } from 'remotion';
import { F, T } from './kit';

/** The mark: an eye whose pupil is a gate bar. Green bar = eyes on the road, the gate is open. */
export const Mark: React.FC<{ size: number; draw?: number }> = ({ size, draw = 1 }) => (
  <svg width={size} height={size * 0.62} viewBox="0 0 200 124" fill="none">
    <path d="M8 62 C48 6, 152 6, 192 62 C152 118, 48 118, 8 62 Z" stroke={T.blue} strokeWidth={10}
      strokeLinejoin="round" pathLength={1} strokeDasharray={1} strokeDashoffset={1 - draw} />
    <circle cx={100} cy={62} r={34} stroke={T.blue} strokeWidth={8} opacity={draw} />
    <rect x={91} y={30} width={18} height={64} rx={6} fill={T.green} transform={`scale(1 ${draw})`} style={{ transformOrigin: '100px 62px' }} />
  </svg>
);

export const Lockup: React.FC<{ size: number; draw?: number; tagline?: boolean }> = ({ size, draw = 1, tagline = true }) => (
  <div style={{ display: 'flex', flexDirection: 'column', alignItems: 'center', fontFamily: F.ui, color: T.ink }}>
    <Mark size={size} draw={draw} />
    <div style={{ fontWeight: 700, fontSize: size * 0.42, marginTop: size * 0.12, letterSpacing: -1 }}>Attention Gate</div>
    {tagline ? <div style={{ fontSize: size * 0.17, color: T.muted, marginTop: size * 0.05 }}>a voice command runs only if your eyes stayed on the road</div> : null}
  </div>
);

/** Frame 0 is the finished logo (never a black first frame); it settles, then the cut fades it out. */
export const LogoIntro: React.FC<{ len: number }> = ({ len }) => {
  const f = useCurrentFrame();
  const s = interpolate(f, [0, len], [1, 1.04]);
  const o = interpolate(f, [len - 8, len], [1, 0], { extrapolateLeft: 'clamp', extrapolateRight: 'clamp' });
  return (
    <AbsoluteFill style={{ background: T.bg, alignItems: 'center', justifyContent: 'center', opacity: o }}>
      <div style={{ transform: `scale(${s})` }}><Lockup size={260} /></div>
    </AbsoluteFill>
  );
};
