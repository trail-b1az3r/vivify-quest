#!/usr/bin/env python3
"""Repack the one-node private UnityFS bundle with a patched SerializedFile."""
from pathlib import Path
import struct,sys,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
sys.path.insert(0,str(root/'tools/bundleconvert'))
from mkbundle import read_converted
source=root/'assets/depth/DepthBlitQuest.raw.bundle'
target=root/'assets/depth/DepthBlitQuest.bundle'
version,unity,revision,nodes,data=read_converted(source)
assert len(nodes)==1 and nodes[0][0]==0 and nodes[0][1]==len(data)
with tempfile.TemporaryDirectory() as td:
    td=Path(td); (td/'old.sf').write_bytes(data)
    exe=td/'patch'
    subprocess.run(['g++','-std=c++20','-O1','-I'+str(root/'include'),str(root/'tools/depth-contract/patch_depth_array.cpp'),str(root/'src/VivifySerializedFile.cpp'),'-o',str(exe)],check=True)
    subprocess.run([str(exe),str(td/'old.sf'),str(td/'new.sf')],check=True)
    patched=(td/'new.sf').read_bytes()
name=nodes[0][3].encode(); flags=nodes[0][2]
info=bytes(16)+struct.pack('>iIIHiqqI',1,len(patched),len(patched),0,1,0,len(patched),flags)+name+b'\0'
header=b'UnityFS\0'+struct.pack('>I',version)+unity+b'\0'+revision+b'\0'
sizeoff=len(header); header+=struct.pack('>QIII',0,len(info),len(info),0x40)
if version>=7: header+=bytes((-len(header))%16)
output=bytearray(header+info+patched);struct.pack_into('>Q',output,sizeoff,len(output))
target.write_bytes(output)
assert read_converted(target)[4]==patched
print(f'Rebuilt {target.name}: {len(output)} bytes')
