"""t_gpu_switch.py: the setting for the GPU, changed while a video plays: it counts at once for the scripts that are open, is
written to the registry, and never changes the picture. The same for the choice of a GPU by its name, with this PC's driver given to
Vulkan twice, so that there are two of one name. Then the box and the list on the page Misc of the filter's settings. The filter gets
settings of its own, and the page is in a window that is never shown.

Without a GPU that can do it (as on GitHub) the processor draws all of this, and only the pictures and the setting are compared."""
import ctypes as C, json, os, re, shutil, subprocess, sys, tempfile, time, winreg
from concurrent.futures import ThreadPoolExecutor
from ctypes import wintypes as W
from player import P, Com, Guid, Player, Settings, call, good, guid, put

SWITCH, PAGE, SITE = guid('7C1D0F7E-5A0B-4B53-9C86-2E1B7F0D4A61'), guid('A8B25C0E-0894-4531-B668-AB1599FAF7F6'), guid('B196B28C-BAB4-101A-B69C-00AA00341D07')
TIMES = [.33 + k * .039 for k in range(8)]; WIDE, HIGH = 1280, 720; BOX, LIST = 316, 317


def twice(home):
    """a file that gives Vulkan this PC's driver once more"""
    try:
        with winreg.OpenKey(winreg.HKEY_LOCAL_MACHINE, r'SYSTEM\CurrentControlSet\Control\Class\{4d36e968-e325-11ce-bfc1-08002be10318}') as k:
            for i in range(99):
                try:
                    with winreg.OpenKey(k, winreg.EnumKey(k, i)) as d: at = winreg.QueryValueEx(d, 'VulkanDriverName')[0]
                except FileNotFoundError: continue
                at = at if isinstance(at, str) else at[0]
                with open(at, encoding='utf-8') as f: icd = json.load(f)['ICD']
                to = os.path.join(home, 'again.json'); icd['library_path'] = os.path.normpath(os.path.join(os.path.dirname(at), icd['library_path']))
                with open(to, 'w', encoding='utf-8') as f: json.dump({'file_format_version': '1.0.1', 'ICD': icd}, f)
                return to
    except (OSError, KeyError, ValueError, IndexError): return None


def child(name, ahead, log):
    from t_gpu import SCENES
    own = Settings({('General', 'RenderAhead'): 0}); home = tempfile.mkdtemp(prefix='vsfm_t_gpu_switch_'); same = True
    def saved(value='GPU'):
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Gabest\VSFilterMod\General') as k:
            try: return winreg.QueryValueEx(k, value)[0]
            except FileNotFoundError: return None
    def say(what): print('--- ' + what, file=sys.stderr, flush=True)
    try:
        with open(os.path.join(home, 'film.ass'), 'wb') as f: f.write(SCENES[name])
        def player(): p = Player('RGB32', WIDE, HIGH, os.path.join(home, 'film.mkv'), before=lambda q: None); p.play(); return p
        data = bytes([70, 60, 50, 0]) * (WIDE * HIGH)
        def frame(p, t):
            p.frame(data, t); end = time.time() + 20
            while p.out is None and time.time() < end: time.sleep(.002)   # (drawn ahead, it comes from a thread of its own)
            return p.out
        def draw(p, rests):
            r = [frame(p, t) for t in TIMES]
            for rest in rests: time.sleep(rest); r += [frame(p, t) for t in TIMES]
            return r
        # until the threads have their copies of the script, a frame is drawn without them: onto a picture of its own, which is then laid over
        # the video, and rounded there. The threads draw onto the video. So there are two right pictures, some levels apart
        first = player(); right = [{a} for a in draw(first, ())]; p = first
        if ahead:
            with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r'Software\Gabest\VSFilterMod\General', 0, winreg.KEY_SET_VALUE) as k: winreg.SetValueEx(k, 'RenderAhead', 0, winreg.REG_DWORD, ahead)
            p = player(); draw(p, (1,))
            for k, a in enumerate(draw(p, ())): right[k].add(a)
        switch = P(); has = not call(p.p, 0, C.byref(SWITCH), C.byref(switch), types=(P, P))
        def get(): v = C.c_bool(); good(call(switch, 3, C.byref(v), types=(P,)), 'get_Gpu'); return v.value
        def turn(on): hr = call(switch, 4, on, types=(C.c_bool,)); good(hr, 'put_Gpu'); return hr
        text = C.oledll.oleaut32.SysFreeString; text.argtypes = [P]; text.restype = None
        def ask(n): b = P(); good(call(switch, n, C.byref(b), types=(P,)), 'a name'); r = C.wstring_at(b.value) if b.value else ''; text(b); return r
        def choose(name): hr = call(switch, 6, name, types=(C.c_wchar_p,)); good(hr, 'put_GpuDevice'); return hr
        shown = all(a and a != data for w in right for a in w); state = [has, not get(), saved() is None]
        def words():
            with open(log, encoding='utf-8', errors='replace') as f: return f.read().rpartition('--- ')[2]
        card = [True]
        def again(wait=True):
            """plays on until the card has drawn: it is started in the background, and a thread that waits for it gets it from another only after 3 seconds"""
            start = time.time(); ok = True
            while True:
                ok &= all(a in right[k] for k, a in enumerate(draw(p, ()))); said = words()
                if not wait or not card[0] or re.search(r'VSFM %s (render|verified)' % name, said): break
                if re.search(r'VSFM %s unavailable' % name, said) or time.time() - start > 25: card[0] = False; break
                time.sleep(.3)
            print('(%.1f s)' % (time.time() - start), file=sys.stderr, flush=True); return ok and all(a in right[k] for k, a in enumerate(draw(p, ())))
        say('on'); state += [turn(True) == 0, get(), saved() == 1, turn(True) == 1]; same &= again()
        state += [turn(False) == 0, not get(), saved() == 0]; time.sleep(.5); say('off'); same &= again(False)   # (a thread that draws ahead may be in the middle of a frame)
        say('on again'); state += [turn(True) == 0, saved() == 1]; same &= again()
        say('hasty')
        for k in range(9): state += [turn(k % 2 == 1) == 0]; same &= frame(p, TIMES[k % 2]) in right[k % 2]
        state += [turn(True) == 0]; same &= again()
        names = ask(7).split('\n')[:-1]; print('GPUs: %s' % names, file=sys.stderr, flush=True); state += [ask(5) == '', saved('GPUDevice') is None]
        state += [all(ask(7).split('\n')[:-1] == names for _ in range(12))]   # asked for again at once
        if names:
            for k, one in enumerate((names[-1], 'No such GPU', names[0].upper(), '')):
                say('gpu %d' % k); state += [choose(one) == 0, choose(one) == 1, ask(5) == one, saved('GPUDevice') == one]; same &= again()
        say('page'); state += page(p, get, saved, names); same &= again()
        say('end'); print('shown' if shown else 'NOTHING SHOWN', 'same' if same else 'OTHER', 'set' if all(state) else 'WRONG %s' % state)
    finally:
        own.remove(); sys.stdout.flush(); shutil.rmtree(home, ignore_errors=True); os._exit(0)


def page(p, get, saved, names):
    """clicks the box, and picks from the list; what then is true"""
    u = C.windll.user32; u.CreateWindowExW.restype = u.GetDlgItem.restype = u.GetWindow.restype = W.HWND; u.CreateWindowExW.argtypes = [W.DWORD, W.LPCWSTR, W.LPCWSTR, W.DWORD] + [C.c_int] * 4 + [W.HWND, P, P, P]
    u.GetDlgItem.argtypes = [W.HWND, C.c_int]; u.GetWindow.argtypes = [W.HWND, W.UINT]; u.SendMessageW.argtypes = [W.HWND, W.UINT, C.c_size_t, C.c_ssize_t]; u.GetWindowTextW.argtypes = [W.HWND, W.LPWSTR, C.c_int]
    factory, q = P(), P()
    good(p.dll.DllGetClassObject(C.byref(PAGE), C.byref(guid('00000001-0000-0000-C000-000000000046')), C.byref(factory)), 'the page')
    good(call(factory, 3, None, C.byref(guid('B196B28D-BAB4-101A-B69C-00AA00341D07')), C.byref(q), types=(P, P, P)), 'IPropertyPage')
    site = Com((SITE, [((C.c_ulong,), lambda *_: 0), ((P,), lambda *_: -2147467263), ((P,), lambda *_: -2147467263), ((P,), lambda *_: 1)])); good(call(q, 3, site.p, types=(P,)), 'SetPageSite')
    good(call(q, 7, 1, C.byref(P(p.p.value)), types=(C.c_ulong, P)), 'SetObjects')
    parent = u.CreateWindowExW(0, 'STATIC', '', 0x80000000, 0, 0, 600, 500, None, None, None, None); place = W.RECT(0, 0, 600, 500); good(call(q, 4, parent, C.byref(place), 0, types=(W.HWND, P, C.c_int)), 'Activate')
    box = u.GetDlgItem(u.GetWindow(parent, 5), BOX); words = C.create_unicode_buffer(99); u.GetWindowTextW(box, words, 99); usable = bool(u.IsWindowEnabled(W.HWND(box)))
    def ticked(): return u.SendMessageW(box, 0xf0, 0, 0)
    r = [words.value == 'Use the &GPU where it is faster', usable == (C.sizeof(P) == 8)]
    def items(): lst = u.GetDlgItem(u.GetWindow(parent, 5), LIST); n = u.SendMessageW(lst, 0x146, 0, 0); r = [C.create_unicode_buffer(300) for _ in range(n)]; [u.SendMessageW(lst, 0x148, k, C.addressof(b)) for k, b in enumerate(r)]; return [b.value for b in r], u.SendMessageW(lst, 0x147, 0, 0), bool(u.IsWindowEnabled(W.HWND(lst)))
    def pick(k): lst = u.GetDlgItem(u.GetWindow(parent, 5), LIST); u.SendMessageW(lst, 0x14e, k, 0); u.SendMessageW(u.GetWindow(parent, 5), 0x111, 1 << 16 | LIST, lst)
    full = ['Automatic'] + names; r += [items() == (full, 0, usable)]
    if usable:   # as many clicks as leave it on; "Apply changes immediately" is on, as it is at first
        r += [ticked() == 1]; u.SendMessageW(box, 0xf5, 0, 0); r += [ticked() == 0, not get(), saved() == 0, items() == (['Automatic'], 0, False)]; u.SendMessageW(box, 0xf5, 0, 0); r += [ticked() == 1, get(), saved() == 1, items() == (full, 0, True)]
        for k in range(len(names), -1, -1): pick(k); r += [(saved('GPUDevice') or '') == ([''] + names)[k], items() == (full, k, True)]
    call(q, 5); call(q, 7, 0, None, types=(C.c_ulong, P)); call(q, 3, None, types=(P,)); u.DestroyWindow(W.HWND(parent)); return r


def run(name, ahead):
    env = {k: v for k, v in os.environ.items() if not k.startswith('VSFILTERMOD_') or k == 'VSFILTERMOD_DLL'}; env.update(VSFILTERMOD_PARTICLE_TRACE='1', VSFILTERMOD_NOISE_TRACE='1', VSFILTERMOD_GLASS_TRACE='1')
    n, log = tempfile.mkstemp(prefix='vsfm_t_gpu_switch_', suffix='.txt'); home = tempfile.mkdtemp(prefix='vsfm_t_gpu_switch_')   # what the filter says of the card: the player reads it too
    try:
        again = not ahead and twice(home)
        if again: env['VK_ADD_DRIVER_FILES'] = again
        r = subprocess.run([sys.executable, '-X', 'utf8', __file__, name, str(ahead), log], env=env, stdout=subprocess.PIPE, stderr=n, encoding='utf-8', errors='replace')
        with open(log, encoding='utf-8', errors='replace') as f: words = f.read()
    finally: os.close(n); os.remove(log); shutil.rmtree(home, ignore_errors=True)
    if r.stdout.strip() != 'shown same set': print(r.stdout[-600:], words[-2500:])
    return r.stdout, words


def main():
    bad = 0
    def check(ok, what): nonlocal bad; bad += not ok; print(('ok  ' if ok else 'BAD ') + what, flush=True)
    with ThreadPoolExecutor(3) as pool:
        jobs = [(name, ahead) for ahead in (2, 0) for name in ('noise', 'particles', 'glass')]
        for (name, ahead), (said, words) in zip(jobs, pool.map(lambda a: run(*a), jobs)):
            what = '%s, %s' % (name, 'drawn ahead by 2 threads' if ahead else 'one frame after the other')
            check('shown' in said and 'NOTHING' not in said, what + ': the script is seen'); check(' same' in said, what + ': the pictures of the processor, on, off, on again, after nine hasty changes and after the page')
            check(said.strip().endswith(' set'), what + ': the setting, the registry and the box on the page agree')
            parts = dict((a.split('\n', 1) + [''])[:2] for a in ('before\n' + words).split('--- ')); drawn = {k: len(re.findall(r'VSFM %s (?:render|verified)' % name, v)) for k, v in parts.items()}
            check('VSFM' not in parts['before'], what + ': no word of the card before it is switched on')
            print('     seconds until the card drew:', ' '.join('%s %s' % (k, m[1]) for k in ('on', 'on again', 'hasty', 'page') for m in [re.search(r'\((\S+) s\)', parts[k])]))
            if not drawn['on']: print('(no card for %s here)' % name); continue
            check(all(drawn[k] for k in ('on again', 'hasty', 'page')), what + ': the card draws once it is switched on, after nine hasty changes too: %s' % drawn); late = re.findall(r'VSFM %s (?!released).*' % name, parts['off']); check(not late, what + ': not after it is switched off%s' % (': %s' % late[:3] if late else ''))
            names = eval(re.search(r'GPUs: (.*)', words)[1]); by = [sorted(set(re.findall(r'VSFM %s device (.*)' % name, parts.get('gpu %d' % k, '')))) for k in range(4)]
            if not names: print('(OpenGL drew: Vulkan has no GPU to choose from here)'); continue
            want = [names[-1:], names[:1], names[:1], names[:1]]; vk = [[a for a in b if a in names] for b in by]   # (OpenGL has a name of its own for it, "NAME/PCIe/SSE2")
            print('     GPUs:', names); check(names and vk == want and all(a.startswith(names[0]) for b in by for a in b), what + ': the GPU that was chosen by its name draws, or the best one: %s' % by)
            if not ahead and len(names) > 1: check(names[1] == names[0] + ' #2', what + ': two of one name are told apart')
            check(not re.search(r'VSFM %s (mismatch|fallback|unavailable|allocation|error)' % name, words), what + ': no fault')
    print('BAD: %d' % bad if bad else 'all ok'); return bad


if __name__ == '__main__':
    child(sys.argv[1], int(sys.argv[2]), sys.argv[3]) if len(sys.argv) > 1 else sys.exit(main())
