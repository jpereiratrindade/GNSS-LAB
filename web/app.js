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

function setIdentityUI(session) {
  const dot = $('conn-dot');
  const connLabel = $('conn-label');
  const userBadge = $('os-user-badge');
  const userText = $('os-user-text');
  const overlay = $('session-unlock-overlay');
  if (session && session.authenticated && session.os_identity && session.os_identity.username) {
    if (dot) dot.classList.remove('offline');
    if (connLabel) connLabel.textContent = 'Conectado';
    if (userText) userText.textContent = `Logado · ${session.os_identity.username}`;
    if (userBadge) userBadge.classList.remove('hidden');
    if (overlay) overlay.classList.add('hidden');
  } else {
    if (dot) dot.classList.add('offline');
    if (connLabel) connLabel.textContent = 'Sessão bloqueada';
    if (userText) userText.textContent = '';
    if (userBadge) userBadge.classList.add('hidden');
    if (overlay) overlay.classList.remove('hidden');
  }
}

async function loadSession() {
  try {
    const s = await fetch('/api/session');
    if (s.status === 401) {
      setIdentityUI(null);
      return null;
    }
    if (!s.ok) return null;
    const data = await s.json();
    setIdentityUI(data);
    return data;
  } catch (_) {
    return null;
  }
}

async function json(url, opts) {
  const r = await fetch(url, opts);
  const a = await r.json();
  if (r.status === 401) {
    setIdentityUI(null);
    throw Error(a.error || 'Sessão local não autenticada');
  }
  if (!r.ok) throw Error(a.error || `HTTP ${r.status}`);
  return a;
}

let currentRunId = null;
let currentAudit = null;
let currentView = 'levantamentos';
const selectedKeys = new Set();

const VIEW_LABELS = {
  levantamentos: 'Levantamentos & Importação',
  mapa: 'Mapa & Pontos',
  inventario: 'Arquivos & ATOM',
  qualidade: 'Qualidade & Pipeline',
  sobre: 'Sobre o GNSS-LAB',
};

function switchView(viewId) {
  currentView = viewId;
  document.querySelectorAll('.view').forEach(el => {
    el.classList.toggle('hidden', el.id !== `view-${viewId}`);
  });
  document.querySelectorAll('#navigation button[data-view]').forEach(btn => {
    btn.classList.toggle('active', btn.dataset.view === viewId);
  });
  const projLabel = currentAudit
    ? (currentAudit.project_name || (currentAudit.role === 'base' ? 'Base' : 'Rover'))
    : '';
  text('survey-title', projLabel ? `${projLabel} · ${VIEW_LABELS[viewId] || viewId}` : (VIEW_LABELS[viewId] || viewId));
  if (viewId === 'mapa' && currentAudit) {
    drawMap();
  }
}

document.querySelectorAll('#navigation button[data-view]').forEach(btn => {
  btn.addEventListener('click', () => switchView(btn.dataset.view));
});

const mapState = {
  mode: 'pan', // 'pan' | 'rect' | 'poly'
  scale: 1,
  offsetX: 0,
  offsetY: 0,
  minX: 0,
  maxX: 1,
  minY: 0,
  maxY: 1,
  useProjected: false,
  projCrs: '',
  drawW: 900,
  drawH: 460,
  baseLeft: 30,
  baseTop: 20,
  dragging: false,
  dragMoved: false,
  startX: 0,
  startY: 0,
  lastX: 0,
  lastY: 0,
  rectNow: null,
  polyPts: [],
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

function ptXY(p) {
  if (mapState.useProjected && typeof p.projected_easting_m === 'number') {
    return [p.projected_easting_m, p.projected_northing_m];
  }
  return [p.visualization_longitude ?? p.longitude, p.visualization_latitude ?? p.latitude];
}

function worldToScreen(wx, wy) {
  const spanX = Math.max(mapState.maxX - mapState.minX, 1e-9);
  const spanY = Math.max(mapState.maxY - mapState.minY, 1e-9);
  const nx = (wx - mapState.minX) / spanX;
  const ny = 1 - (wy - mapState.minY) / spanY;
  return [
    (mapState.baseLeft + nx * mapState.drawW) * mapState.scale + mapState.offsetX,
    (mapState.baseTop + ny * mapState.drawH) * mapState.scale + mapState.offsetY,
  ];
}

function screenToWorld(sx, sy) {
  const spanX = Math.max(mapState.maxX - mapState.minX, 1e-9);
  const spanY = Math.max(mapState.maxY - mapState.minY, 1e-9);
  const bx = (sx - mapState.offsetX) / mapState.scale;
  const by = (sy - mapState.offsetY) / mapState.scale;
  const nx = (bx - mapState.baseLeft) / mapState.drawW;
  const ny = (by - mapState.baseTop) / mapState.drawH;
  return [
    mapState.minX + nx * spanX,
    mapState.minY + (1 - ny) * spanY,
  ];
}

function metricValue(p, idx, mode) {
  const f = p.original_fields || {};
  if (mode === 'altitude') return typeof p.altitude_elipsoidal_m === 'number' ? p.altitude_elipsoidal_m : null;
  if (mode === 'hrms') return f.HRMS !== undefined && f.HRMS !== '' ? parseFloat(f.HRMS) : null;
  if (mode === 'vrms') return f.VRMS !== undefined && f.VRMS !== '' ? parseFloat(f.VRMS) : null;
  if (mode === 'pdop') return f.PDOP !== undefined && f.PDOP !== '' ? parseFloat(f.PDOP) : null;
  if (mode === 'satellites') return f.Satellites !== undefined && f.Satellites !== '' ? parseFloat(f.Satellites) : null;
  if (mode === 'occupation') return f['Occupation time'] !== undefined && f['Occupation time'] !== '' ? parseFloat(f['Occupation time']) : null;
  if (mode === 'sequence') return idx + 1;
  return null;
}

function metricUnit(mode) {
  if (mode === 'altitude' || mode === 'hrms' || mode === 'vrms') return 'm';
  if (mode === 'occupation') return 's';
  return '';
}

function rampColor(t) {
  const c = Math.max(0, Math.min(1, t));
  if (c < 0.5) {
    const u = c * 2;
    return `rgb(${Math.round(26 + (8 - 26) * u)},${Math.round(125 + (175 - 125) * u)},${Math.round(196 + (130 - 196) * u)})`;
  }
  const u = (c - 0.5) * 2;
  return `rgb(${Math.round(8 + (188 - 8) * u)},${Math.round(175 + (54 - 175) * u)},${Math.round(130 + (38 - 130) * u)})`;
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
  mapState.useProjected = pts.every(p => typeof p.projected_easting_m === 'number' && typeof p.projected_northing_m === 'number');
  mapState.projCrs = mapState.useProjected ? (pts[0].projected_crs || 'UTM') : 'EPSG:4326';

  let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity;
  for (const p of pts) {
    const [x, y] = ptXY(p);
    if (x < minX) minX = x;
    if (x > maxX) maxX = x;
    if (y < minY) minY = y;
    if (y > maxY) maxY = y;
  }
  const dx = Math.max(maxX - minX, mapState.useProjected ? 5.0 : 1e-5);
  const dy = Math.max(maxY - minY, mapState.useProjected ? 5.0 : 1e-5);
  mapState.minX = minX - dx * 0.12;
  mapState.maxX = maxX + dx * 0.12;
  mapState.minY = minY - dy * 0.12;
  mapState.maxY = maxY + dy * 0.12;
  mapState.scale = 1;
  mapState.offsetX = 0;
  mapState.offsetY = 0;
}

function drawNorthArrow(ctx, x, y) {
  ctx.save();
  ctx.translate(x, y);
  ctx.fillStyle = '#ffffffdd';
  ctx.strokeStyle = '#cadce7';
  ctx.lineWidth = 1;
  ctx.beginPath(); ctx.arc(0, 0, 18, 0, Math.PI * 2); ctx.fill(); ctx.stroke();
  ctx.fillStyle = '#071e38';
  ctx.beginPath(); ctx.moveTo(0, -12); ctx.lineTo(-5, 4); ctx.lineTo(0, 1); ctx.lineTo(5, 4); ctx.closePath(); ctx.fill();
  ctx.font = 'bold 10px system-ui, sans-serif';
  ctx.textAlign = 'center';
  ctx.fillText('N', 0, 14);
  ctx.restore();
}

function drawScaleBar(ctx, canvasH) {
  if (!mapState.useProjected) return;
  const spanX = Math.max(mapState.maxX - mapState.minX, 1e-9);
  const metersPerPx = spanX / (mapState.drawW * mapState.scale);
  const targetPx = 110;
  const rawMeters = metersPerPx * targetPx;
  const steps = [1, 2, 5, 10, 20, 25, 50, 100, 200, 500, 1000, 2000, 5000];
  let barMeters = steps[0];
  for (const s of steps) {
    if (s <= rawMeters * 1.4) barMeters = s;
  }
  const barPx = barMeters / metersPerPx;
  const x0 = 18;
  const y0 = canvasH - 18;
  ctx.save();
  ctx.fillStyle = '#ffffffdd';
  ctx.fillRect(x0 - 6, y0 - 22, barPx + 12, 28);
  ctx.strokeStyle = '#071e38';
  ctx.lineWidth = 2;
  ctx.beginPath();
  ctx.moveTo(x0, y0 - 4);
  ctx.lineTo(x0, y0);
  ctx.lineTo(x0 + barPx, y0);
  ctx.lineTo(x0 + barPx, y0 - 4);
  ctx.stroke();
  ctx.fillStyle = '#071e38';
  ctx.font = 'bold 11px system-ui, sans-serif';
  ctx.fillText(`${barMeters >= 1000 ? (barMeters / 1000) + ' km' : barMeters + ' m'} (${mapState.projCrs})`, x0, y0 - 8);
  ctx.restore();
}

function drawMap() {
  const canvas = $('map-canvas');
  const ctx = canvas.getContext('2d');
  const w = canvas.width;
  const h = canvas.height;
  ctx.clearRect(0, 0, w, h);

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

  const spanX = Math.max(mapState.maxX - mapState.minX, 1e-9);
  const spanY = Math.max(mapState.maxY - mapState.minY, 1e-9);
  const cosLat = mapState.useProjected ? 1.0 : Math.cos(((mapState.minY + mapState.maxY) / 2) * Math.PI / 180);
  const dataAspect = (spanX * cosLat) / spanY;
  const viewAspect = w / h;

  let drawW = w - 60;
  let drawH = h - 50;
  if (dataAspect > viewAspect) {
    drawH = drawW / dataAspect;
  } else {
    drawW = drawH * dataAspect;
  }
  mapState.drawW = drawW;
  mapState.drawH = drawH;
  mapState.baseLeft = (w - drawW) / 2;
  mapState.baseTop = (h - drawH) / 2;

  const mode = $('color-by').value;
  const unit = metricUnit(mode);
  let minVal = Infinity, maxVal = -Infinity, hasMissing = false;
  if (mode !== 'status') {
    pts.forEach((p, idx) => {
      const v = metricValue(p, idx, mode);
      if (v !== null && Number.isFinite(v)) {
        if (v < minVal) minVal = v;
        if (v > maxVal) maxVal = v;
      } else {
        hasMissing = true;
      }
    });
    if (Number.isFinite(minVal)) {
      const uStr = unit ? ` (${unit})` : '';
      const span = node('span', `${mode.toUpperCase()}${uStr}: ${minVal.toFixed(3)} → ${maxVal.toFixed(3)}`);
      const s1 = document.createElement('span');
      s1.innerHTML = `<i class="legend-swatch" style="background:${rampColor(0)}"></i>mín`;
      const s2 = document.createElement('span');
      s2.innerHTML = `<i class="legend-swatch" style="background:${rampColor(0.5)}"></i>médio`;
      const s3 = document.createElement('span');
      s3.innerHTML = `<i class="legend-swatch" style="background:${rampColor(1)}"></i>máx`;
      legend.append(span, s1, s2, s3);
      if (hasMissing) {
        const sm = document.createElement('span');
        sm.innerHTML = `<i class="legend-swatch" style="background:#9aa8b4"></i>ausente`;
        legend.append(sm);
      }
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

  const showLabels = $('show-labels').checked;
  const markerR = parseFloat($('marker-size').value || '4.5');

  pts.forEach((p, idx) => {
    const [wx, wy] = ptXY(p);
    const [sx, sy] = worldToScreen(wx, wy);
    const isSel = selectedKeys.has(pointKey(p));

    let color = '#9aa8b4';
    if (mode === 'status') {
      color = statusColor(p.status_original);
    } else {
      const v = metricValue(p, idx, mode);
      if (v !== null && Number.isFinite(minVal) && maxVal > minVal) {
        color = rampColor((v - minVal) / (maxVal - minVal));
      } else if (v !== null && Number.isFinite(v)) {
        color = rampColor(0.5);
      }
    }

    ctx.beginPath();
    ctx.arc(sx, sy, isSel ? markerR + 3 : markerR, 0, Math.PI * 2);
    ctx.fillStyle = color;
    ctx.fill();
    ctx.lineWidth = isSel ? 2.5 : 1;
    ctx.strokeStyle = isSel ? '#071e38' : '#ffffff';
    ctx.stroke();

    if (showLabels || isSel || pts.length <= 15) {
      ctx.fillStyle = '#0c2844';
      ctx.font = isSel ? 'bold 11px system-ui, sans-serif' : '10px system-ui, sans-serif';
      ctx.fillText(p.id || '', sx + markerR + 4, sy + 3);
    }

    mapState.screenPts.push({ p, sx, sy });
  });

  // Active rectangle selection overlay
  if (mapState.rectNow) {
    const { x0, y0, x1, y1 } = mapState.rectNow;
    ctx.save();
    ctx.fillStyle = '#1a7dc422';
    ctx.strokeStyle = '#1a7dc4';
    ctx.lineWidth = 1.5;
    ctx.setLineDash([5, 3]);
    ctx.fillRect(x0, y0, x1 - x0, y1 - y0);
    ctx.strokeRect(x0, y0, x1 - x0, y1 - y0);
    ctx.restore();
  }

  // Active polygon selection overlay
  if (mapState.polyPts.length > 0) {
    ctx.save();
    ctx.strokeStyle = '#087f8c';
    ctx.fillStyle = '#087f8c22';
    ctx.lineWidth = 2;
    ctx.beginPath();
    mapState.polyPts.forEach(([px, py], i) => {
      if (i === 0) ctx.moveTo(px, py);
      else ctx.lineTo(px, py);
    });
    ctx.stroke();
    if (mapState.polyPts.length >= 3) ctx.fill();
    for (const [px, py] of mapState.polyPts) {
      ctx.beginPath(); ctx.arc(px, py, 3.5, 0, Math.PI * 2); ctx.fillStyle = '#087f8c'; ctx.fill();
    }
    ctx.restore();
  }

  drawNorthArrow(ctx, w - 30, 30);
  drawScaleBar(ctx, h);
}

function renderSelectionDetail() {
  const box = $('point-detail');
  box.replaceChildren();
  const selPts = getFilteredPoints().filter(p => selectedKeys.has(pointKey(p)));
  text('map-sel-count', `Selecionados: ${selPts.length}`);

  if (!selPts.length) {
    box.append(node('strong', 'Ponto selecionado'));
    const p = node('p', 'Clique em um ponto (Shift+clique para múltiplos) ou use Retângulo / Polígono.');
    p.style.margin = '6px 0 0';
    p.style.fontSize = '.8rem';
    box.append(p);
    return;
  }

  if (selPts.length > 1) {
    const hs = selPts.map(p => p.altitude_elipsoidal_m).filter(v => typeof v === 'number');
    const minH = hs.length ? Math.min(...hs).toFixed(3) : '—';
    const maxH = hs.length ? Math.max(...hs).toFixed(3) : '—';
    box.append(node('strong', `${selPts.length} pontos selecionados`));
    const dl = document.createElement('dl');
    const add = (k, v) => { dl.append(node('dt', k), node('dd', v)); };
    add('IDs', selPts.slice(0, 12).map(p => p.id).join(', ') + (selPts.length > 12 ? ` (+${selPts.length - 12})` : ''));
    add('Altitude h (m)', `mín ${minH} m · máx ${maxH} m`);
    add('CRS projetado', mapState.projCrs || '—');
    add('Estado científico', 'Recuperados em campo (não corrigidos nem validados)');
    box.append(dl);
    return;
  }

  const p = selPts[0];
  const f = p.original_fields || {};
  box.append(node('strong', `Ponto ${p.id || '—'} (${p.quality || 'nao_pos_processado'})`));
  const dl = document.createElement('dl');
  const addItem = (k, v) => { dl.append(node('dt', k), node('dd', v)); };

  addItem('Origem', `${p.source} : linha ${p.line}`);
  addItem('Estado científico', 'Recuperado em campo (não corrigido nem validado)');
  addItem('Coordenadas nativas', `${p.native_crs || '—'} · Lat ${p.latitude}, Lon ${p.longitude}, h=${p.altitude_elipsoidal_m} m`);
  if (typeof p.projected_easting_m === 'number') {
    addItem('Coordenadas projetadas', `${p.projected_crs} · E ${p.projected_easting_m.toFixed(3)} m, N ${p.projected_northing_m.toFixed(3)} m`);
  }
  addItem('Visualização / GeoJSON', `${p.visualization_crs || '—'} · ${p.visualization_transform || '—'}`);
  const timeStr = f.Hour ? ` ${String(f.Hour).padStart(2, '0')}:${String(f.Minute || '').padStart(2, '0')}:${String(f.Second || '').padStart(2, '0')}.${String(f.Millisecond || '0').padStart(3, '0')}` : '';
  addItem('Data original (receptor)', `${p.date_original || '—'}${timeStr}`);
  addItem('Hipótese rollover (+1024 sem.)', p.date_plus_1024_weeks || '—');
  addItem('Status / Ocupação / Antena', `${p.status_original || '—'} · ${f['Occupation time'] || '—'} s · h_ant=${f['Antenna height'] || '—'} m`);
  addItem('Qualidade de campo', `Sat=${f.Satellites || '—'} · PDOP=${f.PDOP || '—'} · HRMS=${f.HRMS || '—'} · VRMS=${f.VRMS || '—'}`);
  box.append(dl);
}

function updateSelectionUI(scrollIntoView) {
  renderSelectionDetail();
  drawMap();
  renderPointsTable(scrollIntoView);
}

function renderPointsTable(scrollIntoView) {
  const pts = getFilteredPoints();
  $('pointrows').replaceChildren();
  let firstSelectedRow = null;
  for (const p of pts) {
    const f = p.original_fields || {};
    const dtOrig = p.date_original
      ? `${p.date_original}${f.Hour ? ` ${String(f.Hour).padStart(2, '0')}:${String(f.Minute || '').padStart(2, '0')}:${String(f.Second || '').padStart(2, '0')}` : ''}`
      : '—';
    const dtFull = p.date_plus_1024_weeks ? `${dtOrig} → hip. ${p.date_plus_1024_weeks}` : dtOrig;
    const occAnt = `${f['Occupation time'] ? f['Occupation time'] + 's' : '—'} / ${f['Antenna height'] ? f['Antenna height'] + 'm' : '—'}`;
    const satPdop = f.Satellites ? `${f.Satellites} / ${f.PDOP ?? '—'}` : '—';
    const rms = f.HRMS ? `${f.HRMS} / ${f.VRMS ?? '—'}` : '—';
    const isSel = selectedKeys.has(pointKey(p));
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
      e => {
        if (!e.shiftKey) selectedKeys.clear();
        const k = pointKey(p);
        if (e.shiftKey && selectedKeys.has(k)) selectedKeys.delete(k);
        else selectedKeys.add(k);
        updateSelectionUI(false);
      },
      isSel
    );
    if (isSel && !firstSelectedRow) {
      firstSelectedRow = $('pointrows').lastElementChild;
    }
  }
  if (scrollIntoView && firstSelectedRow) {
    firstSelectedRow.scrollIntoView({ block: 'nearest' });
  }
}

function downloadText(filename, content, mime) {
  const blob = new Blob([content], { type: mime });
  const url = URL.createObjectURL(blob);
  const a = document.createElement('a');
  a.href = url;
  a.download = filename;
  a.click();
  URL.revokeObjectURL(url);
}

function exportPointsSubset(kind) {
  const all = getFilteredPoints();
  const sel = all.filter(p => selectedKeys.has(pointKey(p)));
  const pts = sel.length > 0 ? sel : all;
  if (!pts.length) return;
  const tag = sel.length > 0 ? `selecao_${sel.length}` : 'todos';

  if (kind === 'csv_proj') {
    const lines = ['id,description,projected_crs,easting_m,northing_m,altitude_elipsoidal_m,native_crs,status_original,quality,source,line'];
    for (const p of pts) {
      lines.push([
        JSON.stringify(p.id || ''),
        JSON.stringify(p.description || ''),
        JSON.stringify(p.projected_crs || ''),
        p.projected_easting_m ?? '',
        p.projected_northing_m ?? '',
        p.altitude_elipsoidal_m ?? '',
        JSON.stringify(p.native_crs || ''),
        JSON.stringify(p.status_original || ''),
        JSON.stringify(p.quality || ''),
        JSON.stringify(p.source || ''),
        p.line ?? '',
      ].join(','));
    }
    downloadText(`pontos_projetados_${tag}.csv`, lines.join('\n') + '\n', 'text/csv; charset=utf-8');
  } else if (kind === 'csv_nat') {
    const lines = ['id,description,native_crs,longitude,latitude,altitude_elipsoidal_m,record_status,quality,source,sha256,line'];
    for (const p of pts) {
      lines.push([
        JSON.stringify(p.id || ''),
        JSON.stringify(p.description || ''),
        JSON.stringify(p.native_crs || ''),
        p.longitude ?? '',
        p.latitude ?? '',
        p.altitude_elipsoidal_m ?? '',
        JSON.stringify(p.record_status || ''),
        JSON.stringify(p.quality || ''),
        JSON.stringify(p.source || ''),
        JSON.stringify(p.sha256 || ''),
        p.line ?? '',
      ].join(','));
    }
    downloadText(`pontos_nativos_${tag}.csv`, lines.join('\n') + '\n', 'text/csv; charset=utf-8');
  } else if (kind === 'png') {
    const a = document.createElement('a');
    a.href = $('map-canvas').toDataURL('image/png');
    a.download = `mapa_${currentAudit?.project_name || 'gnss'}.png`;
    a.click();
  }
}

function pointInPoly(x, y, poly) {
  let inside = false;
  for (let i = 0, j = poly.length - 1; i < poly.length; j = i++) {
    const [xi, yi] = poly[i];
    const [xj, yj] = poly[j];
    const intersect = ((yi > y) !== (yj > y)) && (x < ((xj - xi) * (y - yi)) / ((yj - yi) || 1e-12) + xi);
    if (intersect) inside = !inside;
  }
  return inside;
}

function setMapMode(mode) {
  mapState.mode = mode;
  mapState.polyPts = [];
  mapState.rectNow = null;
  $('mode-pan').classList.toggle('active-tool', mode === 'pan');
  $('mode-rect').classList.toggle('active-tool', mode === 'rect');
  $('mode-poly').classList.toggle('active-tool', mode === 'poly');
  $('map-canvas').classList.toggle('mode-select', mode !== 'pan');
  drawMap();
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
  for (const w of [...(ev?.occupation_warnings || []), ...(dec.limitations || [])]) {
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
  selectedKeys.clear();
  $('archive-run').classList.remove('hidden');

  const projLabel = a.project_name || (a.role === 'base' ? 'Base' : 'Rover');
  text('survey-title', `${projLabel} · ${VIEW_LABELS[currentView] || currentView}`);

  // Quality summary metrics
  $('quality-metrics').replaceChildren();
  const ptsAll = a.points || [];
  const hrmsVals = ptsAll.map(p => parseFloat(p.original_fields?.HRMS)).filter(Number.isFinite);
  const vrmsVals = ptsAll.map(p => parseFloat(p.original_fields?.VRMS)).filter(Number.isFinite);
  const pdopVals = ptsAll.map(p => parseFloat(p.original_fields?.PDOP)).filter(Number.isFinite);
  const statusCounts = {};
  ptsAll.forEach(p => {
    const st = p.status_original || '—';
    statusCounts[st] = (statusCounts[st] || 0) + 1;
  });
  const statusText = Object.entries(statusCounts).map(([k, v]) => `${k}: ${v}`).join(' · ') || '—';
  const fmtRange = arr => arr.length ? `${Math.min(...arr).toFixed(3)} – ${Math.max(...arr).toFixed(3)}` : '—';
  for (const [lbl, val] of [
    ['Soluções de campo', statusText],
    ['HRMS (m)', fmtRange(hrmsVals)],
    ['VRMS (m)', fmtRange(vrmsVals)],
    ['PDOP', fmtRange(pdopVals)],
  ]) {
    const m = document.createElement('div');
    m.className = 'metric';
    m.append(node('span', lbl), node('strong', val));
    $('quality-metrics').append(m);
  }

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
  updateSelectionUI(false);

  $('exports').replaceChildren();
  for (const [n, label] of [
    ['points.csv', 'CSV nativo (completo)'],
    ['points.geojson', 'GeoJSON (EPSG:4326 via PROJ)'],
    ['audit.json', 'Auditoria JSON'],
  ]) {
    const e = node('a', label);
    e.href = `/api/runs/${a.id}/${n}`;
    e.download = n;
    e.className = 'pill';
    $('exports').append(e);
  }
  const btnCsvNat = node('button', 'Exportar CSV nativo (seleção/filtro)');
  btnCsvNat.type = 'button';
  btnCsvNat.className = 'outline small';
  btnCsvNat.addEventListener('click', () => exportPointsSubset('csv_nat'));

  const btnCsvProj = node('button', 'Exportar CSV projetado (UTM)');
  btnCsvProj.type = 'button';
  btnCsvProj.className = 'outline small';
  btnCsvProj.addEventListener('click', () => exportPointsSubset('csv_proj'));

  const btnPng = node('button', 'Exportar Mapa (PNG)');
  btnPng.type = 'button';
  btnPng.className = 'outline small';
  btnPng.addEventListener('click', () => exportPointsSubset('png'));

  $('exports').append(btnCsvNat, btnCsvProj, btnPng);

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
  selectedKeys.clear();
  fitMapBounds();
  updateSelectionUI(false);
});

$('color-by').addEventListener('change', () => drawMap());
$('show-labels').addEventListener('change', () => drawMap());
$('marker-size').addEventListener('input', () => drawMap());

$('point-search').addEventListener('input', () => {
  const q = $('point-search').value.trim().toLowerCase();
  selectedKeys.clear();
  if (q) {
    const matches = getFilteredPoints().filter(p => (p.id || '').toLowerCase().includes(q));
    matches.forEach(p => selectedKeys.add(pointKey(p)));
  }
  updateSelectionUI(true);
});

$('mode-pan').addEventListener('click', () => setMapMode('pan'));
$('mode-rect').addEventListener('click', () => setMapMode('rect'));
$('mode-poly').addEventListener('click', () => setMapMode('poly'));
$('clear-sel').addEventListener('click', () => {
  selectedKeys.clear();
  mapState.polyPts = [];
  updateSelectionUI(false);
});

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

$('map-expand').addEventListener('click', () => {
  const sec = $('points');
  sec.classList.toggle('map-expanded');
  $('map-expand').textContent = sec.classList.contains('map-expanded') ? 'Compactar' : 'Expandir';
  drawMap();
});

$('map-fullscreen').addEventListener('click', () => {
  const sec = $('points');
  if (!document.fullscreenElement) sec.requestFullscreen?.();
  else document.exitFullscreen?.();
});

const mapCanvas = $('map-canvas');
function canvasXY(e) {
  const rect = mapCanvas.getBoundingClientRect();
  return [
    (e.clientX - rect.left) * (mapCanvas.width / rect.width),
    (e.clientY - rect.top) * (mapCanvas.height / rect.height),
  ];
}

mapCanvas.addEventListener('wheel', e => {
  e.preventDefault();
  const [mx, my] = canvasXY(e);
  const f = e.deltaY < 0 ? 1.2 : 1 / 1.2;
  mapState.offsetX = mx - (mx - mapState.offsetX) * f;
  mapState.offsetY = my - (my - mapState.offsetY) * f;
  mapState.scale *= f;
  drawMap();
});

mapCanvas.addEventListener('mousedown', e => {
  const [mx, my] = canvasXY(e);
  if (mapState.mode === 'rect') {
    mapState.dragging = true;
    mapState.startX = mx;
    mapState.startY = my;
    mapState.rectNow = { x0: mx, y0: my, x1: mx, y1: my };
    return;
  }
  if (mapState.mode === 'pan') {
    mapState.dragging = true;
    mapState.dragMoved = false;
    mapState.lastX = mx;
    mapState.lastY = my;
  }
});

window.addEventListener('mousemove', e => {
  const [mx, my] = canvasXY(e);
  if (currentAudit && mapState.screenPts.length) {
    const [wx, wy] = screenToWorld(mx, my);
    text(
      'map-cursor',
      mapState.useProjected
        ? `Cursor (${mapState.projCrs}): E ${wx.toFixed(2)} m, N ${wy.toFixed(2)} m`
        : `Cursor (EPSG:4326): Lon ${wx.toFixed(6)}, Lat ${wy.toFixed(6)}`
    );
  }
  if (!mapState.dragging) return;
  if (mapState.mode === 'rect' && mapState.rectNow) {
    mapState.rectNow.x1 = mx;
    mapState.rectNow.y1 = my;
    drawMap();
    return;
  }
  if (mapState.mode === 'pan') {
    const dx = mx - mapState.lastX;
    const dy = my - mapState.lastY;
    if (Math.abs(dx) > 2 || Math.abs(dy) > 2) mapState.dragMoved = true;
    mapState.offsetX += dx;
    mapState.offsetY += dy;
    mapState.lastX = mx;
    mapState.lastY = my;
    drawMap();
  }
});

window.addEventListener('mouseup', e => {
  if (!mapState.dragging) return;
  mapState.dragging = false;
  if (mapState.mode === 'rect' && mapState.rectNow) {
    const r = mapState.rectNow;
    const minX = Math.min(r.x0, r.x1), maxX = Math.max(r.x0, r.x1);
    const minY = Math.min(r.y0, r.y1), maxY = Math.max(r.y0, r.y1);
    mapState.rectNow = null;
    if (!e.shiftKey) selectedKeys.clear();
    for (const item of mapState.screenPts) {
      if (item.sx >= minX && item.sx <= maxX && item.sy >= minY && item.sy <= maxY) {
        selectedKeys.add(pointKey(item.p));
      }
    }
    updateSelectionUI(true);
  }
});

mapCanvas.addEventListener('click', e => {
  const [mx, my] = canvasXY(e);
  if (mapState.mode === 'poly') {
    mapState.polyPts.push([mx, my]);
    drawMap();
    return;
  }
  if (mapState.mode !== 'pan' || mapState.dragMoved) return;
  let best = null, bestD2 = 16 * 16;
  for (const item of mapState.screenPts) {
    const d2 = (item.sx - mx) ** 2 + (item.sy - my) ** 2;
    if (d2 < bestD2) {
      bestD2 = d2;
      best = item.p;
    }
  }
  if (best) {
    if (!e.shiftKey) selectedKeys.clear();
    const k = pointKey(best);
    if (e.shiftKey && selectedKeys.has(k)) selectedKeys.delete(k);
    else selectedKeys.add(k);
    updateSelectionUI(true);
  }
});

mapCanvas.addEventListener('dblclick', e => {
  if (mapState.mode !== 'poly' || mapState.polyPts.length < 3) return;
  if (!e.shiftKey) selectedKeys.clear();
  for (const item of mapState.screenPts) {
    if (pointInPoly(item.sx, item.sy, mapState.polyPts)) {
      selectedKeys.add(pointKey(item.p));
    }
  }
  mapState.polyPts = [];
  updateSelectionUI(true);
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

if ($('session-unlock-form')) {
  $('session-unlock-form').addEventListener('submit', async e => {
    e.preventDefault();
    const errEl = $('session-unlock-error');
    if (errEl) errEl.classList.add('hidden');
    try {
      const tok = ($('session-token-input').value || '').trim();
      const s = await json('/api/session', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ token: tok }),
      });
      setIdentityUI(s);
      $('session-token-input').value = '';
      await refresh();
    } catch (err) {
      if (errEl) {
        errEl.textContent = err.message;
        errEl.classList.remove('hidden');
      }
    }
  });
}

(async () => {
  const s = await loadSession();
  if (!s || !s.authenticated) return;
  await refresh();
})().catch(e => text('status', e.message));
