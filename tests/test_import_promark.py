#!/usr/bin/env python3
"""Regressão GNSS-LAB DIR-003: arquivos reais, sem modificar levantamentos existentes."""
import argparse, collections, csv, hashlib, io, json, pathlib, subprocess, tempfile, zipfile, math

CASES = [
    ('base(1).zip', 'base', 24, 2, 1, '487288f573da9f71d412ed76d01b75f2335ee905427224511157170996ec1051'),
    ('rover.zip', 'rover', 19, 13, 0, 'c2a4b4dd3611f65ba9fe874b4b10617430acb21d8864f96af000d44e57dd7a92'),
    ('rover(1).zip', 'rover', 3, 120, 0, '126ce0aeed0b26486379bad7efc4aa012bec98b112efd9e68fab96a0b09e1f14'),
]


def check(ok, message):
    if not ok:
        raise AssertionError(message)


def source(path, case):
    name, role, count, npts, ncand, digest = case
    check(hashlib.sha256(path.read_bytes()).hexdigest() == digest, f'{name}: SHA-256 diferente da referência')
    result = []
    with zipfile.ZipFile(path) as z:
        check(z.testzip() is None, f'{name}: ZIP corrompido')
        check(sum(not i.is_dir() for i in z.infolist()) == count, f'{name}: quantidade de arquivos')
        for i in z.infolist():
            if not i.filename.lower().endswith('.csv'):
                continue
            raw = z.read(i)
            lines = raw.decode('utf-8-sig', errors='replace').splitlines()
            if len(lines) < 2 or not lines[1].startswith('Id,Description,X,Y,Z,'):
                continue
            crs = (
                'EPSG:4674' if lines[0].startswith('COMPD_CS["BRAZIL/SIRGAS 2000",GEOGCS[')
                else 'EPSG:4326' if lines[0].startswith('COMPD_CS["WGS 84",GEOGCS[')
                else None
            )
            if not crs:
                continue
            for line, r in enumerate(csv.DictReader(io.StringIO('\n'.join(lines[1:]))), 3):
                result.append((i.filename, hashlib.sha256(raw).hexdigest(), line, crs, r))
    check(len(result) == npts, f'{name}: contagem de referência')
    if name == 'rover(1).zip':
        rows = [r for *_, r in result]
        check([r['Id'] for r in rows] == [f'{i:04d}' for i in range(99, 219)], 'IDs de Telado02')
        check(collections.Counter(r['Status'] for r in rows) == {'SDGPS': 63, 'RAW': 57}, 'Status originais')
        check(all(r['Occupation time'] == '30' and r['Antenna height'] == '2.110' for r in rows), 'Ocupação/antena')
        check(all((r['Year'], r['Month'], r['Day']) == ('2007', '4', '12') for r in rows), 'Data original')
        check(all((r['X'], r['Y']) != (r['Longitude'], r['Latitude']) for r in rows), 'Conjuntos de coordenadas distintos')
    return result


def audit(exe, path, root, case, expected):
    name, role, count, npts, ncand, digest = case
    out = subprocess.check_output([str(exe), 'audit', str(path), str(root), '2026-11-26', role], text=True).strip().splitlines()[-1]
    report_path = pathlib.Path(out)
    a = json.loads(report_path.read_text())
    check(a['file_count'] == count, f'{name}: file_count')
    check(a['geographic_point_count'] == npts, f'{name}: geographic_point_count esperado {npts}, obtido {a["geographic_point_count"]}')
    check(len(a['candidate_raw_files']) == ncand, f'{name}: candidatos brutos')
    check(a['ready_for_ppk'] is False, f'{name}: PPK deve permanecer bloqueado')
    check(hashlib.sha256((report_path.parent / 'source.zip').read_bytes()).hexdigest() == digest, 'Preservação do ZIP')
    indexed = {(p['source'], p['line']): p for p in a['points']}
    for src, h, line, crs, r in expected:
        p = indexed[(src, line)]
        check(p['id'] == r['Id'] and p['sha256'] == h, f'{src}:{line}: ID/proveniência')
        check(p.get('native_crs') == crs, f'{src}:{line}: native_crs')
        for key, orig in [('longitude', 'X'), ('latitude', 'Y'), ('altitude_elipsoidal_m', 'Z')]:
            check(math.isclose(p[key], float(r[orig]), rel_tol=0, abs_tol=1e-9), f'{src}:{line}: {key} nativo')
        for key, value in r.items():
            if value is not None:
                check(p['original_fields'].get(key) == value, f'{src}:{line}: campo original {key}')
        check(p['quality'] == 'nao_pos_processado', f'{src}:{line}: qualidade')
        check(p['record_status'] == ('incompleto' if any(v is None for v in r.values()) else 'completo'), f'{src}:{line}: completude')
    if role == 'base':
        f = next(f for f in a['files'] if f.get('bytes') == 2104548 and 'atom' in f)
        check(f['atom']['frames_valid'] == 6930 and f['atom']['crc_or_length_failures'] == 0 and f['atom']['gps_week_mod1024'] == {'398': 648}, 'Regressão ATOM base')
    if name == 'rover(1).zip':
        f = next(f for f in a['files'] if f['source'].endswith('G0405A10.001'))
        check(f['atom']['observations'] == 0, 'Não há MES neste arquivo')
    with (report_path.parent / 'points.csv').open(newline='', encoding='utf-8') as f:
        rows = list(csv.DictReader(f))
    check(len(rows) == npts, f'{name}: exportação CSV')
    check(all(r.get('native_crs') in ('EPSG:4674', 'EPSG:4326') for r in rows), f'{name}: CRS na exportação')
    print(f'PASS importador: {name} — {npts} pontos, {ncand} candidatos')


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('--data', required=True, type=pathlib.Path, help='Diretório com os três ZIPs originais')
    mode = p.add_mutually_exclusive_group(required=True)
    mode.add_argument('--binary', type=pathlib.Path, help='Executável GNSS-LAB atualizado')
    mode.add_argument('--reference-only', action='store_true', help='Conferir somente arquivos e valores de referência; não testa o importador')
    args = p.parse_args()
    with tempfile.TemporaryDirectory(prefix='gnss-lab-regression-') as d:
        for case in CASES:
            path = (args.data / case[0]).resolve()
            expected = source(path, case)
            print(f'PASS referência: {case[0]} — {len(expected)} registros', flush=True)
            if args.binary:
                audit(args.binary.resolve(), path, pathlib.Path(d), case, expected)
    print('Referências verificadas; importador NÃO executado.' if args.reference_only else 'PASS: regressão de importação DIR-003')


if __name__ == '__main__':
    main()
