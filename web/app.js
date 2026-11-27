'use strict';
const $ = id => document.getElementById(id);
const text = (id, v) => { $(id).textContent = v; };
const node = (tag, v) => {
  const e = document.createElement(tag);
  e.textContent = v ?? '—';
  return e;
};

function row(t, values, onClick, selected) {
  const r = document.createElement('tr');
  if (selected) r.className = 'selected-row';
  if (onClick) {
    r.style.cursor = 'pointer';
    r.addEventListener('click', onClick);
  }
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
let currentAudit = null;
let selectedPointKey = null;

// Spatial map state (uses visualization_longitude / visualization_latitude in EPSG:4326)
const mapState = {
  scale: 1,
  offsetX: 0,
  offsetY: 0,
  minLon: 0,
  maxLon: 1,
  minLat: 0,
  maxLat: 1,
  dragging: false,
  dragMoved: false,
  lastX: 0,
  lastY: 0,
  screenPts: [],
};

function pointKey(p) {
  return `${p.source}:${p.line}`;
}

function getFilteredPoints() {
  if (!currentAudit) return [];
  const csvSel = $('csv-filter').value;
  return (currentAudit.points || []).filter(p => csvSel === 'all' || p.source === csvSel);
}

function metricValue(p, mode) {
  const f = p.original_fields || {};
  if (mode === 'altitude') return typeof p.altitude_elipsoidal_m === 'number' ? p.altitude_elipsoidal_m : null;
  if (mode === 'hrms') return f.HRMS ? parseFloat(f.HRMS) : null;
  if (mode === 'vrms') return f.VRMS ? parseFloat(f.VRMS) : null;
  if (mode === 'pdop') return f.PDOP ? parseFloat(f.PDOP) : null;
  return null;
}

function rampColor(t) {
  // Blue (#1a7dc4) -> Teal (#087f8c) -> Amber (#e2a024) -> Red (#bc3626)
  const c = Math.max(0, Math.min(1, t));
  if (c < 0.5) {
    const u = c * 2;
    const r = Math.round(26 + (8 - 26) * u);
    const g = Math.round(125 + (175 - 125) * u);
    const b = Math.round(196 + (130 - 196) * u);
    return `rgb(${r},${g},${b})`;
  }
  const u = (c - 0.5) * 2;
  const r = Math.round(8 + (188 - 8) * u);
  const g = Math.round(175 + (54 - 175) * u);
  const b = Math.round(130 + (38 - 130) * u);
  return `rgb(${r},${g},${b})`;
}

function statusColor(status) {
  if (status === 'SDGPS') return '#14805e';
  if (status === 'RAW') return '#1a7dc4';
  if (status === 'FIXED' || status === 'FIX') return '#087f8c';
  return '#8596a2';
}

function fitMapBounds() {
  const pts = getFilteredPoints().filter(p => typeof (p.visualization_longitude ?? p.longitude) === 'number');
  if (!pts.length) return;
  let minLon = Infinity, maxLon = -Infinity, minLat = Infinity, maxLat = -Infinity;
  for (const p of pts) {
    const lon = p.visualization_longitude ?? p.longitude;
    const lat = p.visualization_latitude ?? p.latitude;
    if (lon < minLon) minLon = lon;
    if (lon > maxLon) maxLon = lon;
    if (lat < minLat) minLat = lat;
    if (lat > maxLat) maxLat = lat;
  }
  const dLon = Math.max(maxLon - minLon, 1e-6);
  const dLat = Math.max(maxLat - minLat, 1e-6);
  mapState.minLon = minLon - dLon * 0.12;
  mapState.maxLon = maxLon + dLon * 0.12;
  mapState.minLat = minLat - dLat * 0.12;
  mapState.maxLat = maxLat + dLat * 0.12;
  mapState.scale = 1;
  mapState.offsetX = 0;
  mapState.offsetY = 0;
}

function drawMap() {
  const canvas = $('map-canvas');
  const ctx = canvas.getContext('2d');
  const w = canvas.width;
  const h = canvas.height;
  ctx.clearRect(0, 0, w, h);

  // Subtle grid
  ctx.strokeStyle = '#e5edf4';
  ctx.lineWidth = 1;
  for (let x = 0; x < w; x += 60) {
    ctx.beginPath(); ctx.moveTo(x, 0); ctx.lineTo(x, h); ctx.stroke();
  }
  for (let y = 0; y < h; y += 60) {
    ctx.beginPath(); ctx.moveTo(0, y); ctx.lineTo(w, y); ctx.stroke();
  }

  const pts = getFilteredPoints().filter(p => typeof (p.visualization_longitude ?? p.longitude) === 'number');
  mapState.screenPts = [];
  const legend = $('map-legend');
  legend.replaceChildren();

  if (!pts.length) {
    ctx.fillStyle = '#64788a';
    ctx.font = '13px system-ui, sans-serif';
    ctx.fillText('Sem pontos geográficos para exibir.', 20, 32);
    return;
  }

  const mode = $('color-by').value;
  let minVal = Infinity, maxVal = -Infinity;
  if (mode !== 'status') {
    for (const p of pts) {
      const v = metricValue(p, mode);
      if (v !== null && Number.isFinite(v)) {
        if (v < minVal) minVal = v;
        if (v > maxVal) maxVal = v;
      }
    }
    if (Number.isFinite(minVal)) {
      const span = document.createElement('span');
      span.textContent = `${mode.toUpperCase()}: mín ${minVal.toFixed(3)} → máx ${maxVal.toFixed(3)}`;
      const s1 = document.createElement('span');
      s1.innerHTML = `<i class="legend-swatch" style="background:${rampColor(0)}"></i>mín`;
      const s2 = document.createElement('span');
      s2.innerHTML = `<i class="legend-swatch" style="background:${rampColor(0.5)}"></i>médio`;
      const s3 = document.createElement('span');
      s3.innerHTML = `<i class="legend-swatch" style="background:${rampColor(1)}"></i>máx`;
      legend.append(span, s1, s2, s3);
    }
  } else {
    const statuses = [...new Set(pts.map(p => p.status_original || '—'))];
    for (const st of statuses) {
      const sp = document.createElement('span');
      const sw = document.createElement('i');
      sw.className = 'legend-swatch';
      sw.style.background = statusColor(st);
      sp.append(sw, document.createTextNode(st));
      legend.append(sp);
    }
  }

  const spanLon = Math.max(mapState.maxLon - mapState.minLon, 1e-9);
  const spanLat = Math.max(mapState.maxLat - mapState.minLat, 1e-9);
  const cosLat = Math.cos(((mapState.minLat + mapState.maxLat) / 2) * Math.PI / 180);
  const dataAspect = (spanLon * cosLat) / spanLat;
  const viewAspect = w / h;

  let drawW = w - 40;
  let drawH = h - 40;
  if (dataAspect > viewAspect) {
    drawH = drawW / dataAspect;
  } else {
    drawW = drawH * dataAspect;
  }
  const baseLeft = (w - drawW) / 2;
  const baseTop = (h - drawH) / 2;

  for (const p of pts) {
    const lon = p.visualization_longitude ?? p.longitude;
    const lat = p.visualization_latitude ?? p.latitude;
    const nx = (lon - mapState.minLon) / spanLon;
    const ny = 1 - (lat - mapState.minLat) / spanLat;
    const sx = (baseLeft + nx * drawW) * mapState.scale + mapState.offsetX;
    const sy = (baseTop + ny * drawH) * mapState.scale + mapState.offsetY;
    const isSel = pointKey(p) === selectedPointKey;

    let color = '#64788a';
    if (mode === 'status') {
      color = statusColor(p.status_original);
    } else {
      const v = metricValue(p, mode);
      if (v !== null && Number.isFinite(minVal) && maxVal > minVal) {
        color = rampColor((v - minVal) / (maxVal - minVal));
      } else if (v !== null) {
        color = rampColor(0.5);
      }
    }

    ctx.beginPath();
    ctx.arc(sx, sy, isSel ? 7.5 : 4.5, 0, Math.PI * 2);
    ctx.fillStyle = color;
    ctx.fill();
    ctx.lineWidth = isSel ? 2.5 : 1;
    ctx.strokeStyle = isSel ? '#071e38' : '#ffffff';
    ctx.stroke();

    if (isSel || pts.length <= 20) {
      ctx.fillStyle = '#0c2844';
      ctx.font = isSel ? 'bold 11px system-ui, sans-serif' : '10px system-ui, sans-serif';
      ctx.fillText(p.id || '', sx + 8, sy + 3);
    }

    mapState.screenPts.push({ p, sx, sy });
  }
}

function renderPointDetail(p) {
  const box = $('point-detail');
  box.replaceChildren();
  const title = node('strong', `Ponto ${p.id || '—'} (${p.quality || 'nao_pos_processado'})`);
  const dl = document.createElement('dl');
  const f = p.original_fields || {};

  const addItem = (k, v) => {
    const dt = node('dt', k);
    const dd = node('dd', v);
    dl.append(dt, dd);
  };

  addItem('Origem', `${p.source} : linha ${p.line}`);
  addItem('Estado científico', 'Recuperado em campo (não corrigido nem validado)');
  addItem('Coordenadas nativas', `${p.native_crs || '—'} · Lat ${p.latitude}, Lon ${p.longitude}, h=${p.altitude_elipsoidal_m} m`);
  addItem('Visualização / GeoJSON', `${p.visualization_crs || '—'} · ${p.visualization_transform || '—'}`);
  if (p.visualization_latitude !== undefined) {
    addItem('Coords. EPSG:4326 (PROJ)', `Lat ${p.visualization_latitude}, Lon ${p.visualization_longitude}, h=${p.visualization_altitude_m} m`);
  }
  const timeStr = f.Hour ? ` ${String(f.Hour).padStart(2, '0')}:${String(f.Minute || '').padStart(2, '0')}:${String(f.Second || '').padStart(2, '0')}.${String(f.Millisecond || '0').padStart(3, '0')}` : '';
  addItem('Data original (receptor)', `${p.date_original || '—'}${timeStr}`);
  addItem('Hipótese rollover (+1024 sem.)', p.date_plus_1024_weeks || '—');
  addItem('Status / Ocupação / Antena', `${p.status_original || '—'} · ${f['Occupation time'] || '—'} s · h_ant=${f['Antenna height'] || '—'} m`);
  addItem('Qualidade de campo', `Sat=${f.Satellites || '—'} · PDOP=${f.PDOP || '—'} · HRMS=${f.HRMS || '—'} · VRMS=${f.VRMS || '—'}`);

  box.append(title, dl);
}

function selectPoint(p) {
  selectedPointKey = pointKey(p);
  renderPointDetail(p);
  drawMap();
  renderPointsTable();
}

function renderPointsTable() {
  const pts = getFilteredPoints();
  $('pointrows').replaceChildren();
  for (const p of pts) {
    const f = p.original_fields || {};
    const dtOrig = p.date_original
      ? `${p.date_original}${f.Hour ? ` ${String(f.Hour).padStart(2, '0')}:${String(f.Minute || '').padStart(2, '0')}:${String(f.Second || '').padStart(2, '0')}` : ''}`
      : '—';
    const dtFull = p.date_plus_1024_weeks ? `${dtOrig} → hip. ${p.date_plus_1024_weeks}` : dtOrig;
    const occAnt = `${f['Occupation time'] ? f['Occupation time'] + 's' : '—'} / ${f['Antenna height'] ? f['Antenna height'] + 'm' : '—'}`;
    const satPdop = f.Satellites ? `${f.Satellites} / ${f.PDOP ?? '—'}` : '—';
    const rms = f.HRMS ? `${f.HRMS} / ${f.VRMS ?? '—'}` : '—';
    row(
      'pointrows',
      [
        p.id,
        `${p.source}:${p.line}`,
        p.native_crs || '—',
        p.latitude,
        p.longitude,
        p.altitude_elipsoidal_m,
        p.status_original || '—',
        dtFull,
        occAnt,
        satPdop,
        rms,
        p.record_status,
      ],
      () => selectPoint(p),
      pointKey(p) === selectedPointKey
    );
  }
}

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
  currentAudit = a;
  selectedPointKey = null;
  $('archive-run').classList.remove('hidden');

  const projLabel = a.project_name || (a.role === 'base' ? 'Base' : 'Rover');
  text('survey-title', `${projLabel} · ${a.role === 'base' ? 'Base' : 'Rover'} · ${a.target_date}`);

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
    ['Projeto', projLabel],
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
    const x = f.atom;
    const roleLabel = f.duplicate_of
      ? 'Duplicata'
      : (f.file_role === 'points_csv' || f.point_count !== undefined)
        ? 'CSV de pontos'
        : (f.file_role === 'gnss_raw' || x)
          ? 'Bruto GNSS (ATOM)'
          : 'Auxiliar';

    const countOrFrames = x
      ? `${x.frames_valid} quadros`
      : (f.point_count !== undefined ? `${f.point_count} ponto(s)` : '—');

    const diag = f.duplicate_of
      ? `Duplicata de ${f.duplicate_of}`
      : (f.date_evidence?.status || (f.csv_issues?.length ? `${f.csv_issues.length} aviso(s) CSV` : 'preservado'));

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
      roleLabel,
      f.bytes,
      countOrFrames,
      x?.crc_or_length_failures ?? '—',
      x ? Object.entries(x.gps_week_mod1024).map(([k, v]) => `${k}: ${v}`).join('; ') : '—',
      diag,
      actionEl,
    ]);
  }

  text('candidate', `${projLabel} · ${a.role === 'base' ? 'Base' : 'Rover'} · ${a.target_date} · ${a.candidate_raw_files.length} candidato(s) convergente(s); não equivale a sessão validada.`);

  // Populate CSV file filter
  const csvSources = [...new Set((a.points || []).map(p => p.source))];
  $('csv-filter').replaceChildren(node('option', `Todos os CSVs (${csvSources.length})`));
  $('csv-filter').firstChild.value = 'all';
  for (const s of csvSources) {
    const cnt = (a.points || []).filter(p => p.source === s).length;
    const o = node('option', `${s} (${cnt} pts)`);
    o.value = s;
    $('csv-filter').append(o);
  }

  const crsSet = [...new Set((a.points || []).map(p => p.native_crs).filter(Boolean))];
  const crsLabel = crsSet.length ? crsSet.join(', ') : '—';
  const mesCount = a.total_obs_frames_mes ?? 0;
  text('points-summary', `${a.geographic_point_count} ponto(s) recuperado(s) · CRS nativo: ${crsLabel} · Observações MES: ${mesCount} · ready_for_ppk=${a.ready_for_ppk} (recuperados ≠ corrigidos/validados)`);

  fitMapBounds();
  drawMap();
  renderPointsTable();

  $('exports').replaceChildren();
  for (const [n, label] of [
    ['points.csv', 'CSV (nativo)'],
    ['points.geojson', 'GeoJSON (EPSG:4326 via PROJ)'],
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

$('csv-filter').addEventListener('change', () => {
  selectedPointKey = null;
  fitMapBounds();
  drawMap();
  renderPointsTable();
});

$('color-by').addEventListener('change', () => drawMap());

$('zoom-in').addEventListener('click', () => {
  const c = $('map-canvas');
  const cx = c.width / 2, cy = c.height / 2;
  const f = 1.35;
  mapState.offsetX = cx - (cx - mapState.offsetX) * f;
  mapState.offsetY = cy - (cy - mapState.offsetY) * f;
  mapState.scale *= f;
  drawMap();
});

$('zoom-out').addEventListener('click', () => {
  const c = $('map-canvas');
  const cx = c.width / 2, cy = c.height / 2;
  const f = 1 / 1.35;
  mapState.offsetX = cx - (cx - mapState.offsetX) * f;
  mapState.offsetY = cy - (cy - mapState.offsetY) * f;
  mapState.scale *= f;
  drawMap();
});

$('zoom-fit').addEventListener('click', () => {
  fitMapBounds();
  drawMap();
});

const mapCanvas = $('map-canvas');
mapCanvas.addEventListener('wheel', e => {
  e.preventDefault();
  const rect = mapCanvas.getBoundingClientRect();
  const mx = (e.clientX - rect.left) * (mapCanvas.width / rect.width);
  const my = (e.clientY - rect.top) * (mapCanvas.height / rect.height);
  const f = e.deltaY < 0 ? 1.2 : 1 / 1.2;
  mapState.offsetX = mx - (mx - mapState.offsetX) * f;
  mapState.offsetY = my - (my - mapState.offsetY) * f;
  mapState.scale *= f;
  drawMap();
});

mapCanvas.addEventListener('mousedown', e => {
  mapState.dragging = true;
  mapState.dragMoved = false;
  mapState.lastX = e.clientX;
  mapState.lastY = e.clientY;
});

window.addEventListener('mousemove', e => {
  if (!mapState.dragging) return;
  const rect = mapCanvas.getBoundingClientRect();
  const dx = (e.clientX - mapState.lastX) * (mapCanvas.width / rect.width);
  const dy = (e.clientY - mapState.lastY) * (mapCanvas.height / rect.height);
  if (Math.abs(dx) > 2 || Math.abs(dy) > 2) mapState.dragMoved = true;
  mapState.offsetX += dx;
  mapState.offsetY += dy;
  mapState.lastX = e.clientX;
  mapState.lastY = e.clientY;
  drawMap();
});

window.addEventListener('mouseup', () => { mapState.dragging = false; });

mapCanvas.addEventListener('click', e => {
  if (mapState.dragMoved) return;
  const rect = mapCanvas.getBoundingClientRect();
  const mx = (e.clientX - rect.left) * (mapCanvas.width / rect.width);
  const my = (e.clientY - rect.top) * (mapCanvas.height / rect.height);
  let best = null, bestD2 = 16 * 16;
  for (const item of mapState.screenPts) {
    const d2 = (item.sx - mx) ** 2 + (item.sy - my) ** 2;
    if (d2 < bestD2) {
      bestD2 = d2;
      best = item.p;
    }
  }
  if (best) selectPoint(best);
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
