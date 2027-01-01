"""t_program.py: tags whose points come from a program. The dots are the same as worked out in Python, on a video of the
script's size and of twice that; a program that brings megabytes of data draws like the small one, and one that is over a
limit turns off its tag alone"""
import base64, struct, sys, numpy as np, head as H; from csri import Dll
W, HH = 320, 180; bad = 0; PAGE = 65536
def say(ok, *a): global bad; print('ok   ' if ok else 'WRONG', *a, flush=True); bad += not ok
def u(n): return bytes([n]) if n < 128 else bytes([n & 127 | 128]) + u(n >> 7)
def s(n): b = n & 127; n >>= 7; return bytes([b]) if (n == 0 and not b & 64) or (n == -1 and b & 64) else bytes([b | 128]) + s(n)
def block(b): return u(len(b)) + b
def part(k, *items): return bytes([k]) + block(u(len(items)) + b''.join(items))
def name(t): return block(t.encode())


def program(points, data=0, nops=0):
    """a module that always gives these points; data: bytes that it brings and does not read, nops: instructions that it never runs"""
    raw = np.asarray(points, '<f4').tobytes(); at = PAGE; far = at + (len(raw) + PAGE - 1) // PAGE * PAGE; const = lambda v: b'\x41' + s(v)
    body = lambda b: block(b'\0' + b + b'\x0b')
    pieces = [b'\0' + const(at) + b'\x0b' + block(raw)]
    if data: pieces.append(b'\0' + const(far) + b'\x0b' + block(np.random.default_rng(5).bytes(data)))
    module = b'\0asm\1\0\0\0' + part(1, b'\x60\2\x7f\x7f\1\x7f', b'\x60\1\x7f\1\x7f', b'\x60\0\1\x7f') + part(3, *([b'\0', b'\1', b'\2'] + [b'\2'] * bool(nops)))
    module += part(5, b'\0' + u((far + data + PAGE - 1) // PAGE)) + part(7, *(name(n) + b'\0' + bytes([k]) for k, n in enumerate(('vmoe_cells', 'vmoe_step', 'vmoe_particles'))))
    module += part(10, *([body(const(1024)), body(const(len(points))), body(const(at))] + [body(b'\1' * nops + const(0))] * bool(nops))) + part(11, *pieces)
    return base64.b64encode(module).decode()


def tag(code, t='my~a'): return H.T('on layer over; reach = 400; particles dust 1 every 33', 'v = dust(x, y); out = rgba(v.g, v.b, v.a, v.r)', name=t) + ''.join('vmoe code %s: %s\n' % (t, code[k:k + 60000]) for k in range(0, len(code), 60000))
def line(use): return '{\\an7\\pos(144,78)\\1a&HFF&\\bord0\\shad0%s\\p1}m 0 0 l 32 0 32 24 0 24' % use


def draw(tags, use='\\~my~a()', size=1, t=2.02):
    x = d.open(H.script(W, HH, tags, line(use)), None, W * size, HH * size); a = x.draw(t)[..., :3].astype(int); x.close(); return a


def wanted(points, size=1, back=(64, 48, 32)):
    y, x = np.mgrid[0:HH * size, 0:W * size] + 0.5; total = np.zeros((4,) + x.shape)
    for px, py, r, _, *v in np.asarray(points, float):
        px, py, r = px * size, py * size, r * size; wide = max(r, 1.5); rest = np.maximum(1 - ((x - px) / wide) ** 2 - ((y - py) / wide) ** 2, 0) ** 2 * (r / wide) ** 2
        total += rest * np.array(v)[:, None, None]
    a, red, green, blue = np.clip(total, 0, 1); return np.stack([b * (1 - a) + 255 * a * c for b, c in zip(back, (blue, green, red))], -1)


if __name__ == '__main__':
    d = Dll(); rng = np.random.default_rng(3); n = 500
    points = np.stack([rng.uniform(-30, W + 30, n), rng.uniform(-30, HH + 30, n), np.exp(rng.uniform(np.log(.3), np.log(40), n)), np.zeros(n), *(rng.uniform(0, .35, (4, n)))], 1).astype(np.float32)
    points[::9, 4:] = 0; points[4::9, 4:7] = 0  # some without any light, some with one of the four values
    small = program(points); plain = draw('', ''); drawn = draw(tag(small))
    for size in (1, 2):
        a = drawn if size == 1 else draw(tag(small), size=2); off = np.abs(a - wanted(points, size)); say(off.max() < 2 and (a != 0).any() and (size == 2 or (a != plain).mean() > .5), '500 dots at %d x %d are the sums worked out in Python: %.2f levels off at most' % (W * size, HH * size, off.max()))
    one = points[:1].copy(); one[0] = (160, 90, 1000, 0, 1, .5, .25, 1); off = np.abs(draw(tag(program(one))) - wanted(one)); say(off.max() < 2, 'a dot that is wider than the video: %.2f levels off at most' % off.max())
    big = program(points, data=7 << 20); say((draw(tag(big)) == drawn).all(), 'a program that brings 7 MB of data (%.1f MB as base64)' % (len(big) / 2 ** 20))
    both = tag(big) + tag(program(points, data=6 << 20), 'my~b')
    say((draw(both) == drawn).all() and (draw(both, '\\~my~b()') == plain).all(), 'a second one that takes the script over 16 MB: off, and the first is drawn')
    say((draw(tag(program(points, nops=900 << 10))) == drawn).all(), '900 KB of instructions'); say((draw(tag(program(points, nops=1100 << 10))) == plain).all(), '1100 KB of instructions: off')
    print('WRONG: %d' % bad if bad else 'all as wanted'); sys.exit(bad > 0)
