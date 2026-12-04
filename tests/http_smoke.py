#!/usr/bin/env python3
import argparse
import concurrent.futures
import getpass
import http.client
import json
import pathlib
import socket
import stat
import subprocess
import tempfile
import time
import zipfile

p = argparse.ArgumentParser()
p.add_argument('binary', type=pathlib.Path)
p.add_argument('--real', type=pathlib.Path)
a = p.parse_args()
exe = a.binary.resolve()
web = pathlib.Path(__file__).resolve().parents[1] / 'web'

with tempfile.TemporaryDirectory() as t:
    root = pathlib.Path(t)
    session_file = root / 'runtime' / 'session.json'
    with socket.socket() as probe:
        probe.bind(('127.0.0.1', 0))
        port = probe.getsockname()[1]
    host = f'127.0.0.1:{port}'
    proc = subprocess.Popen(
        [
            str(exe),
            'serve',
            str(root / 'runs'),
            str(web),
            str(port),
            '--session-file',
            str(session_file),
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    idle = None

    def req(path, method='GET', body=None, headers=None):
        c = http.client.HTTPConnection('127.0.0.1', port, timeout=3)
        try:
            c.request(method, path, body=body, headers=headers or {})
            r = c.getresponse()
            return r.status, r.read(), dict(r.getheaders())
        finally:
            c.close()

    try:
        for _ in range(60):
            try:
                idle = socket.create_connection(('127.0.0.1', port), timeout=0.2)
                break
            except OSError:
                if proc.poll() is not None:
                    raise RuntimeError(proc.stderr.read())
                time.sleep(0.1)
        assert idle is not None
        time.sleep(0.1)

        assert session_file.is_file(), 'session file missing'
        assert stat.S_IMODE(session_file.stat().st_mode) == 0o600
        assert stat.S_IMODE(session_file.parent.stat().st_mode) == 0o700
        session_info = json.loads(session_file.read_text())
        token = session_info['token']
        assert session_info['os_identity']['username'] == getpass.getuser()

        with concurrent.futures.ThreadPoolExecutor(max_workers=4) as pool:
            results = list(pool.map(req, ['/', '/style.css', '/app.js', '/api/runs']))
        assert all(x[0] == 200 for x in results[:3]), results[:3]
        assert results[3][0] == 401, results[3]
        assert json.loads(results[3][1])['code'] == 'SESSION_AUTH_REQUIRED'
        assert b'GNSS-LAB' in results[0][1]

        idle.settimeout(7)
        assert idle.recv(1) == b''
        idle.close()
        idle = None
        print('PASS: conexao ociosa nao bloqueia, gate 401 ativo e sessao 0600 criada')

        st_redir, _, hdrs_redir = req(f'/?token={token}')
        assert st_redir == 302, st_redir
        cookie_hdr = hdrs_redir.get('Set-Cookie', '')
        assert f'gnss_lab_session={token}' in cookie_hdr

        auth_hdrs = {'Authorization': f'Bearer {token}'}
        st_sess, body_sess, _ = req('/api/session', headers=auth_hdrs)
        assert st_sess == 200, (st_sess, body_sess)
        sess_json = json.loads(body_sess)
        assert sess_json['authenticated'] is True
        assert sess_json['os_identity']['username'] == getpass.getuser()

        assert json.loads(req('/api/runs', headers=auth_hdrs)[1]) == []

        z = root / 'fixture.zip'
        with zipfile.ZipFile(z, 'w') as f:
            f.writestr('test.txt', 'GNSS')
        data = a.real.read_bytes() if a.real else z.read_bytes()
        status, body, _ = req(
            '/api/import',
            'POST',
            data,
            {
                'Content-Type': 'application/zip',
                'Origin': 'http://' + host,
                'X-Survey-Date': '2026-11-26',
                'X-Survey-Role': 'base',
                'Authorization': f'Bearer {token}',
            },
        )
        assert status == 200, (status, body)
        report = json.loads(body)
        assert report['ready_for_ppk'] is False
        assert report['os_account'].startswith(getpass.getuser() + '@')
        assert report['imported_by'] == report['os_account']
        if a.real:
            assert (report['file_count'], report['unique_count'], report['geographic_point_count']) == (24, 22, 2)
        assert len(json.loads(req('/api/runs', headers=auth_hdrs)[1])) == 1
        assert req('/api/runs/' + report['id'] + '/points.csv', headers=auth_hdrs)[0] == 200
        st_audit, body_audit, _ = req('/api/audit', headers=auth_hdrs)
        assert st_audit == 200
        assert any(ev['action'] == 'run.import' for ev in json.loads(body_audit)['events'])
        assert req(
            '/api/import',
            'POST',
            data,
            {
                'Content-Type': 'application/zip',
                'Origin': 'https://example.org',
                'X-Survey-Date': '2026-11-26',
                'X-Survey-Role': 'base',
                'Authorization': f'Bearer {token}',
            },
        )[0] == 400
        print('PASS: importacao HTTP autenticada, historico, auditoria OS e rejeicao de Origin externo')
    finally:
        if idle:
            idle.close()
        proc.terminate()
        proc.wait(timeout=5)
        assert not session_file.exists(), 'session file was not removed on SIGTERM'
