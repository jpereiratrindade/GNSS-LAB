'use strict';
const $ = id => document.getElementById(id);
const text = (id, v) => { $(id).textContent = v; };
const node = (tag, v) => {
  const e = document.createElement(tag);
  e.textContent = v ?? '—';
  return e;
};

function row(t, values) {
  const r = document.createElement('tr');
  values.forEach(v => {
    if (v instanceof HTMLElement) {
      const td = document.createElement('td');
      td.append(v);
      r.append(td);
    } else {
      r.append(node('td', v));
    }
  });
  $(t).append(r);
}

async function json(url, opts) {
  const r = await fetch(url, opts);
  const a = await r.json();
  if (!r.ok) throw Error(a.error || `HTTP ${r.status}`);
  return a;
}

let currentRunId = null;

function renderDecode(dec, ev) {
  $('decode-metrics').replaceChildren();
  const rolloverText = (dec.rollover_hypotheses || [])
    .map(h => `Sem. ${h.absolute_gps_week} (GPS-UTC=${h.gps_minus_utc_s}s)`)
    .join('; ') || 'Não resolvido';

  for (const [label, value] of [
    ['Quadros válidos', dec.frames_valid],
    ['MES (2/v1)', dec.obs_frames_mes],
    ['NAV (5/v1)', dec.nav_frames],
    ['ATR (4/v1)', dec.attr_frames],
    ['PRNs GPS (1019)', dec.navigation_summary?.distinct_gps_prns_in_ephemeris?.length ?? 0],
    ['Semana absoluta', rolloverText],
  ]) {
    const e = document.createElement('div');
    e.className = 'metric';
    e.append(node('span', label), node('strong', value));
    $('decode-metrics').append(e);
  }

  $('decode-exports').replaceChildren();
  const exportItems = [
    ['decode.json', 'Manifesto decode.json'],
    ['events.json', 'Eventos ATR (JSON)'],
    ['navigation.jsonl', 'Navegação (JSONL)'],
    ['epochs.csv', 'Épocas (CSV)'],
    ['observations.csv', 'Observações (CSV)'],
  ];
  if (dec.derived_sha256?.['navigation.rnx']) {
    exportItems.push(['navigation.rnx', 'RINEX 3.04 NAV (.rnx)']);
  }
  for (const [fn, label] of exportItems) {
    const a = node('a', label);
    a.href = `/api/runs/${currentRunId}/decoded/${dec.exec_id}/${fn}`;
    a.download = fn;
    a.className = 'pill';
    $('decode-exports').append(a);
  }

  $('decode-warnings').replaceChildren();
  const allWarns = [
    ...(ev?.occupation_warnings || []),
    ...(dec.limitations || []),
  ];
  for (const w of allWarns) {
    const d = document.createElement('div');
    d.className = 'notice';
    d.textContent = w;
    $('decode-warnings').append(d);
  }

  $('atr-rows').replaceChildren();
  for (const item of (ev?.events || [])) {
    let val = '—';
    if (item.kind === 'antenna') val = `${item.antenna_name} / ${item.radome || 'NONE'}`;
    else if (item.kind === 'receiver') val = `${item.receiver_model} · ${item.firmware} · SN ${item.serial}`;
    else if (item.kind === 'antenna_offset_preliminar') val = `${item.preliminary_offset_m} m (raw=${item.raw_offset_u16})`;
    else if (item.kind === 'occupation_label') val = `${item.label} (tag=${item.raw_tag_hex})`;
    row('atr-rows', [
      item.frame_index,
      item.byte_offset,
      `4/v${item.version}/sub${item.subtype}`,
      item.kind,
      val,
      item.status,
    ]);
  }

  text('decode-status', `Execução ${dec.exec_id} · ${dec.source_name} (${dec.source_sha256.slice(0, 12)}…) · ready_for_ppk=${dec.ready_for_ppk}`);
  text('mes-notice', dec.external_validation?.note || 'Observações MES 2/v1 aguardam especificação ATOM v1.x.');
}

async function loadDecode(runId, execId) {
  const [dec, ev] = await Promise.all([
    json(`/api/runs/${runId}/decoded/${execId}/decode.json`),
    json(`/api/runs/${runId}/decoded/${execId}/events.json`),
  ]);
  renderDecode(dec, ev);
}

async function refreshDecodes(runId, selectExecId) {
  const list = await json(`/api/runs/${runId}/decodes`);
  $('decodes').replaceChildren();
  if (!list.length) {
    $('decode-history').classList.add('hidden');
    $('decode-metrics').replaceChildren();
    $('decode-exports').replaceChildren();
    $('decode-warnings').replaceChildren();
    $('atr-rows').replaceChildren();
    text('decode-status', 'Nenhuma decodificação registrada para esta auditoria.');
    return;
  }
  $('decode-history').classList.remove('hidden');
  for (const d of list) {
    const o = node('option', `${d.exec_id} · ${d.source_name} · ${d.frames_valid} quadros`);
    o.value = d.exec_id;
    $('decodes').append(o);
  }
  const target = selectExecId || list[0].exec_id;
  $('decodes').value = target;
  await loadDecode(runId, target);
}

function show(a) {
  currentRunId = a.id;
  $('archive-run').classList.remove('hidden');

  $('inventory-badge').replaceChildren();
  if (a.inventory_status) {
    const p = node('span', `Estado do inventário: ${a.inventory_status}`);
    p.className = a.inventory_status === 'levantamento_utilizavel' ? 'pill' : 'pill warn';
    $('inventory-badge').append(p);
  }
  for (const w of (a.warnings || [])) {
    const n = node('div', w);
    n.className = 'notice';
    $('inventory-badge').append(n);
  }

  $('summary').replaceChildren();
  for (const [label, value] of [
    ['Arquivos', a.file_count],
    ['Conteúdos distintos', a.unique_count],
    ['Pontos geográficos', a.geographic_point_count],
    ['Candidatos brutos', a.candidate_raw_files.length],
  ]) {
    const e = document.createElement('div');
    e.className = 'metric';
    e.append(node('span', label), node('strong', value));
    $('summary').append(e);
  }

  $('files').replaceChildren();
  for (const f of a.files) {
    if (!f.atom && !f.duplicate_of) continue;
    const x = f.atom;
    let actionEl = node('span', '—');
    if (!f.duplicate_of && x && x.frames_valid > 0 && f.sha256) {
      const btn = node('button', 'Decodificar ATOM');
      btn.type = 'button';
      btn.className = 'small';
      btn.addEventListener('click', async () => {
        btn.disabled = true;
        text('decode-status', `Decodificando ${f.source}...`);
        try {
          const dec = await json(`/api/runs/${a.id}/decode`, {
            method: 'POST',
            headers: {
              'X-Raw-Sha256': f.sha256,
              'X-Source-Name': f.source,
            },
          });
          await refreshDecodes(a.id, dec.exec_id);
        } catch (err) {
          text('decode-status', err.message);
        } finally {
          btn.disabled = false;
        }
      });
      actionEl = btn;
    }
    row('files', [
      f.source,
      f.bytes,
      x?.frames_valid,
      x?.crc_or_length_failures,
      x ? Object.entries(x.gps_week_mod1024).map(([k, v]) => `${k}: ${v}`).join('; ') : '',
      f.duplicate_of ? 'Duplicata de ' + f.duplicate_of : f.date_evidence?.status,
      actionEl,
    ]);
  }

  text('candidate', `${a.role === 'base' ? 'Base' : 'Rover'} · ${a.target_date} · ${a.candidate_raw_files.length} candidato(s) convergente(s); não equivale a sessão validada.`);

  const crsSet = [...new Set((a.points || []).map(p => p.native_crs).filter(Boolean))];
  const crsLabel = crsSet.length ? crsSet.join(', ') : '—';
  const mesCount = a.total_obs_frames_mes ?? 0;
  text('points-summary', `${a.geographic_point_count} ponto(s) geográfico(s) · CRS nativo: ${crsLabel} · Observações MES: ${mesCount} · ready_for_ppk=${a.ready_for_ppk}`);

  $('pointrows').replaceChildren();
  for (const p of a.points) {
    const f = p.original_fields || {};
    const dt = f.Year ? `${f.Year}-${String(f.Month || '').padStart(2, '0')}-${String(f.Day || '').padStart(2, '0')} ${String(f.Hour || '').padStart(2, '0')}:${String(f.Minute || '').padStart(2, '0')}:${String(f.Second || '').padStart(2, '0')}${f['Occupation time'] ? ` (${f['Occupation time']}s)` : ''}` : '—';
    const satPdop = f.Satellites ? `${f.Satellites} / ${f.PDOP ?? '—'}` : '—';
    const rms = f.HRMS ? `${f.HRMS} / ${f.VRMS ?? '—'}` : '—';
    row('pointrows', [
      p.id,
      p.description,
      p.native_crs || '—',
      p.latitude,
      p.longitude,
      p.altitude_elipsoidal_m,
      p.status_original || '—',
      dt,
      f['Antenna height'] || '—',
      satPdop,
      rms,
      p.record_status,
    ]);
  }

  $('exports').replaceChildren();
  for (const [n, label] of [
    ['points.csv', 'CSV'],
    ['points.geojson', 'GeoJSON'],
    ['audit.json', 'Auditoria JSON'],
  ]) {
    const e = node('a', label);
    e.href = `/api/runs/${a.id}/${n}`;
    e.download = n;
    e.className = 'pill';
    $('exports').append(e);
  }

  $('limitations').replaceChildren();
  a.limitations.forEach(v => $('limitations').append(node('li', v)));
  refreshDecodes(a.id).catch(e => text('decode-status', e.message));
}

async function refresh(id) {
  const a = await json('/api/runs');
  $('runs').replaceChildren(node('option', 'Selecione uma auditoria'));
  $('runs').firstChild.value = '';
  for (const r of a) {
    const arch = r.archived ? ' [arquivada]' : '';
    const o = node('option', `${r.target_date} · ${r.role} · ${r.file_count} arquivos · ${r.id}${arch}`);
    o.value = r.id;
    $('runs').append(o);
  }
  const selected = id || a[0]?.id;
  if (selected) {
    $('runs').value = selected;
    show(await json(`/api/runs/${selected}/audit.json`));
  }
}

$('runs').addEventListener('change', async () => {
  try {
    if ($('runs').value) show(await json(`/api/runs/${$('runs').value}/audit.json`));
  } catch (e) {
    text('status', e.message);
  }
});

$('decodes').addEventListener('change', async () => {
  try {
    if (currentRunId && $('decodes').value) await loadDecode(currentRunId, $('decodes').value);
  } catch (e) {
    text('decode-status', e.message);
  }
});

$('archive-run').addEventListener('click', async () => {
  if (!currentRunId) return;
  if (!confirm(`Arquivar a auditoria ${currentRunId}? Os arquivos originais em raw/ e source.zip serão preservados.`)) return;
  try {
    await json(`/api/runs/${currentRunId}/archive`, { method: 'POST' });
    await refresh(currentRunId);
    text('status', `Auditoria ${currentRunId} marcada como arquivada.`);
  } catch (e) {
    text('status', e.message);
  }
});

$('form').addEventListener('submit', async e => {
  e.preventDefault();
  const f = $('zip').files[0];
  if (!f) return;
  $('submit').disabled = true;
  text('status', 'Auditando arquivo local...');
  try {
    const a = await json('/api/import', {
      method: 'POST',
      headers: {
        'Content-Type': 'application/zip',
        'X-Survey-Date': $('date').value,
        'X-Survey-Role': $('role').value,
      },
      body: f,
    });
    await refresh(a.id);
    text('status', 'Auditoria concluída. Originais preservados.');
  } catch (err) {
    text('status', err.message);
  } finally {
    $('submit').disabled = false;
  }
});

refresh().catch(e => text('status', e.message));
