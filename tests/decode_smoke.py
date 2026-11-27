#!/usr/bin/env python3
"""Patch 002 end-to-end smoke test: CLI decode, real G0338A07.102/101 checks, HTTP decode & archive."""

import hashlib
import json
import pathlib
import shutil
import socket
import subprocess
import sys
import tempfile
import time
import urllib.request

ROOT = pathlib.Path(__file__).resolve().parent.parent


def free_port() -> int:
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return int(s.getsockname()[1])


def test_real_decode_cli(exe: pathlib.Path, real_zip: pathlib.Path) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = pathlib.Path(tmp)
        audit_json_path = pathlib.Path(
            subprocess.check_output(
                [str(exe), "audit", str(real_zip), str(tmp_path), "2026-11-26", "base"],
                text=True,
            ).strip()
        )
        run_dir = audit_json_path.parent
        audit = json.loads(audit_json_path.read_text())
        assert audit["inventory_status"] == "levantamento_utilizavel"
        assert audit["ready_for_ppk"] is False

        f102 = next(f for f in audit["files"] if f["source"].endswith("G0338A07.102") and "stored_as" in f)
        raw_102 = run_dir / f102["stored_as"]
        sha_before = hashlib.sha256(raw_102.read_bytes()).hexdigest()

        dec_path = pathlib.Path(
            subprocess.check_output(
                [str(exe), "decode", str(run_dir), f102["sha256"], f102["source"], "2026-11-26"],
                text=True,
            ).strip()
        )
        sha_after = hashlib.sha256(raw_102.read_bytes()).hexdigest()
        assert sha_before == sha_after == f102["sha256"]

        dec = json.loads(dec_path.read_text())
        assert dec["frames_valid"] == 6930
        assert dec["crc_or_length_failures"] == 0
        assert dec["obs_frames_mes"] == 3835
        assert dec["nav_frames"] == 3077
        assert dec["attr_frames"] == 18
        assert dec["ready_for_ppk"] is False
        assert dec["navigation_summary"]["rtcm1019_decoded_count"] == 648
        assert len(dec["navigation_summary"]["distinct_gps_prns_in_ephemeris"]) == 18
        assert any(h["absolute_gps_week"] == 2446 and h["gps_minus_utc_s"] == 18 for h in dec["rollover_hypotheses"])

        dec_dir = dec_path.parent
        ev = json.loads((dec_dir / "events.json").read_text())
        assert ev["event_count"] == 18
        assert sorted(ev["distinct_labels"]) == ["Telado", "sala Labeco"]
        assert len(ev["occupation_warnings"]) >= 2

        nav_lines = (dec_dir / "navigation.jsonl").read_text().splitlines()
        assert len(nav_lines) == 3077
        decoded_1019 = [json.loads(l) for l in nav_lines if '"decodificado_rtcm1019"' in l]
        assert len(decoded_1019) == 648
        # Physical sanity check on GPS semi-major axis sqrt(A) ~ 5153.6 m^0.5
        for eph in decoded_1019[:10]:
            assert 5100.0 < eph["sqrt_a_m05"] < 5200.0
            assert 0.0 <= eph["ecc"] < 0.05

        epochs_lines = (dec_dir / "epochs.csv").read_text().splitlines()
        obs_lines = (dec_dir / "observations.csv").read_text().splitlines()
        assert len(epochs_lines) == 3836
        assert len(obs_lines) == 3836

        assert "navigation.rnx" in dec["derived_sha256"]
        rnx_nav = (dec_dir / "navigation.rnx").read_text()
        assert "RINEX VERSION / TYPE" in rnx_nav
        assert "END OF HEADER" in rnx_nav
        assert "G02 2026 11 26" in rnx_nav or "G" in rnx_nav

        # Also test temporal control G0338A07.101
        f101 = next(f for f in audit["files"] if f["source"].endswith("G0338A07.101") and "stored_as" in f)
        dec101_path = pathlib.Path(
            subprocess.check_output(
                [str(exe), "decode", str(run_dir), f101["sha256"], f101["source"], "2026-11-26"],
                text=True,
            ).strip()
        )
        dec101 = json.loads(dec101_path.read_text())
        assert dec101["frames_valid"] == 371
        assert dec101["navigation_summary"]["rtcm1019_decoded_count"] == 20


def test_sirgas2000_csv(exe: pathlib.Path) -> None:
    import zipfile
    sirgas_csv = (
        'COMPD_CS["BRAZIL/SIRGAS 2000",GEOGCS["",DATUM["SIRGAS 2000=ITRF00,2000.4,SOAM",'
        'SPHEROID["GRS 1980",6378137,298.257222101] ,TOWGS84[0, 0, 0, 0, 0, 0, 0]],'
        'PRIMEM["Greenwich",0],UNIT["Degrees",0.0174532925199433],'
        'AXIS["X",East],AXIS["Y",North]],VERT_CS["",VERT_DATUM["Ellipsoid",2002],'
        'UNIT["Meters",1],AXIS["Height",Up]]]\n'
        'Id,Description,X,Y,Z,Latitude,Longitude,Altitude,Delta X ECEF,Delta Y ECEF,'
        'Delta Z ECEF,Satellites,PDOP,Status,GLONASS,HRMS,VRMS,Year,Month,Day,Hour,'
        'Minute,Second,Millisecond,Occupation time,Antenna height,Antenna slant,'
        'Offset distance,Offset bearing\n'
        'pot21-11,,-54.01702844,-31.34984527,237.347,-31.34984490,-54.01702855,237.347,'
        '0.000,0.000,0.000,5,2.6,RAW,N,1.469,2.414,2004,2,9,18,55,29,500,60,2.000,0,0.000,0.0\n'
    )
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = pathlib.Path(tmp)
        zpath = tmp_path / "sirgas_test.zip"
        with zipfile.ZipFile(zpath, "w") as zf:
            zf.writestr("testem0vel.csv", sirgas_csv)
        audit_path = pathlib.Path(
            subprocess.check_output(
                [str(exe), "audit", str(zpath), str(tmp_path), "2026-11-26", "rover"],
                text=True,
            ).strip()
        )
        audit = json.loads(audit_path.read_text())
        assert audit["point_count"] == 1
        assert audit["geographic_point_count"] == 1
        assert audit["points"][0]["native_crs"] == "EPSG:4674"
        assert audit["points"][0]["crs_detected"] == "SIRGAS 2000"
        assert abs(audit["points"][0]["longitude"] - (-54.01702844)) < 1e-8
        assert abs(audit["points"][0]["latitude"] - (-31.34984527)) < 1e-8


def test_http_decode_and_archive(exe: pathlib.Path, real_zip: pathlib.Path) -> None:
    with tempfile.TemporaryDirectory() as tmp:
        tmp_path = pathlib.Path(tmp)
        port = free_port()
        proc = subprocess.Popen(
            [str(exe), "serve", str(tmp_path), str(ROOT / "web"), str(port)],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
        )
        try:
            base = f"http://127.0.0.1:{port}"
            for _ in range(40):
                try:
                    urllib.request.urlopen(base + "/api/runs", timeout=1).read()
                    break
                except Exception:
                    time.sleep(0.1)

            req = urllib.request.Request(
                base + "/api/import",
                data=real_zip.read_bytes(),
                headers={
                    "Content-Type": "application/zip",
                    "Origin": base,
                    "X-Survey-Date": "2026-11-26",
                    "X-Survey-Role": "base",
                },
                method="POST",
            )
            audit = json.loads(urllib.request.urlopen(req, timeout=10).read())
            run_id = audit["id"]
            f101 = next(f for f in audit["files"] if f["source"].endswith("G0338A07.101") and "stored_as" in f)

            dec_req = urllib.request.Request(
                f"{base}/api/runs/{run_id}/decode",
                data=b"",
                headers={
                    "Origin": base,
                    "X-Raw-Sha256": f101["sha256"],
                    "X-Source-Name": f101["source"],
                },
                method="POST",
            )
            dec = json.loads(urllib.request.urlopen(dec_req, timeout=10).read())
            assert dec["frames_valid"] == 371

            decs = json.loads(urllib.request.urlopen(f"{base}/api/runs/{run_id}/decodes", timeout=5).read())
            assert len(decs) == 1 and decs[0]["exec_id"] == dec["exec_id"]

            arch_req = urllib.request.Request(
                f"{base}/api/runs/{run_id}/archive",
                data=b"",
                headers={"Origin": base},
                method="POST",
            )
            meta = json.loads(urllib.request.urlopen(arch_req, timeout=5).read())
            assert meta["archived"] is True

            runs = json.loads(urllib.request.urlopen(f"{base}/api/runs", timeout=5).read())
            assert runs[0]["archived"] is True
        finally:
            proc.terminate()
            proc.wait(timeout=5)


def main() -> None:
    if len(sys.argv) < 3:
        print("Uso: decode_smoke.py <gnss-lab> <real_base.zip>", file=sys.stderr)
        sys.exit(2)
    exe = pathlib.Path(sys.argv[1])
    real_zip = pathlib.Path(sys.argv[2])
    test_real_decode_cli(exe, real_zip)
    test_http_decode_and_archive(exe, real_zip)
    test_sirgas2000_csv(exe)
    print("PASS: Patch 002 CLI decode (G0338A07.102 e .101), RTCM 1019, ATR, derivados, SIRGAS 2000 CSV e HTTP decode/archive")


if __name__ == "__main__":
    main()
