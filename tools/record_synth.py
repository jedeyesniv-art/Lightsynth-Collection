"""Records a light synth's finished picture (CRT look included) with its music, on Linux, without a window.

The synth runs on SDL's offscreen driver in the Lightshow's --show-frames mode; this reads its shared-memory frames
(src/show_frames.cpp) at a steady rate into ffmpeg and puts the same stretch of the music file under them.
usage: record_synth.py <music.wav> <skip seconds> <length> <out.mp4> <program> [arguments]"""
import mmap
import os
import struct
import subprocess
import sys
import time

music, skip, length, out = sys.argv[1], float(sys.argv[2]), float(sys.argv[3]), sys.argv[4]
FPS, W, H = 60, 1920, 1080
SLOT = 2560 * 1600 * 4
name = '/lsrec.%d' % os.getpid()
path = '/dev/shm' + name
with open(path, 'wb') as f:
    f.truncate(256 + 2 * SLOT)
f = open(path, 'r+b')
m = mmap.mmap(f.fileno(), 0)
m[0:4] = struct.pack('<I', 0x3146534C)
env = dict(os.environ, SDL_VIDEO_DRIVER='offscreen')
p = subprocess.Popen(sys.argv[5:] + ['--music=' + music, '--show-frames=' + name], env=env,
                     stdout=subprocess.DEVNULL, stderr=open(out + '.log', 'w'))
ff = None
try:
    while struct.unpack_from('<I', m, 4)[0] == 0:
        if p.poll() is not None:
            sys.exit('the program ended early: see %s.log' % out)
        time.sleep(0.001)
    start = time.monotonic()   # its first frame: the music file starts with it
    last, fresh, n, repeated = 0, 0, 0, 0
    total = int(length * FPS)
    while n < total:
        due = start + skip + n / FPS
        wait = due - time.monotonic()
        if wait > 0:
            time.sleep(wait)
        seq = struct.unpack_from('<I', m, 4)[0]
        i = seq & 1
        w, h, pitch, fmt = struct.unpack_from('<4I', m, 8 + 16 * i)
        if ff is None:
            pix = {0x16362004: 'bgra', 0x16762004: 'rgba'}[fmt]
            size = (w, h)
            ff = subprocess.Popen(['ffmpeg', '-y', '-loglevel', 'error', '-f', 'rawvideo', '-pix_fmt', pix, '-s', '%dx%d' % size,
                                   '-r', str(FPS), '-i', '-', '-ss', str(skip), '-t', str(length), '-i', music,
                                   '-vf', 'scale=%d:%d' % (W, H), '-c:v', 'libx264', '-preset', 'ultrafast', '-crf', '14',
                                   '-threads', '5', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-b:a', '192k', '-shortest', out],
                                  stdin=subprocess.PIPE)
        fresh += seq != last
        last = seq
        frame = m[256 + i * SLOT:256 + i * SLOT + pitch * h]
        # behind (the encoder was busy): this picture again for the missed ones, so the film keeps to the music
        again = min(total - n, 1 + max(0, int((time.monotonic() - due) * FPS)))
        for _ in range(again):
            ff.stdin.write(frame)
        repeated += again - 1
        n += again
    ff.stdin.close()
    ff.wait()
    print('%s: %dx%d, %d frames, %d new pictures (%.0f a second), %d repeated' % (os.path.basename(out), *size, n, fresh, fresh / length, repeated))
finally:
    p.terminate()
    p.wait()
    os.unlink(path)
