"""Build-failing checks for the Ultralight page (ui/). Run by CI before the build.

U1: no tiled border-image (round / repeat / space). Ultralight 1.3 paints those edges through the middle
    of the box (seen in build #45: cross through the tooltip, pillars in the panel). Stretch is fine, or
    build the frame from pieces (ui.js frame9).
U2: every image background must say no-repeat in the same rule (CSS) or the same assignment (JS).
    Ultralight lays repeated tiles from the wrong origin, so a tile seam runs through the box
    (build #45 + frame fix: a cross through every empty equipment slot).
U3: every element the page script looks up by id ($('x')) exists in index.html (or is made by the script).
    A missing one throws in the middle of a render and the rest of the screen stops updating.
U4: a section's markup is written through setHTML, never "$('x').innerHTML = ..." directly. setHTML skips
    identical markup; a direct write reloads every icon in the section and the screen flickers
    (0.5.3: each attribute click redrew the creation panel twice).
U5: the hover card never finds its anchor by a name lookup (querySelector('[data-tip=...')): a hidden copy
    measures 0,0 and the card lands top-left (0.5.3). It anchors to the element under the pointer.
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
        if f.endswith('.css'):
            text = re.sub(r'/\*.*?\*/', lambda m: '\n' * m.group(0).count('\n'), open(path, encoding='utf-8').read(), flags=re.S)
            for m in re.finditer(r'([^{}]*)\{([^{}]*)\}', text):
                body = m.group(2)
                if re.search(r'background(-image)?\s*:[^;]*url\(', body) and 'no-repeat' not in body:
                    n = text.count('\n', 0, m.start(2)) + 1
                    bad.append('%s:%d: U2 image background without no-repeat: %s' % (os.path.relpath(path, root), n, m.group(1).strip()))
        else:
            for n, line in enumerate(open(path, encoding='utf-8'), 1):
                if re.search(r'\.style\.background\s*=.*url\(', line) and 'no-repeat' not in line:
                    bad.append('%s:%d: U2 image background without no-repeat: %s' % (os.path.relpath(path, root), n, line.strip()))
for dirpath, _, files in os.walk(root):
    for f in files:
        if not f.endswith('.js'): continue
        path = os.path.join(dirpath, f)
        for n, line in enumerate(open(path, encoding='utf-8'), 1):
            if re.search(r"\$\('[^']+'\)\.innerHTML\s*=(?!=)", line):
                bad.append('%s:%d: U4 write markup through setHTML: %s' % (os.path.relpath(path, root), n, line.strip()))
            if re.search(r"querySelector(All)?\(\s*'\[data-tip=\"'", line):
                bad.append('%s:%d: U5 card anchor by name lookup: %s' % (os.path.relpath(path, root), n, line.strip()))
js_p, html_p = os.path.join(root, 'ui.js'), os.path.join(root, 'index.html')
if os.path.exists(js_p) and os.path.exists(html_p):
    js, html = open(js_p, encoding='utf-8').read(), open(html_p, encoding='utf-8').read()
    have = set(re.findall(r'id="([^"]+)"', html)) | set(re.findall(r"\.id = '([^']+)'", js))
    for i in sorted(set(re.findall(r"\$\('([A-Za-z0-9_]+)'\)", js)) - have):
        bad.append("ui.js: U3 $('%s') has no element with that id in index.html" % i)
for b in bad: print(b)
print('lint_ui: %d problem(s)' % len(bad))
sys.exit(1 if bad else 0)
