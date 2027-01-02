"""Flash check (photosensitivity) for the light synths' pictures, from a --lumalog file (psychedelia / colourspace).

python -I tools/flash_check.py [--fps 50] [--from F] log.txt [log2.txt ...]

Each log line: frame, then the mean relative luminance (WCAG: linear sRGB, 0..1) of the whole picture and of its
four quarters. A quarter is larger than WCAG 2.3.1's "small area" (a 341 x 256 patch of a 1024 x 768 screen, ~11%),
so each of the five areas is checked on its own.

The rule (WCAG 2.x general flash threshold, as in Ofcom's guidance): a flash is a pair of opposing changes in
relative luminance of 0.1 or more where the darker state is below 0.8; more than 3 flashes in any one second fails.
Transitions are found with 0.1 of hysteresis (a change counts once it is 0.1 away from the last extreme).

Prints per log: the most flashes in any second (whole / worst quarter), and FAIL / ok. Exit code 1 if any fails.
"""
import math
import sys


def transitions(series, step=0.1):
    """Frames where the luminance turned by >= step from the last extreme (alternating up / down).

    Until the first transition both extremes are kept, the lowest and the highest so far: a slow swing counts like a
    sudden jump. (Until 2027-01-01 a single extreme followed every small change there, so a picture that only ever
    faded, without a jump of `step` between two frames, had no transitions at all.)"""
    out = []
    lo = hi = ext = series[0]
    direction = 0
    for i, v in enumerate(series):
        if direction == 0:
            lo, hi = min(lo, v), max(hi, v)
            if hi - lo < step:
                continue
            direction = 1 if v == hi else -1
            if lo < 0.8:
                out.append(i)
            ext = v
        elif (v - ext) * direction >= 0:
            ext = v
        elif abs(v - ext) >= step:
            if min(ext, v) < 0.8:
                out.append(i)
            direction, ext = -direction, v
    return out


def worst_second(trans, fps):
    """The most flashes (pairs of transitions) in any window of one second."""
    best, j = 0, 0
    for i in range(len(trans)):
        while trans[i] - trans[j] >= fps:
            j += 1
        best = max(best, (i - j + 1) / 2)
    return best


def self_test():
    """Known pictures, 50 a second for 4 s: a slow swing and a hard blink must count the same."""
    def count(wave):
        return worst_second(transitions([wave(i / 50) for i in range(200)]), 50)
    sine = lambda hz, mid, amp: lambda t: mid + amp * math.sin(2 * math.pi * hz * t)
    assert 4.5 <= count(sine(5, 0.5, 0.3)) <= 5.5            # smooth, 5 a second
    assert 4.5 <= count(lambda t: 0.8 * (int(t * 10 + 1e-6) % 2)) <= 5.5   # hard, 5 a second
    assert 1.5 <= count(sine(2, 0.3, 0.2)) <= 2.5            # smooth, 2 a second
    assert count(sine(5, 0.5, 0.04)) == 0                    # 0.08 from dark to light: too small
    assert count(sine(5, 0.9, 0.08)) == 0                    # never darker than 0.8
    assert count(lambda t: t / 4) <= 0.5                     # one slow rise


def main():
    self_test()
    args = sys.argv[1:]
    fps, start = 50.0, 0
    if '--fps' in args:
        k = args.index('--fps'); fps = float(args[k + 1]); del args[k:k + 2]
    if '--from' in args:
        k = args.index('--from'); start = int(args[k + 1]); del args[k:k + 2]
    failed = False
    for path in args:
        rows = [list(map(float, line.split())) for line in open(path) if line.strip()]
        rows = [r for r in rows if r[0] >= start]
        if not rows:
            print(f'{path}: empty')
            continue
        areas = [[r[c] for r in rows] for c in range(1, 6)]
        per_area = [worst_second(transitions(a), fps) for a in areas]
        worst = max(per_area)
        fail = worst > 3
        failed |= fail
        mean = sum(areas[0]) / len(areas[0])
        print(f'{path}: {"FAIL" if fail else "ok  "} flashes/s whole {per_area[0]:.1f}, worst quarter '
              f'{max(per_area[1:]):.1f}; mean luminance {mean:.3f}')
    sys.exit(1 if failed else 0)


if __name__ == '__main__':
    main()
