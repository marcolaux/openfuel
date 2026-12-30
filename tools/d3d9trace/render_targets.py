#!/usr/bin/env python3
"""Pick the calls whose render targets should be saved by d3dretrace, and sort its snapshots.

usage: render_targets.py calls TRACE_DIR CALLS.txt          write the call set
       render_targets.py collect TRACE_DIR SNAPSHOT_DIR     move snapshots to <frame>/targets/
Saved are: the last draw of every pass, the last draw of every category in the main scene pass,
the tone mapping draw alone (picture without HUD) and the finished frame.
Between the two steps run: d3dretrace --headless -b -m --call-nos -s SNAPSHOT_DIR/s -S @CALLS.txt TRACE
"""
import json
import os
import re
import shutil
import sys


def wanted(frame_dir):
    out = {}
    draws = [json.loads(line) for line in open(os.path.join(frame_dir, 'draws.jsonl'))]
    scene = max({d['pass'] for d in draws}, key=lambda p: sum(1 for d in draws if d['pass'] == p and 'mesh' in d['cat'] and len(d['rt']) == 1 and '1800x' in d['rt'][0]))
    last_of_pass, last_of_category = {}, {}
    for d in draws:
        last_of_pass[d['pass']] = d
        if d['pass'] == scene:
            last_of_category[d['cat']] = d
        if 'ph_tonemapping' in d.get('ps_src', ''):
            out[d['call']] = 'final_no_hud'
    for cat, d in last_of_category.items():
        out[d['call']] = f"scene_{d['i']:04d}_after_{cat}"
    for p, d in last_of_pass.items():
        out[d['call']] = f"pass{p:02d}_" + d['rt'][0].replace(' ', '_') + ('_scene_hdr' if p == scene else '')
    end = int(re.search(r'\.\.(\d+),', open(os.path.join(frame_dir, 'frame.md')).read()).group(1))
    out[end] = 'final'
    return out


def main():
    cmd, root, arg = sys.argv[1:4]
    frames = [n for n in sorted(os.listdir(root)) if os.path.exists(os.path.join(root, n, 'draws.jsonl'))]
    if cmd == 'calls':
        calls = sorted(c for n in frames for c in wanted(os.path.join(root, n)))
        open(arg, 'w').write('\n'.join(map(str, calls)) + '\n')
        print(len(calls), 'calls')
        return
    for n in frames:
        dest = os.path.join(root, n, 'targets')
        os.makedirs(dest, exist_ok=True)
        for call, name in wanted(os.path.join(root, n)).items():
            for suffix in ('', '-mrt0', '-mrt1', '-z', '-s'):
                src = os.path.join(arg, f's{call:010d}{suffix}.png')
                if os.path.exists(src):
                    shutil.move(src, os.path.join(dest, re.sub(r'[^\w.-]', '_', name) + suffix.replace('-mrt0', '') + '.png'))


if __name__ == '__main__':
    main()
