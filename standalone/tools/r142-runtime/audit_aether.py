#!/usr/bin/env python3
"""Compare matching R141/R142 output entries, optionally compile host GLES.
Usage: audit_aether.py converter baseline.vivify candidate.vivify output_dir"""
from pathlib import Path
import sys,struct,subprocess,re,collections,tempfile
conv,baseline,candidate,out=map(Path,sys.argv[1:]);out.mkdir(parents=True,exist_ok=True)
helper=(Path(__file__).resolve().parents[1]/'wireframe-mono/test_donors.py').read_text();exec(helper[helper.index('def cab('):helper.index('\ndef extract(')])
def extract(path):
    with tempfile.NamedTemporaryFile() as f:
        f.write(cab(path));f.flush();p=subprocess.run([str(conv),'--inspect',f.name],stdout=subprocess.PIPE,check=True,text=True)
    results={};name=''
    for line in p.stdout.splitlines():
        if line.startswith('shader='):name=line[7:].split(' platforms=')[0]
        if line.startswith('entry ') and ' code=' in line:
            meta,code=line.split(' code=',1);fields=dict(re.findall(r'(\w+)=([^ ]*)',meta));code=code.replace('\\n','\n')
            if '#ifdef FRAGMENT\n' in code and '#ifdef VERTEX\n' in code:results[(name,fields['blob'],fields['type'])]=code
    return results
old=extract(baseline);new=extract(candidate);assert old.keys()==new.keys(),(len(old),len(new));counts=collections.defaultdict(lambda:[0,0,0]);(out/'before').mkdir(exist_ok=True);(out/'after').mkdir(exist_ok=True)
for i,(key,a) in enumerate(old.items()):
    b=new[key]
    if a==b:continue
    af=a.split('#ifdef FRAGMENT\n',1)[1];bf=b.split('#ifdef FRAGMENT\n',1)[1];k=key[0];c=counts[k];c[0]+=1;c[1]+=af.count('BitsTo');c[2]+=bf.count('BitsTo');
    if '#ifdef GEOMETRY' not in a and '#ifdef GEOMETRY' not in b:
        (out/'before'/f'{i}.glsl').write_text(a);(out/'after'/f'{i}.glsl').write_text(b)
print('Matched combined entries:',len(old));print('Changed entries / fragment bit reinterpretation tokens (before -> after):')
for k,(n,a,b) in sorted(counts.items()):print(k,n,a,'->',b)
print('Total:',sum(c[0] for c in counts.values()),sum(c[1] for c in counts.values()),'->',sum(c[2] for c in counts.values()))
