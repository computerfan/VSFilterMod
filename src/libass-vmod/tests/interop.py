"""Compare the public native C API and Wasm bindings with the same in-memory inputs.

python interop.py path/to/libass-vmod.dll path/to/web/build
Only the Python standard library and Node are required. No system font is used.
Use --keep DIR, copy DIR to the target and run vmod-replay DIR for a native comparison.
"""
import argparse
import base64
import ctypes as c
import json
import random
import re
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parents[2] / "tests"))
import font
from head import head, T
from tag_scenes import picture

WIDTH, HEIGHT = 320, 180
FAMILY = "Vmod Interop"
GLYPHS = [
    dict(code=None, boxes=[(100, 0, 400, 700)], adv=500),
    dict(code=0x20, boxes=[], adv=250),
    dict(code=0x49, boxes=[(100, 0, 300, 700)], adv=400),
    dict(code=0x41, boxes=[(50, 0, 250, 700), (250, 0, 500, 150)], adv=600),
    dict(code=0x5341, boxes=[(450, -50, 550, 850), (100, 400, 450, 450),
                            (550, 400, 900, 450)], adv=1000),
]
SHAPE = r"\p1}m 0 0 l 206 0 201 72 47 89 0 21"
CASES = {
    "text": [r"{\an5\fs72}AI十I"],
    "synthetic-bold": [r"{\an5\b1\fs60}A十I{\b0}A"],
    "stagger": [r"{\stagger(pop,0,1500,160,20)\bord4\blur2}IAAI"],
    "stagger-rules": [r"{\s1\u1\stagger(pop,0,3200,140,18)\frz-9}IAAI"],
    "column-rules": [r"{\frs31.5\vert2\u1\s1\fs42}A十IA"],
    "mixed-rules": [r"{\frs31.5\fs42\s1\u1}十A 十"],
    "horizontal-rules": [r"{\fs41\u1\s1\frz-16}十A 十"],
    "bold-angle": [r"{\b1\frs31.8\fs62}十IAI"],
    "distort-angle": [r"{\distort(1,.2,1.2,1,.1,1)\frz-5\fs69}A十I"],
    "vertical": [r"{\vert2\fs46\u1}I十A"],
    "embolden": [r"{\embolden(4,-1)\fsp8\bord2}A十I"],
    "orientation": [r"{\frs20\fs62\u1\s1}AIIA"],
    "spacing": [r"{\frs-35\fsp4\fs52}IAI"],
    "random": [r"{\rnd4\rnds77\jitter(4,7,5,2,60)\fs72}AI十I"],
    "large": [r"{\fs960\fscx25\fscy25\3c&H4779FF&\bord3}A十"],
    "gradient": [r"{\1vc(&HFF0011&,&H33CC00&,&H00AAFF&,&HFDFDFD&)\blur2" + SHAPE],
    "animated": [r"{\move(144,72,188,101,0,3000)\t(0,3000,\frz25)\be6\bord3" + SHAPE],
    "image": [r"{\1img(tiles.png)" + SHAPE],
    "formula": [r"{\~my~a()" + SHAPE],
    "video-turn": [r"{\pos(160,90)\~my~a()" + SHAPE],
    "video-offset": [r"{\frz-31\shad3.5\~my~a()" + SHAPE],
    "video-invert": [r"{\~my~a()" + SHAPE],
    # Large reach, sparse coverage and fractional coordinates exercise
    # clipping, pass reuse, and full/packed layer writes independently.
    "field-sparse": [r"{\pos(239.5,61.25)\bord1\~my~a()\p1}m 0 0 l 39 0 43 35 9 28"],
    "field-offset": [r"{\pos(203,86)\~my~a()\p1}m 0 0 l 62 0 35 41 0 22"],
    "field-grid": [r"{\pos(150,70)\~my~a()\p1}m 0 0 l 74 0 76 32 0 24"],
    "layer-empty-colour": [r"{\pos(239,71)\~my~a()\p1}m 0 0 l 31 0 24 24 2 23"],
    "layer-dither": [r"{\pos(213.25,85.125)\fad(1800,0)\~my~a()\p1}m 0 0 l 42 0 42 32 0 32"],
    "layer-chain": [r"{\pos(121.75,82.125)\fad(1800,0)\~my~a()\p1}m 0 0 l 69 0 56 37 2 21"],
    "layer-chain-clip": [r"{\clip(104,60,197,96)\~my~a()" + SHAPE],
    "layer-clip": [r"{\clip(104,60,197,96)\~my~a()" + SHAPE],
    "layer-samples": [r"{\pos(58,128)\~my~a()\p1}m 0 0 l 58 0 62 19 0 31"],
    # Behind layers must see the word's anchor, including its camera projection
    # and the first shadow position, even on a single-threaded Wasm host.
    "layer-card": [r"{\camera\cpos(227,90,-660)\ctarget(160,90,0)}",
                   r"{\3d\plate(6,8,22,&H08E482&,2,&HB893AF&)" + SHAPE],
    "layer-shadow": [r"{\shad3.5\sticker(4,16,&H384F23&,5,&H6B9D42&,outline,2)\fry-29" + SHAPE],
    "layer-marker": [r"{\marker(23,0.5,12,&H43E258&,1,8,2,0,0,center,block)\3d\fry44" + SHAPE],
    "layer-extrude": [r"{\extrude(7,-14,&H323256&,.3,body)\3d\fry21" + SHAPE],
    "layer-shine": [r"{\shine(200,1100,130,10,&H45FFFFFF&,rim,.5,2,280,single)" + SHAPE],
    "noise": [r"{\1noise(44,0,1,3,0,1,0)" + SHAPE],
    "depth": [r"{\camera\dof(222,32,5,22,1,.6)}", r"{\3d\pos(160,90)" + SHAPE],
    "rays": [r"{\rays(26,1)\bord3\blur2}IAI"],
    "glass": [r"{\glass(10,.6,6,4,48)" + SHAPE],
    "edge-half": [r"{\bord0\be0.5" + SHAPE],
    "edge-mixed": [r"{\bord3\be1.5}AI十I"],
    "edge-animated": [r"{\bord1\be1\t(0,2468,\be2)" + SHAPE],
    "edge-fine": [r"{\bord3\blur1.5\be2.7\frz27" + SHAPE],
    "edge-layout": [r"{\bord3\be1.25" + SHAPE],
    "offset-layout": [r"{\fsvp8.25\fshp4\jitter(10.5,3.25,0,14.75,40.5,3)" + SHAPE],
}


def embed(name, data):
    # ASS attachments use the Base64 bit grouping with a different alphabet.
    alphabet = b'ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/'
    raw = base64.b64encode(data).rstrip(b'=').translate(bytes.maketrans(alphabet, bytes(range(33, 97))))
    return 'fontname: ' + name + '\n' + ''.join(raw[i:i+80].decode('ascii') + '\n'
                                              for i in range(0, len(raw), 80))


def collection(*fonts):
    # TTC v1. Table offsets are relative to the collection, not the face.
    out = bytearray(struct.pack('>4sII', b'ttcf', 0x10000, len(fonts)) + bytes(len(fonts) * 4))
    for i, face in enumerate(fonts):
        start = len(out)
        struct.pack_into('>I', out, 12 + i * 4, start)
        out.extend(face)
        for j in range(struct.unpack_from('>H', face, 4)[0]):
            table = 12 + j * 16
            offset = start + struct.unpack_from('>I', face, table + 8)[0]
            struct.pack_into('>I', out, start + table + 8, offset)
            if face[table:table+4] == b'head':
                struct.pack_into('>I', out, offset + 8, 0)
    return out


def split_fonts(path):
    # Same outlines and metrics as the full grid, but map the letters to
    # other codepoints. Neither the primary nor the default covers them all.
    fonts = '\n[Fonts]\n'
    for name, codes in [('Vmod Latin', [None, 32, ord('J'), ord('B'), None]),
                        ('Vmod Han', [None, 32, None, None, ord('田')])]:
        glyphs = [dict(g, code=c) for g, c in zip(GLYPHS, codes)]
        data = font.make(name, glyphs)
        (path / (name.split()[1] + '.ttf')).write_bytes(data)
        fonts += embed(name + '.ttf', data)
    other = GLYPHS[:2] + [dict(code=ord('田'), boxes=[(50, 150, 950, 650)], adv=1000)]
    (path / 'Alternative.ttf').write_bytes(font.make('Vmod Alternative', other, localized=(0x804, '备用字体')))
    pair = collection((path / 'Latin.ttf').read_bytes(), (path / 'Han.ttf').read_bytes())
    (path / 'Pair.ttc').write_bytes(pair)
    return fonts


def tag_cases():
    # Script resolution stays at the original 640x270. The same 320x180
    # frame and generated typeface are used on every host and in Wasm.
    from tag_scenes import W, H, scenes
    base = head(W, H, "VideoFPS: 25\n").replace("Arial", FAMILY).replace(",-1,0,0,0,", ",0,0,0,0,")
    for i, (name, lines, tag) in enumerate(scenes(Path("tiles.png"))):
        lines = lines.replace("Words", "AIIA").replace("more", "IAAI").replace("WWWW", "AAAA")
        lines = lines.replace("}O", "}A").replace("ABCD", "IAIA").replace(", {", "I{")
        lines = lines.replace("@", tag.replace("Times New Roman", FAMILY))
        script = base
        for line in lines.split('|'):
            script += "Dialogue: 0,0:00:01.00,0:00:05.00,Bare,,0,0,0,,%s\n" % line
        # k and K need distinct filenames even on case-insensitive systems.
        yield dict(name=f"tag-{i:03d}-{name}", script=script, video=False,
                   time=3300 if name == "motionblur" else 2200)


def packed_stream_packet():
    # Three MiB expanded, almost all of it a comment. Give zlib enough
    # distinct data to keep the compression ratio below the 256x limit.
    event = b'Dialogue: 0,0:00:00.00,0:00:01.00,Default,,0,0,0,,{\\p1}m 0 0 l 40 0 40 42 0 42\n'
    noise = base64.b64encode(random.Random(24).randbytes(24000))
    comment = b';' + noise + b' ' * ((3 << 20) - len(noise) - len(event) - 2) + b'\n'
    data = comment + event
    text = base64.b85encode(zlib.compress(data)).translate(bytes.maketrans(b'(){}', b'[]./'))
    return b'0,0,Default,,0,0,0,,{\\~vmoe~pack(zlib,%d,%s)}' % (len(data), text)


def vector_input(script):
    # Keep the point program, timing and overrides independent of host fonts.
    shape = r'\p1}m 0 0 l 255 0 252 72 180 38 20 68 m 277 0 b 320 33 531 47 525 86 l 277 67'
    changed, n = re.subn(r'^(Dialogue:.+\{[^{}]*)\}.*$', lambda m: m[1] + shape, script, flags=re.M)
    assert n == script.count('Dialogue:') and n > 0
    return changed


def point_cases():
    # The logical sample grid must survive tight point-plane storage.
    # Exercise both ReadAlong with fractional weights and a general gather
    # at a non-integral scale near the right edge of the destination.
    script = vector_input((HERE.parents[2] / 'docs/samples/sand.ass').read_text(encoding='utf-8-sig'))
    assert script.count('g = grain(x, y)') == 1
    for name, pos, sample in [('offset', '860,600', 'x + 13.375, y - 5.25'),
                              ('edge', '1645.5,134.25', 'x * 0.95, y + 12.5')]:
        data = script.replace('860,600', pos).replace('g = grain(x, y)', f'g = grain({sample})')
        yield dict(name='points-' + name, script=data, video=False, time=3000)


def fixtures(path, all_tags=False):
    path.mkdir(parents=True, exist_ok=True)
    (path / "stream.pkt").write_bytes(packed_stream_packet())
    (path / "grid.ttf").write_bytes(font.make(FAMILY, GLYPHS))
    (path / "tiles.png").write_bytes(picture())
    base = head(WIDTH, HEIGHT, "VideoFPS: 25\n").replace("Arial", FAMILY).replace(",-1,0,0,0,", ",0,0,0,0,")
    formulas = {
        "formula": T("on fill", "out = rgba(0.25, step(0.5, fract(x / 32)), 1, out.a)"),
        "video-turn": T("on fill", "c = video(x, y); out = rgba(c.g, c.b, c.r, 1)"),
        "video-offset": T("on layer behind", "out = video(x + 9, y + 5)"),
        "video-invert": T("on layer over", "c = video(x, y); out = rgba(1-c.r, 1-c.g, 1-c.b, .7)"),
        "field-sparse": T("on shape; reach = 233", "out = body(x,y) * min(1, x/290)"),
        "field-offset": T("on shape; reach = 180", "out = body(x+139,y-12)"),
        "field-grid": (T("on shape; reach = 200; pass maska 1/2; pass maskb 1/2") +
                       "vmoe formula my~a maska: out = body(x,y)\n"
                       "vmoe formula my~a maskb: out = maska(x,y)\n"
                       "vmoe formula my~a: out = smoothstep(.17,.69,maskb(x,y))\n"),
        "layer-empty-colour": T("on layer over; reach = 200", "out = rgba(.3,.2,.1,.1+.5*body(x,y))"),
        "layer-dither": T("on layer over; reach = 220", "out = rgba(.67,x / 160, .42, body(x,y)*.83)"),
        "layer-clip": T("on layer over; reach = 150", "out = rgba(.5,.375,.1,.6*body(x,y))"),
        "layer-samples": T("on layer over; reach = 60; samples 4",
                           "out = rgba(.3,.6,.1,body(x,y)*step(.3,fract(x/6)))"),
    }
    chain = (T("on layer over; reach = 60; pass maska 1/2") +
             "vmoe formula my~a maska: out = rgba(0, body(x+3,y)*.85, 0, body(x,y-6)*.7)\n"
             "vmoe formula my~a: c = maska(x,y); out = rgba(.6,c.g,.34,c.a)\n")
    formulas["layer-chain"] = formulas["layer-chain-clip"] = chain
    cases = []
    for name, lines in CASES.items():
        script = base.replace("VideoFPS: 25", formulas[name]) if name in formulas else base
        if name.endswith("-layout"):
            script = script.replace("[Script Info]", "[Script Info]\nLayoutResX: 160\nLayoutResY: 90")
        for i, line in enumerate(lines):
            script += "Dialogue: %d,0:00:00.00,0:00:05.00,Bare,,0,0,0,,%s\n" % (i, line)
        cases.append(dict(name=name, script=script, video=name == "glass" or name.startswith("video-"), time=1234))
    attachments = split_fonts(path)
    for primary in ('Vmod Latin', 'Vmod Han'):
        for reference in ('text', 'synthetic-bold', 'vertical', 'orientation'):
            original = next(item for item in cases if item['name'] == reference)
            head_text, dialogue = original['script'].split('Dialogue: ', 1)
            line = dialogue.translate(str.maketrans('AI十', 'BJ田'))
            script = head_text.replace(FAMILY, primary) + 'Dialogue: ' + line + attachments
            cases.append(dict(name='fallback-' + primary.split()[1] + '-' + reference, script=script,
                              reference=reference, video=False, time=original['time']))
    text = next(c for c in cases if c['name'] == 'fallback-Latin-text')['script'].split('[Fonts]')[0]
    pair = embed('pair.ttc', (path / 'Pair.ttc').read_bytes())
    for kind, extra in [('ttc', ''), ('variant', '\ufe0f')]:
        cases.append(dict(name='fallback-' + kind, script=text.replace('田', '田' + extra) + '[Fonts]\n' + pair,
                          reference='text', video=False, time=1234))
    # Only the second face has the combining accent. Its base differs from the
    # primary so moving only the accent (or losing it) cannot pass this check.
    marked = GLYPHS[:2] + [dict(GLYPHS[2], code=ord('B')),
                           dict(code=0x301, boxes=[(100, 730, 300, 830)], adv=0)]
    accents = embed('accent.ttf', font.make('Vmod Accent', marked))
    for family, key in [('Vmod Accent', 'accent'), ('Vmod Latin', 'fallback-accent')]:
        script = text.replace('Vmod Latin', family).replace('BJ田J', 'B\u0301') + '[Fonts]\n' + pair + accents
        case = dict(name=key, script=script, video=False, time=1234)
        if key != 'accent':
            case['reference'] = 'accent'
        cases.append(case)
    # No single font contains this cluster. The mark must be visible
    # without moving the next vertical glyph, even in a longer run.
    mark = embed('tone.ttf', font.make('Vmod Tone', GLYPHS[:2] + [marked[-1]]))
    for suffix, word in [('base', '田田田'), ('tone', '田田\u0301田')]:
        line = r'{\an7\pos(20,24)\vert1\fs72\bord0\shad0}' + word
        script = base.replace(FAMILY, 'Vmod Han')
        script += 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,' + line + '\n[Fonts]\n' + pair + mark
        cases.append(dict(name='split-' + suffix, script=script, video=False, time=1234))
    # A Latin alternate changes both ink and width. Its plain character
    # should still match the primary glyph in the original text fixture.
    plain = [dict(g, code=c) for g, c in zip(GLYPHS, [None, 32, ord('J'), ord('B'), ord('田')])]
    plain[3]['calt'] = 2
    alternate = font.make('Vmod Alternates', plain, feature=b'calt')
    script = text.replace('Vmod Latin', 'Vmod Alternates') + '[Fonts]\n' + embed('alternate.ttf', alternate)
    cases.append(dict(name='optional-alternate', script=script, reference='text', video=False, time=1234))
    # For an unstyled PostScript face, requesting synthetic bold changes
    # the pen but must not turn the stored outlines into thicker strokes.
    cff = embed('cubic.otf', font.make('Vmod CFF', GLYPHS, cffs=True))
    for bold in (0, 1):
        line = r'{\an7\pos(24,24)\fs72\bord0\shad0\b%d}A' % bold
        script = base.replace(FAMILY, 'Vmod CFF')
        script += 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,' + line + '\n[Fonts]\n' + cff
        case = dict(name='cubic-' + str(bold), script=script, video=False, time=1234)
        if bold:
            case['reference'] = 'cubic-0'
        cases.append(case)
    # At a large cell, the CFF scaler measures a smaller size. Repeated
    # advances must reach the same origin as a single explicitly placed I.
    # Each A advances by half the requested cell. Its ink ends before x=0.
    for size in (288, 504, 528):
        label = 'cubic-origin-' + str(size)
        for n in (0, 6):
            x = 18 - n * size // 2
            line = r'{\an7\pos(%d,%d)\fs%d\bord0\shad0\b0}' % (x, 140 - size * 3 // 4, size)
            script = base.replace(FAMILY, 'Vmod CFF')
            script += 'Dialogue: 0,0:00:00.00,0:00:05.00,Bare,,0,0,0,,' + line + 'A' * n + 'I\n[Fonts]\n' + cff
            case = dict(name=label, script=script, video=False, time=1234)
            if n:
                case.update(name=label + '-run', reference=label)
            cases.append(case)
    cases.extend(point_cases())
    if all_tags:
        cases.extend(tag_cases())
    bundle = dict(width=WIDTH, height=HEIGHT, family=FAMILY, cases=cases)
    (path / "cases.json").write_text(json.dumps(bundle), encoding="utf-8")
    manifest = [f"{WIDTH} {HEIGHT} {len(cases)}"]
    for item in cases:
        (path / (item["name"] + ".ass")).write_bytes(item["script"].encode())
        manifest.append("{name} {time} {flag}".format(**item, flag=int(item["video"])))
    (path / "cases.txt").write_text("\n".join(manifest) + "\n", encoding="ascii")
    return bundle


def bind(lib):
    dll = c.CDLL(str(lib.resolve()))
    P, I, N, B = c.c_void_p, c.c_int, c.c_size_t, c.c_char_p
    for name, args, result in [
        ("create", [], P), ("destroy", [P], None),
        ("add_font", [P, B, B, N], I), ("add_png", [P, B, B, N], I),
        ("set_default_font", [P, B], I), ("load", [P, B, N], I),
        ("push", [P, B, N, I, I], I), ("discard", [P, I], I),
        ("render", [P, c.c_double, P, N, I, I, I, I, I, P], I),
        ("warning", [P], B), ("reads_video", [P], I),
        ("set_gpu", [P, I], I), ("gpu_name", [P], B),
        ("gpu_features", [P], I), ("gpu_passes", [P], I), ("gpu_fallbacks", [P], I),
    ]:
        fn = getattr(dll, "vmod_" + name)
        fn.argtypes, fn.restype = args, result
    return dll


def native(lib, path, bundle, gpu=False):
    dll = bind(lib)
    ctx = dll.vmod_create()
    assert ctx
    try:
        for f, key in [(dll.vmod_add_font, "grid.ttf"), (dll.vmod_add_png, "tiles.png")]:
            data = (path / key).read_bytes()
            assert f(ctx, key.encode(), data, len(data)) == 0
        assert dll.vmod_set_default_font(ctx, FAMILY.encode()) == 0
        if gpu:
            assert dll.vmod_set_gpu(ctx, 2) == 0, "Vulkan unavailable"
        for case in bundle["cases"]:
            data = case["script"].encode()
            name = case["name"]
            assert dll.vmod_load(ctx, data, len(data)) == 0, name
            assert not dll.vmod_warning(ctx), (name, dll.vmod_warning(ctx))
            size = 4 * WIDTH * HEIGHT
            pixels = c.create_string_buffer(bytes(range(256)) * (size // 256), size)
            rect = (c.c_int * 4)()
            if case["video"]:
                # Check before the renderer has ever seen the background.
                scratch = c.create_string_buffer(size)
                def overlay(ms, reads):
                    assert not dll.vmod_render(ctx, ms, scratch, size, WIDTH, HEIGHT, WIDTH * 4, 0, 0, rect)
                    assert bool(dll.vmod_reads_video(ctx)) == reads, (name, ms)
                    return scratch.raw
                first = overlay(case["time"], True)
                assert first == overlay(case["time"], True), name + " repeated overlay"
                overlay(6000, False)
                assert first == overlay(case["time"], True), name + " after seek"
            code = dll.vmod_render(ctx, case["time"], pixels, size, WIDTH, HEIGHT, WIDTH * 4,
                                   0, int(case["video"]), rect)
            assert code == 0 and rect[2] > rect[0] and rect[3] > rect[1], (name, code, list(rect))
            assert any(pixels.raw[3::4]), name
            if case["video"]:
                assert dll.vmod_reads_video(ctx), name
            if name == "layer-shine":
                assert dll.vmod_reads_video(ctx), name
            if name == "video-turn":
                center = (WIDTH * (HEIGHT // 2) + WIDTH // 2) * 4
                assert pixels.raw[center:center+4] == bytes(((center+1) % 256, (center+2) % 256, center % 256, 255))
            result = path / (name + ".rgba")
            if 'reference' in case:
                assert pixels.raw == (path / (case['reference'] + '.rgba')).read_bytes(), name + ' fallback'
            if name == 'split-tone':
                bare = (path / 'split-base.rgba').read_bytes()
                toned = pixels.raw
                assert toned != bare, 'missing combining mark'
                for y in range(HEIGHT):
                    tail = slice(4 * (WIDTH * y + 140), 4 * WIDTH * (y + 1))
                    assert toned[tail] == bare[tail], 'mark displaced next vertical glyph'
            if gpu:
                assert result.read_bytes() == pixels.raw, name + " Vulkan differs"
            else:
                result.write_bytes(pixels.raw)
        print(dll.vmod_gpu_name(ctx).decode(), len(bundle["cases"]), "frames",
              dll.vmod_gpu_passes(ctx), "GPU passes", dll.vmod_gpu_fallbacks(ctx), "fallbacks", flush=True)
        if gpu:
            assert dll.vmod_gpu_passes(ctx) > 0 and not dll.vmod_gpu_fallbacks(ctx)
    finally:
        dll.vmod_destroy(ctx)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("library", type=Path)
    parser.add_argument("web", type=Path, nargs="?")
    parser.add_argument("--all-tags", action="store_true", help="also exercise every active tag")
    parser.add_argument("--vulkan", action="store_true")
    parser.add_argument("--keep", type=Path, help="directory for test inputs and raw native frames")
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as folder:
        path = (args.keep or Path(folder)).resolve()
        bundle = fixtures(path, args.all_tags)
        native(args.library, path, bundle)
        if args.vulkan:
            native(args.library, path, bundle, True)
        if args.web:
            subprocess.run(["node", str(HERE / "web.mjs"), str(args.web.resolve()), str(path)], check=True)


if __name__ == "__main__":
    main()
