#!/usr/bin/env python3
"""Read existing grass root caches copied from Quest; no runtime logging.
Usage: python inspect_cache.py path/to/GrassRoots [more files/directories]
Counts are cache data, not proof of the number of submitted triangles.
"""
import struct,sys
from pathlib import Path
paths=[]
for arg in sys.argv[1:]:
 p=Path(arg);paths.extend(sorted(p.glob('*.bin')) if p.is_dir() else [p])
for p in paths:
 with p.open('rb') as f:header=f.read(32)
 if len(header)!=32:print(p.name,'invalid header');continue
 magic,key,count,checksum=struct.unpack('<4Q',header)
 if magic!=0x3253544f4f524756 or count==0 or count>8_000_000 or p.stat().st_size!=32+40*count:print(p.name,'invalid root-cache layout');continue
 print(f'{p.name}: {count:,} cached roots; {3*count:,} generated vertices (before mixed-mesh base vertices)')
