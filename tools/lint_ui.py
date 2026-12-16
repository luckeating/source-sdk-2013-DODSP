"""Build-failing checks for the Ultralight page (ui/). Run by CI before the build.

U1: no tiled border-image (round / repeat / space). Ultralight 1.3 paints those edges through the middle
    of the box (seen in build #45: cross through the tooltip, pillars in the panel). Stretch is fine, or
    build the frame from pieces (ui.js frame9).
"""
import os, re, sys

root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'ui')
bad = []
for dirpath, _, files in os.walk(root):
    for f in files:
        if not f.endswith(('.css', '.html', '.js')): continue
        path = os.path.join(dirpath, f)
        for n, line in enumerate(open(path, encoding='utf-8'), 1):
            if line.lstrip().startswith(('/*', '*', '//')): continue
            m = re.search(r'border-image[\w-]*\s*:([^;]*)', line)
            if m and re.search(r'\b(round|repeat|space)\b', m.group(1)):
                bad.append('%s:%d: U1 tiled border-image (Ultralight draws it wrong): %s' % (os.path.relpath(path, root), n, line.strip()))
for b in bad: print(b)
print('lint_ui: %d problem(s)' % len(bad))
sys.exit(1 if bad else 0)
