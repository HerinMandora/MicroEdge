'use strict';
const el = id => document.getElementById(id);
const fmt = (v, digits = 2) =>
    v == null ? 'N/A'
              : Number(v).toLocaleString(
                    'en-US', {minimumFractionDigits : digits, maximumFractionDigits : digits});
const pct = v => v == null ? 'N/A' : fmt(100 * v, 1) + '%';
const sec = ms => fmt(ms / 1000, 1) + ' s';
const tone = d => d === 'UP' ? 'green' : d === 'DOWN' ? 'red' : '';
let state;
let offline = false;
function options(id, values) {
    const s = el(id), old = s.value;
    if (Array.from(s.options, o => o.value).join('|') === values.join('|'))
        return;
    s.replaceChildren(...values.map(v => new Option(v, v)));
    if (values.includes(old))
        s.value = old;
}
function table(id, rows, cols, empty) {
    const body = el(id);
    body.replaceChildren();
    if (!rows.length) {
        const cell = body.insertRow().insertCell();
        cell.colSpan = cols;
        cell.className = 'empty';
        cell.textContent = empty;
        return;
    }
    for (const row of rows) {
        const tr = body.insertRow();
        for (const v of row) {
            const td = tr.insertCell();
            td.textContent = v;
        }
    }
}
function levels(id, rows) {
    table(id,
          rows.map(
              r => [r[0].toLocaleString("en-US", {minimumFractionDigits : 1, maximumFractionDigits : 8}),
                    fmt(r[1], 4), fmt(r[2], 4)]),
          3, 'Awaiting book');
    rows.forEach((r, i) => {
        const cells = el(id).rows[i].cells;
        cells[1].title = fmt(r[1], 8);
        cells[2].title = fmt(r[2], 8);
        cells[0].className = id === 'bids' ? 'green' : 'red';
        const td = cells[2];
        td.className = 'depth-cell ' + (id === 'asks' ? 'ask-cell' : '');
        const bar = document.createElement('i');
        bar.style.width = 100 * r[3] + '%';
        td.append(bar);
    });
}
function chart(id, data, indices, colors, fixed) {
    const c = el(id), width = c.clientWidth, height = c.clientHeight,
          ratio = window.devicePixelRatio || 1;
    c.width = width * ratio;
    c.height = height * ratio;
    const ctx = c.getContext('2d');
    ctx.scale(ratio, ratio);
    ctx.font = '10px monospace';
    ctx.lineWidth = 1;
    if (!data.length) {
        ctx.fillStyle = '#a1aaa8';
        ctx.textAlign = 'center';
        ctx.fillText('Awaiting verified observations', width / 2, height / 2);
        return;
    }
    const left = fixed ? 30 : 66, right = width - 9, top = 7, bottom = height - 20;
    const values = data.flatMap(p => indices.map(i => p[i]));
    let lo = fixed ? -1 : Math.min(...values), hi = fixed ? 1 : Math.max(...values);
    if (hi === lo) {
        hi += .01;
        lo -= .01;
    }
    const x = t => left + (right - left) * (t - data[0][0]) / Math.max(1, data.at(-1)[0] - data[0][0]);
    const y = v => bottom - (v - lo) * (bottom - top) / (hi - lo);
    for (let i = 0; i < 3; i++) {
        const v = lo + (hi - lo) * i / 2;
        ctx.strokeStyle = '#333a39';
        ctx.beginPath();
        ctx.moveTo(left, y(v));
        ctx.lineTo(right, y(v));
        ctx.stroke();
        ctx.fillStyle = '#a1aaa8';
        ctx.fillText(fmt(v, fixed ? 1 : 2), 0, y(v) + 3);
    }
    indices.forEach((k, j) => {
        ctx.strokeStyle = colors[j];
        ctx.lineWidth = 1.6;
        ctx.beginPath();
        data.forEach((p, i) => {
            if (i)
                ctx.lineTo(x(p[0]), y(p[k]));
            else
                ctx.moveTo(x(p[0]), y(p[k]));
        });
        ctx.stroke();
        const last = data.at(-1);
        ctx.fillStyle = colors[j];
        ctx.beginPath();
        ctx.arc(x(last[0]), y(last[k]), 2, 0, 2 * Math.PI);
        ctx.fill();
    });
    ctx.fillStyle = '#a1aaa8';
    ctx.fillText(sec(data[0][0]), left, height - 2);
    ctx.textAlign = 'right';
    ctx.fillText(sec(data.at(-1)[0]), right, height - 2);
}
function render() {
    if (!state?.pairs)
        return;
    options('pair', Object.keys(state.pairs));
    const symbol = el('pair').value, p = state.pairs[symbol], q = p.quote;
    const horizons = [...new Set(p.research.map(r => String(r.h))) ];
    options('horizon', horizons);
    const h = Number(el('horizon').value), stats = p.research.filter(r => r.h === h);
    options('strategy', stats.map(r => r.name));
    el('session').textContent = state.mode + ' session';
    const status = offline ? 'Dashboard disconnected' : state.connected ? p.status : state.status;
    el('status').textContent = status + (q && (offline || p.historical) ? ' · historical quote' : '');
    el('selectedH').textContent = h + ' ms horizon';
    for (const id of ['bid', 'ask', 'mid', 'spread', 'micro'])
        el(id).textContent = fmt(q?.[id], id === 'micro' ? 4 : 2);
    levels('bids', q?.bids || []);
    levels('asks', q?.asks || []);
    el('baseUnit').textContent = symbol.split('/')[0];
    el('volB').textContent = fmt(q?.bidVolume, 4);
    el('volA').textContent = fmt(q?.askVolume, 4);
    el('balance').style.width = (q ? 100 * q.bidShare : 0) + '%';
    el('balance').parentNode.classList.toggle('active', Boolean(q));
    el('bps').textContent = q ? fmt(q.bps, 3) + ' bp' : 'N/A';
    el('vol').textContent = fmt(q?.vol, 7);
    [1, 5, 10].forEach((d, i) => el('obi' + d).textContent = fmt(q?.obi[i], 2));
    chart('priceChart', p.chart, [ 1, 2 ], [ '#97b7d8', '#dddddd' ], false);
    chart('obiChart', p.chart, [ 3, 4, 5 ], [ '#dddddd', '#97b7d8', '#d7bd87' ], true);
    el('call').textContent = (!offline && !p.historical && p.call) || 'N/A';
    el('call').className = tone(p.call);
    const recent = p.history.filter(r => r.h === h).slice(-10).reverse();
    table('history',
          recent.map(r => [sec(r.t), r.p, r.a === 'NEUTRAL' ? 'FLAT' : r.a || 'N/A',
                           r.delay == null ? 'N/A' : fmt(r.delay, 1) + ' ms',
                           r.match == null ? r.status
                           : r.match       ? 'Correct'
                                           : 'Incorrect']),
          5, 'Awaiting matured predictions');
    recent.forEach((r, i) => { el('history').rows[i].cells[1].className = tone(r.p); });
    const moveCounts = r => r.correctMoves + ' / ' + r.actualMoves;
    table('strategies', stats.map(r => [r.name, r.n, pct(r.accuracy), pct(r.moving), moveCounts(r), pct(r.coverage), pct(r.invalidRate)]),
          7, 'Awaiting evaluation');
    const selected = stats.find(r => r.name === el('strategy').value);
    el('outcomes').textContent = 'Actual outcomes: down ' + selected.outcomes[0] +
        ', unchanged ' + selected.outcomes[1] + ', up ' + selected.outcomes[2];
    table('matrix', selected.matrix.map((r, i) => [[ 'Down', 'Neutral', 'Up' ][i], ...r]), 4,
          'Awaiting evaluation');
    const byHorizon = p.research.filter(r => r.name === selected.name);
    table('horizons', byHorizon.map(r => [r.h + ' ms', r.n, r.invalid, pct(r.accuracy), pct(r.moving), moveCounts(r), fmt(r.delayLimitMs,1)+' ms']),
          7, 'Awaiting evaluation');
    const entries = [
        [ 'Frames / s', fmt(state.rate, 0) ],
        [
            'P50 / P95 / P99',
            state.latency ? state.latency.map(v => fmt(v, 0)).join(' / ') + ' µs' : 'N/A'
        ],
        [ 'Queue / 1,024', state.occupancy ], [ 'Uptime', sec(state.uptime) ],
        [ 'CRC failures', state.crcFailures ], [ 'Reconnects', state.retries ],
        [ 'Overflow gaps', state.overflows ], [ 'Stale intervals', state.staleEvents ]
    ];
    el('telemetry').replaceChildren(...entries.map(([ name, value ]) => {
        const div = document.createElement('div'), l = document.createElement('label'),
              b = document.createElement('b');
        l.textContent = name;
        b.textContent = value;
        div.append(l, b);
        return div;
    }));
    el('clock').textContent = 'Session ' + sec(state.elapsed) + (p.exchange ? '  /  ' + p.exchange : '');
}
async function refresh() {
    try {
        const res = await fetch('/state', {cache : 'no-store', signal: AbortSignal.timeout(3000)});
        if (!res.ok)
            throw Error(res.statusText);
        state = await res.json();
        offline = false;
        render();
    } catch {
        offline = true;
        if (state?.pairs) render();
        else el('status').textContent = 'Dashboard disconnected';
    }
    setTimeout(refresh, 500);
}
for (const id of ['pair', 'horizon', 'strategy'])
    el(id).addEventListener('change', render);
window.addEventListener('resize', render);
const recorded = el('recorded-state');
if (recorded) {
    state = JSON.parse(recorded.textContent);
    render();
} else
    refresh();
