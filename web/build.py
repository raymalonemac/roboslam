#!/usr/bin/env python3
"""Assemble the single-file RoboSlam web app (index.html at the repo root).

Usage: python3 web/build.py
Reads web/: style.css, body.html, app.js, worklet.js, roboslam.wasm, assets/voice.mp3,
and the parameter / preset tables from core/ (single source of truth).
"""
import base64, json, os, re

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, '..'))
def read(path, mode='r'):
    with open(os.path.join(ROOT, path), mode) as fh:
        return fh.read()

params = read('core/params.h')
def table(name):
    body = params[params.index(name):]
    body = body[:body.index('};')]
    rows = re.findall(r'\{\s*"(\w+)",\s*"([^"]+)",\s*([-\d.f]+),\s*([-\d.f]+),\s*([-\d.f]+),\s*"([^"]*)",\s*(\d+),\s*([-\d.f]+)\s*\}', body)
    f = lambda s: float(s.rstrip('f'))
    return [dict(id=r[0], name=r[1], lo=f(r[2]), hi=f(r[3]), d=f(r[4]), unit=r[5], steps=int(r[6]), skew=f(r[7])) for r in rows]
voc, syn = table('kVocoderInfo'), table('kSynthInfo')
assert len(voc) == 17 and len(syn) == 16, (len(voc), len(syn))
presets = re.findall(r'\{\s*"([^"]+)",\s*"([^"]+)",\s*\n', read('core/presets.h'))

b64 = lambda p: base64.b64encode(read(p, 'rb')).decode()
app = (read('web/app.js')
       .replace("'__WASM__'", "'" + b64('web/roboslam.wasm') + "'")
       .replace("'__VOICE__'", "'" + b64('web/assets/voice.mp3') + "'")
       .replace('__PARAMS__', json.dumps({'v': voc, 's': syn}))
       .replace('__PRESETS__', json.dumps([{'name': n, 'hint': h} for n, h in presets]))
       .replace('__WORKLET__', json.dumps(read('web/worklet.js'))))
html = ('<!DOCTYPE html>\n<html lang="en">\n<head>\n<meta charset="utf-8">\n'
        '<meta name="viewport" content="width=device-width, initial-scale=1, viewport-fit=cover">\n'
        '<meta name="theme-color" content="#e4e8ee">\n'
        '<title>RoboSlam</title>\n<style>\n' + read('web/style.css') + '\n</style>\n</head>\n<body>\n'
        + read('web/body.html') + '<script>\n' + app + '\n</script>\n</body>\n</html>\n')
with open(os.path.join(ROOT, 'index.html'), 'w') as fh:
    fh.write(html)
print('wrote index.html', len(html), 'bytes;', len(presets), 'presets')
