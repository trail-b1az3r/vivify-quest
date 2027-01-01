#!/usr/bin/env python3
"""Synthetic UnityFS extraction tests; does not test Android MediaCodec."""
import struct, subprocess, tempfile, pathlib, sys
conv=sys.argv[1]
def box(tag, data): return struct.pack('>I',len(data)+8)+tag+data
clip=box(b'ftyp',b'isom\0\0\0\0')+box(b'moov',b'fake')+box(b'mdat',b'payload')
def archive(path, clips):
    # 65 MiB unrelated data before video, split into 1 MiB blocks.
    blocksize=1024*1024; padding=65*blocksize
    chunks=[bytes(blocksize)]*65; nodes=[(0,padding,0,b'CAB-filler.resS')]; off=padding
    for i,c in enumerate(clips):
        nodes.append((off,len(c),0,f'CAB-{i}.resource'.encode()));chunks.append(c);off+=len(c)
    info=bytes(16)+struct.pack('>i',len(chunks))+b''.join(struct.pack('>IIH',len(c),len(c),0) for c in chunks)+struct.pack('>i',len(nodes))+b''.join(struct.pack('>qqI',o,n,f)+p+b'\0' for o,n,f,p in nodes)
    head=b'UnityFS\0'+struct.pack('>I',6)+b'5.x.x\0'+b'2021.3.16f1\0'; head+=struct.pack('>QIII',len(head)+20+len(info)+off,len(info),len(info),0x40)
    with open(path,'wb') as f:
        f.write(head);f.write(info)
        for c in chunks:f.write(c)
with tempfile.TemporaryDirectory() as d:
    source=pathlib.Path(d)/'source'; output=pathlib.Path(d)/'video.mp4'
    for name,clips,ok in [('large archive',[clip],True),('truncated MP4',[clip[:-1]],False),('multiple clips',[clip,clip],False)]:
        output.unlink(missing_ok=True);archive(source,clips)
        run=subprocess.run([conv,'--extract-video',str(source),str(output)],capture_output=True)
        assert output.exists()==ok,(name,run.stdout,run.stderr)
        if ok: assert output.read_bytes()==clip
        assert not pathlib.Path(str(output)+'.part').exists()
        print('PASS:',name)
