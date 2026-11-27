#!/usr/bin/env python3
import argparse, concurrent.futures, http.client, json, pathlib, socket, subprocess, tempfile, time, zipfile
p=argparse.ArgumentParser(); p.add_argument('binary',type=pathlib.Path); p.add_argument('--real',type=pathlib.Path); a=p.parse_args()
exe=a.binary.resolve(); web=pathlib.Path(__file__).resolve().parents[1]/'web'
with tempfile.TemporaryDirectory() as t:
    root=pathlib.Path(t)
    with socket.socket() as probe:
        probe.bind(('127.0.0.1',0)); port=probe.getsockname()[1]
    host=f'127.0.0.1:{port}'
    proc=subprocess.Popen([str(exe),'serve',str(root/'runs'),str(web),str(port)],stdout=subprocess.PIPE,stderr=subprocess.PIPE,text=True)
    idle=None
    def req(path,method='GET',body=None,headers=None):
        c=http.client.HTTPConnection('127.0.0.1',port,timeout=3)
        try:
            c.request(method,path,body=body,headers=headers or {}); r=c.getresponse(); return r.status,r.read()
        finally: c.close()
    try:
        for _ in range(60):
            try: idle=socket.create_connection(('127.0.0.1',port),timeout=.2); break
            except OSError:
                if proc.poll() is not None: raise RuntimeError(proc.stderr.read())
                time.sleep(.1)
        assert idle is not None
        time.sleep(.1)
        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            results=list(pool.map(req,['/','/style.css','/app.js','/api/runs']))
        assert all(x[0]==200 for x in results)
        assert b'GNSS-LAB' in results[0][1] and json.loads(results[-1][1])==[]
        idle.settimeout(7); assert idle.recv(1)==b''; idle.close(); idle=None
        print('PASS: conexao ociosa nao bloqueia HTML/CSS/JS/API; timeout de cabecalho')
        z=root/'fixture.zip'
        with zipfile.ZipFile(z,'w') as f: f.writestr('test.txt','GNSS')
        data=a.real.read_bytes() if a.real else z.read_bytes()
        status,body=req('/api/import','POST',data,{'Content-Type':'application/zip','Origin':'http://'+host,'X-Survey-Date':'2026-11-26','X-Survey-Role':'base'})
        assert status==200,(status,body)
        report=json.loads(body); assert report['ready_for_ppk'] is False
        if a.real: assert (report['file_count'],report['unique_count'],report['geographic_point_count'])==(24,22,2)
        assert len(json.loads(req('/api/runs')[1]))==1
        assert req('/api/runs/'+report['id']+'/points.csv')[0]==200
        assert req('/api/import','POST',data,{'Content-Type':'application/zip','Origin':'https://example.org','X-Survey-Date':'2026-11-26','X-Survey-Role':'base'})[0]==400
        print('PASS: importacao HTTP, historico, exportacao e rejeicao de Origin externo')
    finally:
        if idle: idle.close()
        proc.terminate(); proc.wait(timeout=5)
