"""Provide embedded shader words to native tools that include Renderer.h outside the DLL."""
from pathlib import Path
import struct


def shaders(work, sdk):
    """The optional surface build consumes exactly the same validated shader bytes."""
    folder = Path(__file__).resolve().parents[1] / 'compute' / 'spirv'
    with (work / 'particle_code.h').open('w', encoding='ascii') as f:
        for stage in ('expose', 'composite', 'exposeLarge', 'exposeRotated', 'exposeSmallRotated', 'exposeExtended'):
            data = (folder / (stage + '.spv')).read_bytes()
            words = [f'0x{x:08x}' for x, in struct.iter_unpack('<I', data)]
            f.write('const uint32_t ' + stage + '[] = {\n')
            f.write(',\n'.join(','.join(words[i:i+10]) for i in range(0, len(words), 10)) + '};\n')
