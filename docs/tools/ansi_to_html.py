#!/usr/bin/env python3
"""Turn a recorded dashboard run into one HTML page per frame.

Usage:
    HEARING_MONITOR_SEED=2025 timeout -s INT 44.5 ./hearing_monitor > run.log
    python3 docs/tools/ansi_to_html.py run.log frames/

Each frame starts where the program clears the screen.  The ANSI colours
the dashboard uses become inline styles, and emoji are given two columns,
as a terminal draws them, so the box edges line up.
"""
import html, re, sys, os
log = open(sys.argv[1], encoding='utf-8', errors='replace').read()
outdir = sys.argv[2]
# The dashboard's last line (display.c); a frame ends there, and the exit
# summary printed after it is left out.
LAST_LINE = 'Press Ctrl-C to stop monitoring.'
CLEAR = '\x1b[H\x1b[2J'
frames = [f for f in log.split(CLEAR)[1:] if LAST_LINE in f]
if not frames:
    sys.exit('no dashboard frames found: did the program run, and does '
             'display.c still end each frame with %r?' % LAST_LINE)
COL = {'31':'#ff6b6b','32':'#5fd38d','33':'#f5c542','36':'#56c8d8','37':'#f0f0f0'}
WIDE = set('✅⛔⏳')
def conv(text):
    out=[]; st={'b':False,'d':False,'fg':None,'bg':None}
    for part in re.split(r'(\x1b\[[0-9;?]*[A-Za-z])', text):
        m = re.match(r'\x1b\[([0-9;?]*)([A-Za-z])', part)
        if m:
            if m.group(2)!='m': continue
            for c in (m.group(1) or '0').split(';'):
                if c=='0': st={'b':False,'d':False,'fg':None,'bg':None}
                elif c=='1': st['b']=True
                elif c=='2': st['d']=True
                elif c in COL: st['fg']=COL[c]
                elif c=='41': st['bg']='#c0392b'
            continue
        if not part: continue
        css=[]
        if st['b']: css.append('font-weight:bold')
        if st['d']: css.append('opacity:.6')
        if st['fg']: css.append('color:'+st['fg'])
        if st['bg']: css.append('background:'+st['bg'])
        s=''
        for ch in part:
            if ord(ch)>=0x1F000 or ch in WIDE:
                s+='<span class="w"><span class="e">%s</span></span>'%ch
            elif ch == '\ufe0f':     # emoji presentation selector
                continue
            else:
                s+=html.escape(ch)
        out.append('<span style="%s">%s</span>'%(';'.join(css),s))
    return ''.join(out)
for i,f in enumerate(frames):
    f=f[:f.index(LAST_LINE)+len(LAST_LINE)]
    body=conv(f)
    page='''<!DOCTYPE html><html><head><meta charset="utf-8"><style>
body{margin:0;background:#1e1f29}
.win{margin:0;background:#1e1f29;padding:18px 20px 14px;display:inline-block}
.bar{height:22px;margin:-6px 0 10px}.bar i{display:inline-block;width:12px;height:12px;border-radius:6px;margin-right:7px}
pre{margin:0;font:15px/1.0 "DejaVu Sans Mono",monospace;color:#e6e6e6}
.w{display:inline-block;width:2ch;text-align:center;line-height:1}
.e{font-family:"Noto Color Emoji";font-size:13px}
</style></head><body><div class="win"><div class="bar"><i style="background:#ff5f56"></i><i style="background:#ffbd2e"></i><i style="background:#27c93f"></i></div><pre>%s</pre></div></body></html>'''%body
    open(os.path.join(outdir,'f%03d.html'%i),'w').write(page)
print(len(frames))
