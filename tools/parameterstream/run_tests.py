#!/usr/bin/env python3
"""A material property must never be set as a float and as an integer.

Unity 2022.3.33f1 (libunity of Beat Saber 1.40.8) hands a draw's shader values
to the graphics thread in a buffer it sizes beforehand, one entry per uniform
(GpuProgramParameters::UpdatePrepareValuesMaximumBufferSize). When a uniform's
name holds both a float and an integer, PrepareValues writes both. The buffer
is then too small, its end is lost, and the graphics thread reads what was in
memory before: SIGSEGV at libunity +0x13ee740.

42-flux crashed there 13 s in, on Monitor/SpriteSheetScreen: four int uniforms
whose materials hold floats. The second value is not needed either: Unity
converts the float when it uploads it to an int uniform
(GLESGpuProgramApplier::ApplyFloat). This reads the mod's sources for the only
call that can create one.
"""
from pathlib import Path
import re

repo = Path(__file__).resolve().parents[2]
failures = 0


def check(label, ok, detail=''):
    global failures
    print(('PASS  ' if ok else 'FAIL  ') + label + (f'\n      {detail}' if detail and not ok else ''))
    failures += not ok


call = re.compile(r'\bSet(?:Global)?Integer(?:Impl)?\s*\(')
found = []
for path in sorted([*(repo / 'src').rglob('*.cpp'), *(repo / 'include').rglob('*.hpp')]):
    for number, line in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        code = line.split('//')[0]
        # An Animator's integer parameters are not shader values.
        if call.search(code) and not re.search(r'\banimator\s*->', code):
            found.append(f'{path.relative_to(repo)}:{number}: {line.strip()}')
check('no shader property is set as an integer beside its float', not found, '\n      '.join(found))

print(f'\n{"all passed" if not failures else str(failures) + " failed"}')
raise SystemExit(bool(failures))
