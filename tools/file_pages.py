"""Rebuilds the FILES pages in skins/TUI.json for a given number of files.

Every page holds 24 touch buttons bound to Parameter 1 (File). Button k selects file k+1,
so the skin needs one button per file and must agree with kMaxFiles in src/LyricsViewer.cpp.
It also sets the File knob's discrete steps (replacementStrings "Parameter 1") to one per file.

    python tools/file_pages.py 1000
"""
import copy, json, os, sys

ROWS = 24
here = os.path.dirname(os.path.abspath(__file__))
path = os.path.join(here, '..', 'skins', 'TUI.json')
n = int(sys.argv[1])

with open(path, encoding='utf-8') as f:
    j = json.load(f)
defs = j['pageData']['componentDefinitions']['localComponentDefinitions']
page0 = next(d for d in defs if d['key'] == 'filesPage0')
area = next(d for d in defs if d['key'] == 'filesArea')['value']['componentsData']
button = page0['value']['componentsData'][0]
holder = next(c for c in area if c['componentData']['name'] == 'filesPage0')

pages = (n + ROWS - 1) // ROWS
new_defs = []
for p in range(pages):
    d = copy.deepcopy(page0)
    d['key'] = f'filesPage{p}'
    btns = []
    for k in range(p * ROWS, min(n, (p + 1) * ROWS)):
        b = copy.deepcopy(page0['value']['componentsData'][k - p * ROWS])
        b['componentData']['name'] = f'pick{k + 1}'
        b['componentData']['data']['buttonId'] = k
        b['componentData']['data']['numButtonsInGroup'] = n
        btns.append(b)
    d['value']['componentsData'] = btns
    new_defs.append(d)

new_holders = []
for p in range(pages):
    h = copy.deepcopy(holder)
    h['componentData']['name'] = h['componentData']['type'] = f'filesPage{p}'
    hi = min(n, (p + 1) * ROWS) - 1
    h['bounds']['additionalInvalidatingHandles'] = [f'RangedEnabling/{p * ROWS}/{hi}/{n}/Parameter 1']
    new_holders.append(h)

first = next(i for i, d in enumerate(defs) if d['key'].startswith('filesPage'))
defs[:] = [d for d in defs if not d['key'].startswith('filesPage')]
defs[first:first] = new_defs
at = next(i for i, c in enumerate(area) if c['componentData']['name'].startswith('filesPage'))
area[:] = [c for c in area if not c['componentData']['name'].startswith('filesPage')]
area[at:at] = new_holders

# The File knob / data wheel gets one discrete step per file (step k = file k+1).
rs = next(e for e in j['pageData']['replacementStrings'] if e['key'] == 'Parameter 1')
rs['value'] = [str(i) for i in range(1, n + 1)]

with open(path, 'w', encoding='utf-8', newline='\n') as f:
    f.write(json.dumps(j, indent=1, ensure_ascii=False) + '\n')
print(f'{n} files: {pages} pages written to skins/TUI.json')
