"""VLM-2's strobing, and what the "easier on the eyes" settings (vlm2_tone.h) do about it.
python -I tools/vlm2_flash.py [--nearest] [--speed=30]     (build the target vlm2_flash first; ~2 min)
Every effect: a loud beat, the stick in 8 directions at 12 depths. "Past the limit" = more than three flashes in a second
over 11 % of the picture (WCAG 2.3.1)."""
import os, subprocess, sys, time
from concurrent.futures import ThreadPoolExecutor
R = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
EXE, FW = os.path.join(R, 'build', 'vlm2_flash.exe'), os.path.join(R, 'Private', 'VLM2', 'vlm2.dat')
def one(e):
    r = subprocess.run([EXE, '--firmware=' + FW, f'--effects={e}-{e}', '--hold=0.5'] + sys.argv[1:], capture_output=True, text=True, creationflags=0x4000)
    if r.returncode: raise SystemExit(f'effect {e}: {r.returncode} {r.stderr}')
    return list(map(int, r.stdout.split()))
t = time.time()
with ThreadPoolExecutor(max(1, os.cpu_count() * 3 // 4)) as p: rows = list(p.map(one, range(152)))
all_ = sum(r[1] for r in rows)
print(f'{sum(r[2] > 0 for r in rows)} effects past the limit with the stick centred')
for i, n in enumerate(('plain', 'colour 50', 'colour 0', 'brightness 70', 'brightness 55', 'brightness 40', 'vignette 50', 'vignette 100', 'colour 50, brightness 70, vignette 75')):
    print(f'{n:40s} {sum(r[3 + i] > 0 for r in rows):4d} effects   {100 * sum(r[3 + i] for r in rows) / all_:5.1f} % of pictures')
print(f'{time.time() - t:.0f} s')
