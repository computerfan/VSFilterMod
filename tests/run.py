"""run.py [VSFilterMod.dll] [name ...]: runs the tests, one file after another, and says which failed.

    python tests/run.py                                  the 64-bit filter where the solution builds it
    python tests/run.py dist/x64/VSFilterMod.dll         this one
    python tests/run.py dist/x64/VSFilterMod.dll curve   only the files with "curve" in their name

Needs a 64-bit Python with numpy, and the font Arial. A test draws frames through the filter's CSRI interface and
holds them against what they must be: the same script written another way, or values worked out in Python. A line
of a test's output begins with ok, or says BAD or WRONG; the last line here counts them. The exit code is 1 when a
check failed, a test stopped, or a test checked nothing."""
import os, re, subprocess, sys, time

HERE = os.path.dirname(os.path.abspath(__file__))
args = sys.argv[1:]
env = dict(os.environ, PYTHONIOENCODING='utf-8')
if args and args[0].lower().endswith('.dll'):
    env['VSFILTERMOD_DLL'] = os.path.abspath(args.pop(0))
dll = env.get('VSFILTERMOD_DLL') or os.path.join(HERE, '..', 'bin', 'x64', 'VSFilter', 'Release (MOD)', 'VSFilterMod.dll')
if not os.path.isfile(dll):
    sys.exit('no filter at ' + os.path.abspath(dll))
print('the filter:', os.path.abspath(dll), flush=True)

tests = sorted(f for f in os.listdir(HERE) if f.startswith('t_') and f.endswith('.py'))
if args:
    tests = [f for f in tests if any(a in f for a in args)]
failed = []
for f in tests:
    print('\n===== ' + f, flush=True)
    start = time.time()
    r = subprocess.run([sys.executable, '-X', 'utf8', os.path.join(HERE, f)], cwd=HERE, env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, encoding='utf-8', errors='replace')
    good = len(re.findall(r'\bok\b', r.stdout))
    wrong = [l for l in r.stdout.splitlines() if re.search(r'\bBAD\b|\bWRONG\b', l) and not re.match(r'WRONG: 0\b', l)]
    # (a passing run is quiet here: its lines are in the output only when something is wrong, or when asked for)
    if wrong or r.returncode or not good or os.environ.get('TESTS_SHOW'):
        print(r.stdout.rstrip(), flush=True)
    why = '%d checks failed' % len(wrong) if wrong else 'stopped with code %d' % r.returncode if r.returncode else 'checked nothing' if not good else ''
    print('%s: %s, %d checks ok, %.0f s' % (f, why or 'passed', good, time.time() - start), flush=True)
    if why:
        failed.append(f)
        for l in wrong[:40]:
            print('    ' + l[:200])
print('\n%d of %d test files failed%s' % (len(failed), len(tests), ': ' + ' '.join(failed) if failed else ''))
sys.exit(1 if failed or not tests else 0)
