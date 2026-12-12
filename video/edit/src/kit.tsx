// Adapted from the Kiroween video kit: hero palette, IBM Plex Sans, stills instead of screen recordings.
import React from 'react';
import { AbsoluteFill, cancelRender, continueRender, delayRender, Easing, Img, interpolate, OffthreadVideo, staticFile, useCurrentFrame, useVideoConfig } from 'remotion';
import data from './data.json';

export const D = data as any;
export const T = D.theme as Record<string, string>;
const font = (family: string, file: string, weight: string) => {
  const handle = delayRender(`font ${file}`);
  const face = new FontFace(family, `url(${staticFile(`fonts/${file}.ttf`)}) format('truetype')`, { weight });
  face.load().then(() => { (document.fonts as any).add(face); continueRender(handle); }, (e) => cancelRender(e));
  return family;
};
font('Plex', 'IBMPlexSans-Regular', '400');
font('Plex', 'IBMPlexSans-SemiBold', '600');
font('Plex', 'IBMPlexSans-Bold', '700');
export const F = { ui: 'Plex', mono: 'Menlo, monospace' };
export const BAND = 120; // caption band; everything else lives in the 960 px above it
export const STAGE = 1080 - BAND;
const ease = Easing.bezier(0.22, 1, 0.36, 1);
const clamp = { extrapolateLeft: 'clamp', extrapolateRight: 'clamp' } as const;
export const ramp = (f: number, at: number, dur = 12) => interpolate(f, [at, at + dur], [0, 1], { ...clamp, easing: ease });

export const CrossFade: React.FC<{ children: React.ReactNode }> = ({ children }) => {
  const f = useCurrentFrame();
  return <AbsoluteFill style={{ opacity: interpolate(f, [0, 10], [0, 1], clamp), height: STAGE, bottom: 'auto' }}>{children}</AbsoluteFill>;
};

export const In: React.FC<{ at?: number; children: React.ReactNode; style?: React.CSSProperties }> = ({ at = 0, children, style }) => {
  const k = ramp(useCurrentFrame(), at);
  return <div style={{ opacity: k, transform: `translateY(${(1 - k) * 24}px)`, ...style }}>{children}</div>;
};

export const Card: React.FC<{ title: string; children: React.ReactNode; source?: string }> = ({ title, children, source }) => (
  <AbsoluteFill style={{ background: T.bg, height: STAGE, padding: '56px 72px 0', fontFamily: F.ui, color: T.ink, fontSize: 38, lineHeight: 1.35 }}>
    <In><h1 style={{ margin: '0 0 40px', fontWeight: 700, fontSize: 68, lineHeight: 1.1, letterSpacing: '-0.01em' }}>{title}</h1></In>
    {children}
    {source ? <div style={{ position: 'absolute', left: 72, bottom: 22, fontFamily: F.mono, fontSize: 22, color: T.muted }}>{source}</div> : null}
  </AbsoluteFill>
);

export const NumberCard: React.FC<{ value: string; label: string; at?: number; size?: number; color?: string }> = ({ value, label, at = 0, size = 128, color }) => (
  // Ratios never count up: a half-way "x of y" would be a false number on screen.
  <In at={at} style={{ flex: 1 }}>
    <div style={{ fontWeight: 700, fontSize: size, lineHeight: 1.05, color: color ?? T.blue, whiteSpace: 'nowrap' }}>{value}</div>
    <div style={{ fontSize: 34, fontWeight: 600, color: T.ink, marginTop: 8 }}>{label}</div>
  </In>
);

export const LowerThird: React.FC<{ text: string; from: number; to: number }> = ({ text, from, to }) => {
  const f = useCurrentFrame();
  const k = Math.min(ramp(f, from, 8), 1 - ramp(f, to - 8, 8));
  return k <= 0 ? null : (
    <div style={{ position: 'absolute', left: 64, bottom: 32, opacity: k, transform: `translateY(${(1 - k) * 16}px)`, background: T.bar, color: T.ink, fontFamily: F.ui, fontWeight: 600, fontSize: 34, padding: '12px 32px 12px 26px', borderLeft: `6px solid ${T.blue}`, borderRadius: 10 }}>{text}</div>
  );
};

export type Line = { text: string; prompt?: boolean; color?: string; at: number };
export const Terminal: React.FC<{ lines: Line[]; cps?: number; size?: number }> = ({ lines, cps = 70, size = 32 }) => {
  const f = useCurrentFrame();
  return (
    <div style={{ background: '#010409', border: `2px solid ${T.line}`, borderRadius: 16, padding: '28px 40px', fontFamily: F.mono, fontVariantLigatures: 'none', fontSize: size, lineHeight: 1.45, color: T.ink }}>
      {lines.map((l, i) => {
        const n = Math.max(0, Math.floor(((f - l.at) / 30) * cps));
        const shown = l.prompt ? l.text.slice(0, n) : f >= l.at ? l.text : '';
        return <div key={i} style={{ position: 'relative', minHeight: '1.45em', color: l.color, whiteSpace: 'pre' }}>
          <span style={{ visibility: 'hidden' }}>{l.prompt ? '$ ' : ''}{l.text}</span>
          <span style={{ position: 'absolute', inset: 0 }}>{l.prompt && f >= l.at ? <span style={{ color: T.blue }}>$ </span> : null}{shown}</span>
        </div>;
      })}
    </div>
  );
};

export type Rect = { x: number; y: number; w: number; h: number };
export type Mark = { kind: 'zoom' | 'callout'; from: number; to: number; rect: Rect; scale?: number; label?: string; below?: boolean };

export const Callout: React.FC<{ mark: Mark }> = ({ mark: { rect: r, from, to, label, below } }) => {
  const { fps } = useVideoConfig();
  const f = useCurrentFrame();
  const k = Math.min(ramp(f, from * fps, 10), 1 - ramp(f, to * fps - 8, 8));
  if (k <= 0) return null;
  const len = 2 * (r.w + r.h);
  return (
    <AbsoluteFill style={{ opacity: k, height: STAGE }}>
      <svg width={1920} height={STAGE} style={{ position: 'absolute' }}>
        <path fillRule="evenodd" fill="rgba(1,4,9,.55)" d={`M0 0H1920V${STAGE}H0Z M${r.x - 10} ${r.y - 10}h${r.w + 20}v${r.h + 20}h${-r.w - 20}Z`} />
        <rect x={r.x - 10} y={r.y - 10} width={r.w + 20} height={r.h + 20} rx={12} fill="none" stroke={T.amber} strokeWidth={5} strokeDasharray={len + 80} strokeDashoffset={(1 - k) * len} />
      </svg>
      {label ? <div style={{ position: 'absolute', left: Math.min(r.x - 10, 1300), top: below || r.y <= 90 ? r.y + r.h + 24 : r.y - 78, background: T.amber, color: '#0d1117', fontFamily: F.ui, fontWeight: 700, fontSize: 34, padding: '6px 20px', borderRadius: 10, whiteSpace: 'nowrap' }}>{label}</div> : null}
    </AbsoluteFill>
  );
};

/** A still or clip from public/footage fitted to the stage, with zooms and callouts (rects in stage pixels, times in s). */
export const Shot: React.FC<{ src?: string; what: string; marks?: Mark[]; startFrom?: number }> = ({ src, what, marks = [], startFrom = 0 }) => {
  const { fps } = useVideoConfig();
  const f = useCurrentFrame();
  const zoom = marks.find((m) => m.kind === 'zoom' && f >= m.from * fps && f <= m.to * fps + 16);
  const k = zoom ? Math.min(ramp(f, zoom.from * fps, 20), 1 - ramp(f, zoom.to * fps, 16)) : 0;
  const scale = 1 + (Math.min(zoom?.scale ?? 1.6, 2.2) - 1) * k;
  const origin = zoom ? `${zoom.rect.x + zoom.rect.w / 2}px ${zoom.rect.y + zoom.rect.h / 2}px` : '50% 50%';
  const fit: React.CSSProperties = { width: 1920, height: STAGE, objectFit: 'contain' };
  return (
    <AbsoluteFill style={{ height: STAGE, overflow: 'hidden', background: T.bg }}>
      <AbsoluteFill style={{ height: STAGE, transform: `scale(${scale})`, transformOrigin: origin }}>
        {!src ? <Placeholder what={what} /> : src.endsWith('.mp4') ? <OffthreadVideo muted src={staticFile(`footage/${src}`)} startFrom={Math.round(startFrom * fps)} style={fit} /> : <Img src={staticFile(`footage/${src}`)} style={fit} />}
      </AbsoluteFill>
      {marks.filter((m) => m.kind === 'callout').map((m, i) => <Callout key={i} mark={m} />)}
    </AbsoluteFill>
  );
};

const Placeholder: React.FC<{ what: string }> = ({ what }) => (
  <AbsoluteFill style={{ background: `repeating-linear-gradient(45deg, #1f2937 0 40px, ${T.bg} 40px 80px)`, alignItems: 'center', justifyContent: 'center', textAlign: 'center', fontFamily: F.ui, fontWeight: 600, color: T.ink, fontSize: 44 }}>
    <div style={{ background: T.card, border: `3px solid ${T.amber}`, borderRadius: 16, padding: '20px 36px', maxWidth: 1400 }}>PLACEHOLDER (camera session)<br />{what}</div>
  </AbsoluteFill>
);

export const Captions: React.FC = () => {
  const { fps } = useVideoConfig();
  const t = useCurrentFrame() / fps;
  const c = D.captions.find((x: any) => t >= x.start && t < x.end);
  return (
    <div style={{ position: 'absolute', left: 0, right: 0, bottom: 0, height: BAND, background: T.bar, display: 'flex', alignItems: 'center', justifyContent: 'center', textAlign: 'center', color: '#fff', fontFamily: F.ui, fontWeight: 600, fontSize: 40, lineHeight: 1.2, padding: '0 24px', textWrap: 'balance' }}>
      <div style={{ maxWidth: 1250 }}>{c?.text ?? ''}</div>
    </div>
  );
};
