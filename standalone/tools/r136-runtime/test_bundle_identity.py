"""Run on real lowered Flux bundle pairs (staged path, isolated path).
Checks exact payload equivalence after reversing the verified CAB rename.
Usage: python test_bundle_identity.py LOW NORMAL (both have adjacent .stage files).
"""
from pathlib import Path
import sys
sys.path.insert(0,str(Path(__file__).resolve().parents[1]/'bundleconvert'))
from mkbundle import read_converted
assert len(sys.argv)==3
names=[]
for dest in sys.argv[1:]:
    *_, oldnodes, olddata=read_converted(dest+'.stage')
    *_, nodes, data=read_converted(dest)
    old=oldnodes[0][3][:36];new=nodes[0][3][:36]
    assert old!=new and old.startswith('CAB-') and new.startswith('CAB-')
    assert [(o,s,f,n.replace(old,new)) for o,s,f,n in oldnodes]==nodes
    for o,s,f,n in nodes:
        part=data[o:o+s];prior=olddata[o:o+s]
        if n==new:
            assert old.encode() not in part
            assert part.replace(new.encode(),old.encode())==prior
        else: assert part==prior
    names.append(new)
    print('Exact resource and serialized payload equivalence:',Path(dest).name)
assert names[0]!=names[1]
print('Distinct Low and Normal internal CAB identities verified')
