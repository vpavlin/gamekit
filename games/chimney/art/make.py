#!/usr/bin/env python3
"""Proof of Present's pictures: writes the SVGs here and renders them to ../ui/qml/img (and both icons).
usage: art/make.py RSVG_CONVERT"""
import math, random, subprocess, sys, os
here = os.path.dirname(os.path.abspath(__file__)); out = os.path.join(here, "../ui/qml/img"); os.makedirs(out, exist_ok=True)
R = random.Random(24)
def svg(name, w, h, body, px, defs="", to=None):
    s = f'<svg xmlns="http://www.w3.org/2000/svg" width="{w}" height="{h}" viewBox="0 0 {w} {h}"><defs>{defs}</defs>{body}</svg>'
    p = os.path.join(here, name + ".svg"); open(p, "w").write(s)
    for t, x in (to or [(os.path.join(out, name + ".png"), px)]):
        subprocess.check_call([sys.argv[1], "-w", str(x), p, "-o", t])
def grad(i, stops, x2=0, y2=1):
    return f'<linearGradient id="{i}" x1="0" y1="0" x2="{x2}" y2="{y2}">' + "".join(f'<stop offset="{o}" stop-color="{c}" stop-opacity="{a}"/>' for o, c, a in stops) + "</linearGradient>"

# ── the sleigh with Santa and the sack (46 x 40, facing right; its runners at the bottom)
SLEIGH_DEFS = grad("body", [(0, "#e2434b", 1), (1, "#8f1624", 1)]) + grad("sack", [(0, "#b98a55", 1), (1, "#7c5730", 1)]) + grad("gold", [(0, "#ffe9a8", 1), (1, "#d99a2b", 1)])
SLEIGH = '''
<path d="M5 17 C1 9 6 3 13 5 C20 1 25 8 22 17 Z" fill="url(#sack)"/><path d="M10 5.5 q3 -4 6 0" stroke="#5e4022" stroke-width="1.6" fill="none"/>
<rect x="4.5" y="8" width="6.5" height="6.5" rx=".8" fill="#4fc08d" transform="rotate(-14 8 11)"/><path d="M4.6 11.8 l6.4 -1.5 M7 8.2 l1.6 6.2" stroke="#fff3c9" stroke-width="1.1"/>
<rect x="14.4" y="2.6" width="6" height="6" rx=".8" fill="#6aa8ff" transform="rotate(12 17 5)"/><path d="M14.2 5 l6 1.2 M17.8 2.4 l-1.2 6" stroke="#ffd2dc" stroke-width="1.1"/>
<path d="M23 20 C22.5 12 26 10 29.5 10.4 C34 11 35 16 34.5 22 Z" fill="#d42f3c"/><path d="M31.5 13.6 l6.6 3.4" stroke="#d42f3c" stroke-width="3.6" stroke-linecap="round"/><circle cx="38.6" cy="17.2" r="1.9" fill="#3b2a24"/>
<path d="M24.6 19.6 h10" stroke="#2a1c1a" stroke-width="1.8"/><rect x="29" y="18.6" width="2.4" height="2.1" fill="url(#gold)"/>
<circle cx="30" cy="8" r="3.7" fill="#f6c9a5"/><path d="M27.2 8.6 C27 14 33.4 14.6 34.4 9.4 C32.6 10.6 30.4 10 29.6 8.8 Z" fill="#fff"/><circle cx="33.7" cy="7.8" r="1" fill="#ef8d7e"/><circle cx="31.9" cy="6.9" r=".55" fill="#222"/>
<path d="M26 6.4 C26 1.4 31.6 .8 33.4 5 Z" fill="#d42f3c"/><path d="M27 3.2 C23 1.8 21.6 4 20.8 7" stroke="#d42f3c" stroke-width="2.7" fill="none" stroke-linecap="round"/><circle cx="20.6" cy="7.6" r="1.7" fill="#fff"/><path d="M25.6 6.4 L33.9 5.2" stroke="#fff" stroke-width="2.1" stroke-linecap="round"/>
<path d="M2 15 C1 26 6 31 14 31 L35 31 C42 31 45 25 43 18 C42.4 15.4 39 15.6 39.4 18.2 C39.6 21 38 22.4 35 22.4 L15 21.6 C10 21.4 8.6 18.6 7.6 14.6 C6.8 11.8 2.2 12.2 2 15 Z" fill="url(#body)" stroke="#5f0c17" stroke-width=".6"/>
<path d="M4 16 C4.4 24 8 27.6 14 27.8 L35 28 C39.6 28 41.4 24.6 41.2 19.4" stroke="url(#gold)" stroke-width="1.3" fill="none"/><path d="M18 24.8 q2 -2.6 4 0 t4 0 t4 0" stroke="url(#gold)" stroke-width="1" fill="none"/>
<path d="M13 31 v4 M32 31 v4" stroke="#c9912b" stroke-width="1.7"/><path d="M3 34.6 C5 36.6 8 36.4 10 36.4 L38 36.4 C44 36.4 46 32 43.6 29.6" stroke="url(#gold)" stroke-width="1.9" fill="none" stroke-linecap="round"/>'''
svg("sleigh", 48, 40, SLEIGH, 384, SLEIGH_DEFS)

# ── a reindeer (30 x 32), two galloping frames; the leader's nose is drawn by the view
def deer(legs):
    return '''<g stroke="#5a3a22" stroke-width="1.9" stroke-linecap="round" fill="none">%s</g>
<path d="M4 16 C4 11.4 9 11 14 11.6 C17.6 12 19 9.6 20.6 7.8 L24.4 9.8 C23.4 14 22.4 18.4 18 19.6 C13 20.8 4.6 21.4 4 16 Z" fill="#8a5a33"/><path d="M8 18.6 C12 20.4 17 19.6 20 17" stroke="#b98556" stroke-width="1.6" fill="none"/>
<ellipse cx="24.4" cy="8" rx="4.1" ry="2.7" transform="rotate(16 24.4 8)" fill="#93623a"/><path d="M21 6.4 l-2.8 -1.4 2 3 z" fill="#7a4c2a"/><circle cx="24.4" cy="7" r=".65" fill="#1d120b"/><circle cx="28.2" cy="9" r=".95" fill="#2a1a12"/>
<path d="M21.8 5.4 C20 3.4 20.4 1.6 18.6 .6 M20.7 3 L17.6 3.4 M22.8 5.2 C22.2 3 23.6 1.8 23.2 .4 M22.9 2.8 L25.4 1.6" stroke="#d9bf95" stroke-width="1" fill="none" stroke-linecap="round"/>
<path d="M3.8 14.4 l-2.4 -1.6" stroke="#f1e4d2" stroke-width="1.9" stroke-linecap="round"/><path d="M12 11.4 C11 14.6 11.6 18 13 20" stroke="#d2333f" stroke-width="1.6" fill="none"/><circle cx="12.9" cy="20.2" r="1.1" fill="#ffd56a"/>''' % legs
svg("deer0", 30, 28, deer('<path d="M7 18 l-4 4 -1.6 3.6 M9 19 l-1 5 -2.6 2.4 M17 18.6 l4.6 3 3.4 -1 M19 17.4 l5 1.4 2.6 2.8"/>'), 240)
svg("deer1", 30, 28, deer('<path d="M7 18 l1.4 4.4 3 2.4 M9 19 l3.6 3.6 1 3.4 M17 18.6 l-2 4.4 -2.6 1.6 M19 17.4 l.6 5 -2.4 2.6"/>'), 240)

# ── a goose (26 x 20), facing left, three wing positions; a scarf, it is cold up there
def goose(wing):
    return f'''<path d="M9 12 C13 9.4 20 10 24.6 13 C20 16.4 12 16.4 9 12 Z" fill="#e9edf5"/><path d="M10.4 12.6 C7.4 11.8 6 10.4 4.8 9.6" stroke="#e9edf5" stroke-width="2.5" stroke-linecap="round" fill="none"/><circle cx="4.4" cy="9.2" r="1.9" fill="#f5f7fb"/><path d="M3 8.8 L0 9.9 L3 10.3 Z" fill="#ff9d3c"/><circle cx="4" cy="8.8" r=".45" fill="#111"/>
<path d="M7.4 9.6 l-1.5 3" stroke="#e2434b" stroke-width="1.9" stroke-linecap="round"/><path d="M6.8 12 l2.4 2.6" stroke="#e2434b" stroke-width="1.3" stroke-linecap="round"/><path d="{wing}" fill="#aab6cd" stroke="#8b98b2" stroke-width=".4"/>'''
svg("goose0", 26, 20, goose("M12 12 C12 7 15 2 21 .6 C20 5 19.6 9 19 12.6 Z"), 208)
svg("goose1", 26, 20, goose("M12 12 C14 10 19 8 25 8.6 C22 10.6 20.4 12 19 13 Z"), 208)
svg("goose2", 26, 20, goose("M12 12.4 C13 16 16 18.6 20.6 19.6 C19.8 17 19.6 15 19 12.8 Z"), 208)

# ── presents (14 x 14)
for i, (a, b, r) in enumerate([("#ff5d6c", "#c62339", "#fff0c2"), ("#4fd39a", "#1f8f63", "#ff6b78"), ("#6db1ff", "#2f6fd0", "#ffe07a"), ("#c78bff", "#8140cf", "#d7fbe8")]):
    svg(f"gift{i}", 14, 14, f'<rect x="1.4" y="4.4" width="11.2" height="9" rx="1.2" fill="url(#g)"/><rect x=".8" y="3.6" width="12.4" height="2.8" rx=".8" fill="{a}"/><path d="M7 3.6 V13.4" stroke="{r}" stroke-width="1.9"/><path d="M7 3.8 C3.4 3.6 3 .4 5.2 .6 C6.6 .8 7 2.6 7 3.8 C7 2.6 7.4 .8 8.8 .6 C11 .4 10.6 3.6 7 3.8 Z" fill="none" stroke="{r}" stroke-width="1.2"/>', 112, grad("g", [(0, a, 1), (1, b, 1)]))
svg("chute", 24, 18, '<path d="M1 11 C2 -2 22 -2 23 11 C20.6 9 18 9 16.2 11 C14 8.8 10 8.8 7.8 11 C6 9 3.4 9 1 11 Z" fill="#f4f6ff"/><path d="M7.8 11 C8 5 10 1.6 12 1.2 C14 1.6 16 5 16.2 11 C14 8.8 10 8.8 7.8 11 Z" fill="#e2434b"/><path d="M1 11 L12 18 L23 11 M7.8 11 L12 18 L16.2 11" stroke="#cfd6e8" stroke-width=".5" fill="none"/>', 192)

# ── the backdrop
moon = "".join(f'<circle cx="{x}" cy="{y}" r="{r}" fill="#d8d3bd" opacity=".55"/>' for x, y, r in [(48, 50, 6), (66, 44, 3.4), (60, 66, 8), (44, 70, 3), (74, 60, 4)])
svg("moon", 120, 120, f'<circle cx="60" cy="60" r="60" fill="url(#h)"/><circle cx="60" cy="60" r="27" fill="#fbf6dd"/>{moon}', 480,
    '<radialGradient id="h"><stop offset=".42" stop-color="#fff6cf" stop-opacity=".5"/><stop offset="1" stop-color="#fff6cf" stop-opacity="0"/></radialGradient>')
svg("glow", 120, 60, '<ellipse cx="60" cy="30" rx="60" ry="30" fill="url(#h)"/>', 240,
    '<radialGradient id="h"><stop offset="0" stop-color="#ffdf80" stop-opacity=".62"/><stop offset=".45" stop-color="#ffd76a" stop-opacity=".26"/><stop offset="1" stop-color="#ffd76a" stop-opacity="0"/></radialGradient>')
svg("stars", 640, 300, "".join(f'<circle cx="{R.uniform(2,638):.1f}" cy="{R.uniform(0,1)**1.5*290+3:.1f}" r="{R.choice([.5,.6,.8,1.1]):.1f}" fill="{R.choice(["#fff","#cfe0ff","#ffeccc"])}" opacity="{R.uniform(.35,.95):.2f}"/>' for _ in range(150)), 1920)
svg("aurora", 640, 200, "".join(f'<path d="{"M0 "+str(150-i*14)}' + "".join(f" L{x} {110 - i*13 + 26*math.sin(2*math.pi*x/640*(1+i%2)+i):.1f}" for x in range(0, 641, 20)) + "".join(f" L{x} {190 - i*13 + 18*math.sin(2*math.pi*x/640*(1+i%2)+i):.1f}" for x in range(640, -1, -20)) + f' Z" fill="url(#a{i%2})" opacity=".5"/>' for i in range(3)), 1280,
    grad("a0", [(0, "#46ffb0", 0), (.6, "#46ffb0", .4), (1, "#46ffb0", 0)]) + grad("a1", [(0, "#9a7bff", 0), (.6, "#9a7bff", .4), (1, "#9a7bff", 0)]))
def wave(w, base, amps, step=10):
    return [(x, base - sum(a * math.sin(2 * math.pi * k * x / w + ph) for a, k, ph in amps)) for x in range(0, w + 1, step)]
def area(pts, w, h, fill): return "M0 %d " % h + " ".join(f"L{x} {y:.1f}" for x, y in pts) + f" L{w} {h} Z"
W = 960
far = wave(W, 74, [(26, 2, .4), (12, 5, 1.9), (5, 9, .7)])
svg("hills", W, 130, f'<path d="{area(far, W, 130, "")}" fill="url(#f)"/>' + "".join(f'<path d="M{x-9} {y+4:.1f} L{x} {y-1:.1f} L{x+9} {y+4:.1f} Z" fill="#fff" opacity=".16"/>' for x, y in far[4:-4:7]), 1920, grad("f", [(0, "#3f4f8c", 1), (1, "#27336a", 1)]))
b = f'<path d="{area(wave(W, 96, [(6, 2, 1.1), (3, 5, .3)]), W, 130, "")}" fill="#1b2450"/>'; x = 6
while x < W - 40:
    w = R.randint(14, 30); h = R.randint(20, 52); y = 104 - h
    roof = R.random()
    b += f'<rect x="{x}" y="{y}" width="{w}" height="{h+26}" fill="#19214a"/>'
    if roof < .6: b += f'<path d="M{x-2} {y+.5} L{x+w/2} {y-10} L{x+w+2} {y+.5} Z" fill="#c6d2f2" opacity=".5"/><path d="M{x-1} {y+3} L{x+w/2} {y-6} L{x+w+1} {y+3} Z" fill="#19214a"/>'
    elif roof < .7: b += f'<path d="M{x+w/2-4} {y+1} L{x+w/2} {y-26} L{x+w/2+4} {y+1} Z" fill="#19214a"/>'
    else: b += f'<rect x="{x-1}" y="{y-1.6}" width="{w+2}" height="2.4" fill="#c6d2f2" opacity=".5"/>'
    for wy in range(int(y) + 7, int(y) + h - 2, 9):
        for wx in range(x + 4, x + w - 5, 7):
            if R.random() < .42: b += f'<rect x="{wx}" y="{wy}" width="3" height="4.2" fill="#ffcf73" opacity="{R.uniform(.45,.9):.2f}"/>'
    x += w + R.randint(1, 12)
svg("town", W, 130, b, 1920)
svg("snow", 256, 256, "".join(f'<circle cx="{R.uniform(3,253):.1f}" cy="{R.uniform(3,253):.1f}" r="{R.choice([.7,1,1.3,1.9]):.1f}" fill="#fff" opacity="{R.uniform(.35,.9):.2f}"/>' for _ in range(46)), 512)
gp = wave(W, 7, [(2.2, 4, 0), (1.4, 9, 1)])
svg("ground", W, 40, f'<path d="{area(gp, W, 40, "")}" fill="url(#s)"/>' + "".join(f'<ellipse cx="{R.uniform(20,W-20):.0f}" cy="{R.uniform(16,34):.0f}" rx="{R.uniform(8,26):.0f}" ry="1.4" fill="#93a6d6" opacity=".35"/>' for _ in range(40)), 1920, grad("s", [(0, "#f3f6ff", 1), (.35, "#c4d1f3", 1), (1, "#7f92c8", 1)]))
def tree(x, y, s, c="#1f6b4c"):
    t = f'<rect x="{x-2*s}" y="{y-6*s}" width="{4*s}" height="{6*s}" fill="#5b3a22"/>'
    for k, (w, h) in enumerate([(17, 20), (14, 18), (10, 16)]):
        yy = y - 5 * s - k * 11 * s
        t += f'<path d="M{x-w*s} {yy} L{x} {yy-h*s} L{x+w*s} {yy} Q{x} {yy+3*s} {x-w*s} {yy} Z" fill="{c}"/><path d="M{x-w*s*.45} {yy-h*s*.55} L{x} {yy-h*s} L{x+w*s*.45} {yy-h*s*.55} Q{x+w*s*.2} {yy-h*s*.38} {x} {yy-h*s*.52} Q{x-w*s*.2} {yy-h*s*.38} {x-w*s*.45} {yy-h*s*.55} Z" fill="#f2f6ff"/>'
    return t
lights = "".join(f'<circle cx="{x}" cy="{y}" r="1.3" fill="{c}"/>' for x, y, c in [(22, 45, "#ffd35e"), (32, 47, "#ff6673"), (26, 34, "#7ad0ff"), (33, 36, "#ffd35e"), (28, 25, "#ff6673"), (38, 46, "#7ad0ff"), (17, 47, "#7ad0ff")])
star = '<path d="M28 3 l1.5 3.4 3.7 .4 -2.8 2.4 .9 3.6 -3.3 -1.9 -3.3 1.9 .9 -3.6 -2.8 -2.4 3.7 -.4 Z" fill="#ffe27a"/>'
snowman = '<circle cx="76" cy="50" r="8" fill="#eef3ff"/><circle cx="76" cy="38" r="5.6" fill="#f7f9ff"/><path d="M70.6 34 h10.8 M72.6 34 v-6 h6.8 v6" fill="#2b2f45" stroke="#2b2f45" stroke-width="1.6"/><path d="M76 38.6 l-7 1.2 7 .8 Z" fill="#ff9a3c"/><circle cx="74" cy="36.8" r=".7" fill="#222"/><path d="M71 42.6 q5 2.6 10 0" stroke="#e2434b" stroke-width="2.2" fill="none"/>'
svg("park", 96, 60, tree(28, 58, 1.0) + lights + star + tree(54, 58, .62, "#1a5a45") + snowman, 480)

# ── the icon: the moon, the sleigh in front of it, a present falling into a chimney
icon = f'''<rect width="256" height="256" rx="56" fill="url(#n)"/><circle cx="168" cy="84" r="58" fill="#fbf3cf"/><circle cx="168" cy="84" r="74" fill="#fbf3cf" opacity=".14"/>
<g fill="#fff" opacity=".9"><circle cx="34" cy="40" r="3"/><circle cx="70" cy="26" r="2"/><circle cx="236" cy="150" r="3"/><circle cx="26" cy="120" r="2.4"/><circle cx="222" cy="22" r="2.4"/><circle cx="60" cy="150" r="2.6"/></g>
<g transform="translate(26 26) scale(3.5)">{SLEIGH}</g>
<g transform="translate(116 170) rotate(12 14 14) scale(2.3)"><rect x="1.4" y="4.4" width="11.2" height="9" rx="1.2" fill="#4fd39a"/><rect x=".8" y="3.6" width="12.4" height="2.8" rx=".8" fill="#7be8b9"/><path d="M7 3.6 V13.4" stroke="#ff6b78" stroke-width="1.9"/><path d="M7 3.8 C3.4 3.6 3 .4 5.2 .6 C6.6 .8 7 2.6 7 3.8 C7 2.6 7.4 .8 8.8 .6 C11 .4 10.6 3.6 7 3.8 Z" fill="none" stroke="#ff6b78" stroke-width="1.2"/></g>
<clipPath id="r"><rect width="256" height="256" rx="56"/></clipPath><g clip-path="url(#r)"><rect x="106" y="214" width="52" height="60" fill="#b5503f"/><path d="M106 228 h52 M106 242 h52 M123 214 v14 M141 228 v14 M123 242 v14" stroke="#7d3126" stroke-width="3"/><rect x="99" y="207" width="66" height="12" rx="6" fill="#fff"/><path d="M-10 262 L60 236 Q132 226 204 236 L266 262 Z" fill="#eef3ff"/></g>'''
svg("icon", 256, 256, icon, 256, SLEIGH_DEFS + grad("n", [(0, "#1c2560", 1), (1, "#4a4fa8", 1)]), [(os.path.join(here, "../ui/icon.png"), 256), (os.path.join(here, "../core/icon.png"), 256)])
