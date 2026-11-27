#!/usr/bin/env python3
"""Regression smoke test, using synthetic frames and optional real ZIP."""
import argparse, hashlib, json, pathlib, subprocess, tempfile, zipfile
p=argparse.ArgumentParser();p.add_argument('binary',type=pathlib.Path);p.add_argument('--real',type=pathlib.Path);a=p.parse_args();exe=str(a.binary.resolve())
def crc(b):
    c=0
    for x in b:
        c^=x<<16
        for _ in range(8): c=((c<<1)^(0x1864cfb if c&0x800000 else 0))&0xffffff
    return c.to_bytes(3,'big')
def audit(z,root):
    path=subprocess.check_output([exe,'audit',str(z),str(root),'2026-11-26','base'],text=True).strip();return pathlib.Path(path),json.loads(pathlib.Path(path).read_text())
with tempfile.TemporaryDirectory() as t:
    t=pathlib.Path(t);z=t/'fixture.zip'; payload=bytes.fromhex('fff220'); head=b'\xd3\x00\x03'+payload; frame=head+crc(head)
    with zipfile.ZipFile(z,'w') as f:
        f.writestr('G0338A07.102',frame);f.writestr('dup/G0338A07.102',frame);f.writestr('G0338B07.102',frame[:-1]+bytes([frame[-1]^1]));f.writestr('../../escape.txt','safe')
    path,r=audit(z,t/'runs');assert r['file_count']==4 and r['unique_count']==3
    assert r['files'][0]['atom']['frames_valid']==1 and r['files'][2]['atom']['crc_or_length_failures']>=1
    assert not (t/'escape.txt').exists() and not (t.parent/'escape.txt').exists()
    assert hashlib.sha256((path.parent/'source.zip').read_bytes()).hexdigest()==r['source_sha256']
    assert r['ready_for_ppk'] is False
    z2=t/'bad.zip';z2.write_bytes(b'bad');assert subprocess.run([exe,'audit',str(z2),str(t/'runs'),'2026-11-26','base'],capture_output=True).returncode!=0
    assert len(list((t/'runs').iterdir()))==1
    print('PASS: CRC, duplicatas, preservacao, caminho ZIP, rollback, bloqueio PPK')
    if a.real:
        _,r=audit(a.real,t/'real');assert (r['file_count'],r['unique_count'],r['geographic_point_count'])==(24,22,2)
        main=next(f for f in r['files'] if f.get('bytes')==2104548 and 'atom' in f);assert main['atom']['frames_valid']==6930 and main['atom']['crc_or_length_failures']==0 and main['atom']['gps_week_mod1024']=={'398':648}
        assert len(r['candidate_raw_files'])==1
        print('PASS: levantamento real 26/11/2026')
