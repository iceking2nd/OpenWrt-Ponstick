'use strict';
'require baseclass';
'require rpc';

/*
 * Peter-Pon live pages — ONE poller per page (TASKS #498 phase 2; DESIGN_LIVE_PAGES_498.md §12 the `live_get` contract, §13).
 *
 *   const P = live.page();                 the page's poller (created once; every widget on the page shares it)
 *   const off = P.subscribe(ids, cb, { slow: true });   cb(P, ev): ev.type = 'data' | 'error' | 'inventory' | 'reset'
 *   P.history(id, '5m' | '1h' | '24h' | ms) -> { t: [wall ms], v: [raw int | null], g: [true = a gap's null],
 *                                                     tier: 'fast'|'slow', period, start, end }
 *   P.latest(id) -> { v, t, seq, tier } | null          P.inventory() -> live_inv's section | null
 *   P.peaks() -> { id: { v, t_ms, win_ms } }            the sampler's since-boot peaks (the live section's `peak`, W629: gem.<i>.rx/tx_kbps;
 *                                                       v in the id's unit, t_ms the unit's uptime when that sample ended); {} before one
 *   P.pause() / P.resume() / P.paused()                 P.stats() -> counters (requests, errors, rings, …)
 *   live.create({ call, callInventory, now, setTimer, clearTimer, doc, auto }) -> a poller on any transport (the harness);
 *                                                       call(since, slow, slow_since) answers what luci.gpon live_get does
 *
 * Behaviour (each asserted by port_scoping/scripts/luci_live_check.py):
 *  · ONE `luci.gpon live_get {since, slow, slow_since}` per tick whatever the number of subscribers; ticks follow the daemon's period_ms
 *    while it answers from its FAST tier (a SLOW-tier answer — the page's first poll — keeps the 1 s period, so the heartbeat starts FAST);
 *    never two requests in flight; no request while no one is subscribed.
 *  · client rings FAST (300) and SLOW (1440), merged by seq: a sample with seq ≤ the newest held is an OVERLAP (dropped); a
 *    seq > newest + 1 is a GAP (the line breaks there); a response whose `seq` is BELOW the newest held, or whose `pid` (the
 *    rpcd method passes omci_ngd's) differs from the last one, means omci_ngd restarted: the FAST ring is cleared and
 *    re-fetched from scratch (since = -1; rpcd reads it as 0) at once; the SLOW ring is kept while its own
 *    seq continues (the daemon restores it, §12) and cleared only when that seq goes backwards too.
 *  · SLOW is asked for (slow: true) on the first tick and then once a minute, only while a subscriber wants it.
 *  · subscribers belong to the PAGE they were made on (page(): L.env.dispatchpath): footstrap's SPA router keeps this module and
 *    never tells a view it was left, so they are dropped once another page is shown — subscribe()'s off() carries .alive();
 *  · pauses while document.hidden (no request at all) and ticks at once when the tab is shown again;
 *    errors ({error} or a failed call) back off: period × 2, × 4 … up to 30 s; the first success returns to the period.
 *  · the inventory (inventory_get) is fetched when the response's inv_seq differs from the one held.
 *  · unit time (uptime ms) → wall time: offset = the smallest (now − newest t) seen since the last reset (the freshest sample).
 *  · the SLOW ask carries slow_since = the newest SLOW seq held (0 when none), so a minute costs one sample, not the ring.
 *  · live_get answers the documents as TEXT, { raw, seq, pid, inv_seq, tier, period_ms, docs: [document text, …] } — rpcd parses
 *    nothing (its json() costs ~250-550 target instructions per byte, IMPL_OMCI_NGD.md); here each doc is JSON.parse'd, its
 *    section taken (tool `live` = FAST samples, `live_slow` = SLOW samples; another daemon's pid is ignored), the samples past
 *    since / slow_since kept — the documents of one tool as ONE run in their order (omci_ngd's pages, W900; no overlap) —
 *    by rawToObject. An answer without `docs` is an error (W909: the object mode rpcd parsed itself is gone, and with it the
 *    raw flag of the request and of create()).
 * ⚠ LIMITATIONS: a daemon
 *   restart is seen by its pid (or, without one, only while its new seq is below the old one — else it looks like a gap; the
 *   times stay right, because charts plot by time); rpcd clamps since to ≥ 0, so a sample numbered 0 is never returned; wall time is the client's clock, so the time axis is as right as the browser's clock.
 */

const FAST_CAP = 300, SLOW_CAP = 1440, SLOW_PERIOD = 60000, BACKOFF_MAX = 30000;
const FAST_PERIOD_MAX = 10000;                 /* the longest period ever taken from an answer (a FAST one) */
const WINDOWS = { '5m': 300000, '1h': 3600000, '24h': 86400000 };

function Ring(cap) {
	this.cap = cap;
	this.clear();
}

Ring.prototype.clear = function() {
	this.seq = [];
	this.t = [];
	this.gap = [];
	this.m = {};
	this.last = null;
};

Ring.prototype.size = function() {
	return this.seq.length;
};

/* RAW mode: one document's text -> { tool, pid, s: its section } | null */
function rawSection(txt) {
	let d;
	try {
		d = JSON.parse(txt);
	}
	catch (e) {
		return null;
	}
	const s = d && d.schema === 'omci-ng/1' && typeof d.tool === 'string' ? d[d.tool] : null;
	return (s && typeof s.seq === 'number' && Array.isArray(s.t) && s.m && typeof s.m === 'object') ? { tool: d.tool, pid: d.pid, s: s } : null;
}

/* append the samples of section s with lo < seq < hi to out { seq0, t, m } (ids missing on either side are nulls) */
function rawPick(s, lo, hi, out) {
	const n = s.t.length, s0 = s.seq - n + 1, i0 = Math.max(0, lo - s0 + 1), i1 = Math.min(n, hi - s0);
	if (i0 >= i1)
		return;
	const had = out.t.length;
	if (out.seq0 === null)
		out.seq0 = s0 + i0;
	for (const id in s.m)
		if (!out.m[id])
			out.m[id] = new Array(had).fill(null);
	for (let i = i0; i < i1; i++)
		out.t.push(s.t[i]);
	for (const id in out.m) {
		const col = Array.isArray(s.m[id]) && s.m[id].length === n ? s.m[id] : null;
		for (let i = i0; i < i1; i++)
			out.m[id].push(col ? col[i] : null);
	}
}

/* a raw answer -> the object answer (§12 shape) the poller handles. Several documents of one tool are one run in order: the
 * daemon's pages (W900: omci_ngd answers 64 FAST / 192 SLOW samples per call, rpcd passes every page), or a ring then its tail */
function rawToObject(r, since, slowSince) {
	const fast = { seq0: null, t: [], m: {} };
	let slow = null, top = since, peak = null, sb = null, stop = slowSince;
	(r.docs || []).forEach(function(txt) {
		const d = typeof txt === 'string' ? rawSection(txt) : null;
		if (!d || (typeof r.pid === 'number' && d.pid !== r.pid))
			return;
		if (d.s.peak && Array.isArray(d.s.peak.id))
			peak = d.s.peak;                                /* the newest document's since-boot peaks win */
		if (d.tool === 'live') {
			rawPick(d.s, top, d.s.seq + 1, fast);           /* the ring first, then the tail: never an overlap */
			if (fast.seq0 !== null)
				top = fast.seq0 + fast.t.length - 1;
		}
		else if (d.tool === 'live_slow') {
			if (!sb)
				sb = { seq0: null, t: [], m: {} };
			rawPick(d.s, stop, d.s.seq + 1, sb);
			if (sb.seq0 !== null)
				stop = sb.seq0 + sb.t.length - 1;
			slow = { seq: Math.max(d.s.seq, slow ? slow.seq : d.s.seq), seq0: sb.seq0 === null ? d.s.seq + 1 : sb.seq0,
				period_ms: d.s.period_ms, t: sb.t, m: sb.m };
		}
	});
	if (fast.seq0 === null)
		fast.seq0 = (typeof r.seq === 'number' ? r.seq : 0) + 1;
	return { seq: r.seq, tier: r.tier, period_ms: r.period_ms, pid: r.pid, inv_seq: r.inv_seq, fast: fast, slow: slow, peak: peak,
		slowMore: r.slow_more === true };
}

/* block = { seq0, t: [...], m: { id: [...] } } -> { added, gap } */
Ring.prototype.merge = function(b) {
	const out = { added: 0, gap: false };
	if (!b || !Array.isArray(b.t) || b.t.length === 0 || typeof b.seq0 !== 'number')
		return out;
	const ids = Object.keys(b.m || {});
	for (let i = 0; i < b.t.length; i++) {
		const s = b.seq0 + i;
		if (this.last !== null && s <= this.last)
			continue;                                       /* overlap */
		const g = this.last !== null && s > this.last + 1;
		if (g)
			out.gap = true;
		const n = this.seq.length;
		this.seq.push(s);
		this.t.push(b.t[i]);
		this.gap.push(g);
		for (let k = 0; k < ids.length; k++) {
			if (!this.m[ids[k]]) {
				this.m[ids[k]] = [];
				for (let j = 0; j < n; j++)
					this.m[ids[k]].push(null);
			}
		}
		for (const id in this.m) {
			const a = b.m && b.m[id];
			const v = a ? a[i] : null;
			this.m[id].push(typeof v === 'number' && isFinite(v) ? v : null);
		}
		this.last = s;
		out.added++;
	}
	const over = this.seq.length - this.cap;
	if (over > 0) {
		this.seq.splice(0, over);
		this.t.splice(0, over);
		this.gap.splice(0, over);
		for (const id in this.m)
			this.m[id].splice(0, over);
	}
	return out;
};

function newest(b) {
	return (b && typeof b.seq0 === 'number' && Array.isArray(b.t) && b.t.length) ? b.seq0 + b.t.length - 1 : null;
}

function create(o) {
	o = o || {};
	const call = o.call;
	const callInventory = o.callInventory;
	const now = o.now || function() { return Date.now(); };
	const setTimer = o.setTimer || function(f, ms) { return window.setTimeout(f, ms); };
	const clearTimer = o.clearTimer || function(h) { window.clearTimeout(h); };
	const doc = o.doc || (typeof document !== 'undefined' ? document : null);
	const auto = o.auto !== false;
	/* o.pageKey() -> the page now on screen (page(): L.env.dispatchpath). A subscriber belongs to the page it was made on and
	 * is dropped once another page is shown: footstrap's SPA router (fs-router.js) keeps the document and this module across
	 * navigations and never tells a view it was left, so every visit used to ADD its subscribers — measured on the second
	 * tester's replay (luci_replay.py, 2026-10-01): 1 → 133 after ten navigations, every tick running every dead page's
	 * redraw, and the dead pages' cadence holding the poll at 1 s on pages that ask for 3 s. Absent (the harness): no paging. */
	const pageKey = typeof o.pageKey === 'function' ? o.pageKey : null;

	const fast = new Ring(FAST_CAP), slow = new Ring(SLOW_CAP);
	const subs = [];
	let timer = null, inflight = null, errors = 0, userPaused = false, lastSlowAt = null;
	let period = 1000, slowPeriod = SLOW_PERIOD, tier = null, offset = null, inv = null, invSeq = null, invBusy = false, pid = null, peaks = {};
	const st = { requests: 0, errors: 0, resets: 0, slowRequests: 0, gaps: 0, lastDelay: null, lastError: null };

	function hidden() {
		return !!(doc && doc.hidden);
	}

	function prune() {
		if (!pageKey)
			return;
		const k = pageKey();
		for (let i = subs.length - 1; i >= 0; i--)
			if (subs[i].page !== k)
				subs.splice(i, 1);
	}

	function wantSlow() {
		return subs.some(function(s) { return s.opts.slow; });
	}

	/* the poll interval: the daemon's FAST period, stretched to the LEAST patient subscriber's opts.every (ms; absent = no
	 * stretch). The Overview card asks every 3000: stock's Overview refreshes every 5 s, and at ~20 ms of the unit's CPU per
	 * request (r593 measurement, 2026-09-30) a 1 s poll there cost +2.4 %. Capped at 8 s so the 10 s heartbeat never lapses. */
	function pollEvery() {
		let m = null;
		for (let i = 0; i < subs.length; i++) {
			const e = +(subs[i].opts && subs[i].opts.every) || 0;
			m = (m === null) ? e : Math.min(m, e);
		}
		return Math.min(Math.max(period, m || 0), 8000);
	}

	function notify(ev) {
		prune();
		subs.slice().forEach(function(s) {
			try {
				s.cb(api, ev);
			}
			catch (e) {
				if (window.console) console.error(e);
			}
		});
	}

	function stop() {
		if (timer !== null) {
			clearTimer(timer);
			timer = null;
		}
	}

	function schedule(ms) {
		stop();
		st.lastDelay = ms;
		if (!auto || !subs.length || userPaused || hidden())
			return;
		timer = setTimer(function() { timer = null; tick(); }, ms);
	}

	function fail(err) {
		errors++;
		st.errors++;
		st.lastError = String(err && err.message || err);
		notify({ type: 'error', error: st.lastError, errors: errors });
		return Math.min(period * Math.pow(2, errors), BACKOFF_MAX);
	}

	function fetchInventory() {
		if (!callInventory || invBusy)
			return;
		invBusy = true;
		Promise.resolve().then(callInventory).then(function(r) {
			invBusy = false;
			if (r && typeof r === 'object' && !r.error) {
				inv = r;
				notify({ type: 'inventory', inventory: r });
			}
			else
				invSeq = null;                              /* try again at the next change or tick */
		}, function() {
			invBusy = false;
			invSeq = null;
		});
	}

	function handle(r, since, slowSince) {
		if (!r || typeof r !== 'object' || r.error)
			return fail(r && r.error ? r.error : 'no answer');
		if (!Array.isArray(r.docs))
			return fail('not a live answer');
		r = rawToObject(r, since, slowSince);
		errors = 0;
		if (r.peak && Array.isArray(r.peak.id)) {
			const pk = {};
			r.peak.id.forEach(function(id, i) {
				pk[id] = { v: (r.peak.v || [])[i], t_ms: (r.peak.t_ms || [])[i], win_ms: (r.peak.win_ms || [])[i] };
			});
			peaks = pk;
		}
		/* follow the daemon's period only while it samples FAST: at a page's first poll the sampler is still in its SLOW tier
		 * (period_ms 60000), and adopting that would poll once a minute — too rarely for the heartbeat to keep FAST running,
		 * so FAST would stop 10 s after every poll (found on the unit, r593, 2026-09-30). Otherwise keep the FAST period. */
		if (r.tier === 'fast' && typeof r.period_ms === 'number' && r.period_ms >= 250 && r.period_ms <= FAST_PERIOD_MAX)
			period = r.period_ms;
		else if (period > FAST_PERIOD_MAX)
			period = 1000;
		tier = r.tier || tier;
		let reset = false, again = false;
		/* a seq below the newest held: omci_ngd restarted (its FAST numbering starts again) */
		const top = typeof r.seq === 'number' ? r.seq : newest(r.fast);
		const pidChanged = typeof r.pid === 'number' && pid !== null && r.pid !== pid;
		if (typeof r.pid === 'number')
			pid = r.pid;
		if ((fast.last !== null && top !== null && top < fast.last) || (pidChanged && fast.last !== null)) {
			fast.clear();
			offset = null;
			reset = true;
			again = true;           /* the answer was cut at the OLD since: ask again at once for everything the daemon has */
			st.resets++;
		}
		const f = again ? { added: 0, gap: false } : fast.merge(r.fast);
		let s = { added: 0, gap: false };
		if (r.slow && typeof r.slow === 'object') {
			/* the SLOW numbering went backwards (a new omci_ngd that kept no SLOW ring): cleared, and asked again at once from 0 —
			 * the answer's documents were cut at the OLD slow_since, so its own samples are not here (rawToObject); its seq is
			 * (W909: the document's seq, not the newest sample kept — none was kept, so the restart went unseen) */
			const sn = typeof r.slow.seq === 'number' ? r.slow.seq : newest(r.slow);
			let slowAgain = false;
			if (slow.last !== null && sn !== null && sn < slow.last) {
				slow.clear();
				reset = true;
				slowAgain = again = true;
			}
			s = slow.merge(r.slow);
			/* an answer that ended inside the SLOW ring (rpcd's bounds, slow_more): the rest is asked at the next ordinary poll,
			 * from the newest SLOW sample now held — only while this one added samples, so a part that does not move waits the
			 * minute as before instead of asking at every poll */
			lastSlowAt = slowAgain || (r.slowMore && s.added > 0) ? null : now();
			if (typeof r.slow.period_ms === 'number' && r.slow.period_ms >= 1000)
				slowPeriod = r.slow.period_ms;
		}
		if (f.gap || s.gap)
			st.gaps++;
		const tn = fast.size() ? fast.t[fast.size() - 1] : (slow.size() ? slow.t[slow.size() - 1] : null);
		if (tn !== null && (f.added || (s.added && !fast.size()))) {
			const obs = now() - tn;
			offset = (offset === null || obs < offset) ? obs : offset;
		}
		if (typeof r.inv_seq === 'number' && r.inv_seq !== invSeq) {
			invSeq = r.inv_seq;
			fetchInventory();
		}
		if (reset)
			notify({ type: 'reset' });
		notify({ type: 'data', fast: f.added, slow: s.added, gap: f.gap || s.gap, reset: reset });
		return again ? 0 : pollEvery();
	}

	function tick() {
		if (inflight)
			return inflight;
		stop();
		prune();
		if (!subs.length)
			return Promise.resolve();
		const ws = wantSlow() && (lastSlowAt === null || now() - lastSlowAt >= slowPeriod);
		const since = fast.last === null ? -1 : fast.last;
		st.requests++;
		if (ws)
			st.slowRequests++;
		const slowSince = ws && slow.last !== null ? slow.last : 0;
		inflight = Promise.resolve().then(function() { return call(since, ws, slowSince); })
			/* a throw inside handle() must not strand `inflight` (the poller would stop for the page's life): .catch(fail) */
			.then(function(r) { return handle(r, since, slowSince); }, fail).catch(fail).then(function(delay) {
			inflight = null;
			schedule(delay);
		});
		return inflight;
	}

	function onVisibility() {
		if (hidden())
			stop();
		else if (subs.length && !userPaused && !inflight)
			tick();
	}

	if (doc && doc.addEventListener)
		doc.addEventListener('visibilitychange', onVisibility);

	function wall(t) {
		return t + (offset === null ? now() - t : offset);
	}

	function ringFor(win) {
		return (fast.size() && win <= FAST_CAP * period) ? fast : (slow.size() ? slow : fast);
	}

	function history(id, w) {
		const win = typeof w === 'number' ? w : (WINDOWS[w] || WINDOWS['5m']);
		const ring = ringFor(win);
		const per = ring === fast ? period : slowPeriod;
		const out = { t: [], v: [], g: [], tier: ring === fast ? 'fast' : 'slow', period: per, start: null, end: null };
		const n = ring.size();
		if (!n)
			return out;
		const end = wall(ring.t[n - 1]);
		const start = end - win;
		out.start = start;
		out.end = end;
		/* 5 min opened before the FAST ring filled: the older part comes from SLOW (60 s steps) */
		if (ring === fast && slow.size() && wall(fast.t[0]) > start) {
			const sv = slow.m[id] || [];
			for (let i = 0; i < slow.size(); i++) {
				const tw = wall(slow.t[i]);
				if (tw >= start && tw < wall(fast.t[0]) - SLOW_PERIOD / 2) {
					out.t.push(tw);
					out.v.push(sv[i] === undefined ? null : sv[i]);
					out.g.push(false);
				}
			}
			if (out.t.length) {
				out.t.push((out.t[out.t.length - 1] + wall(fast.t[0])) / 2);
				out.v.push(null);
				out.g.push(true);
			}
		}
		const a = ring.m[id] || [];
		for (let i = 0; i < n; i++) {
			const tw = wall(ring.t[i]);
			if (tw < start)
				continue;
			if (i > 0 && out.t.length && (ring.gap[i] || ring.t[i] - ring.t[i - 1] > per * 2.5)) {
				out.t.push((wall(ring.t[i - 1]) + tw) / 2);    /* a gap is a null between the two samples */
				out.v.push(null);
				out.g.push(true);
			}
			out.t.push(tw);
			out.v.push(a[i] === undefined ? null : a[i]);
			out.g.push(false);
		}
		return out;
	}

	function latest(id) {
		const ring = fast.size() ? fast : slow;
		const n = ring.size();
		if (!n)
			return null;
		const a = ring.m[id];
		return { v: a ? a[n - 1] : null, t: wall(ring.t[n - 1]), seq: ring.seq[n - 1], tier: ring === fast ? 'fast' : 'slow' };
	}

	const api = {
		subscribe: function(ids, cb, opts) {
			prune();
			const s = { ids: [].concat(ids || []), cb: cb, opts: opts || {}, page: pageKey ? pageKey() : null };
			subs.push(s);
			if (s.opts.slow && !slow.size())
				lastSlowAt = null;                          /* the next tick asks for SLOW */
			if (subs.length === 1 && !inflight && !userPaused && !hidden() && auto)
				tick();
			else if (fast.size() || slow.size())
				try { cb(api, { type: 'data', fast: 0, slow: 0, gap: false, reset: false }); } catch (e) {}
			const off = function() {
				const i = subs.indexOf(s);
				if (i >= 0)
					subs.splice(i, 1);
				if (!subs.length)
					stop();
			};
			off.alive = function() { return subs.indexOf(s) >= 0; };   /* false once dropped (by off() or by a page change) */
			return off;
		},
		tick: tick,
		history: history,
		latest: latest,
		inventory: function() { return inv; },
		peaks: function() { return peaks; },
		wall: wall,
		period: function() { return period; },
		tier: function() { return tier; },
		pause: function() { userPaused = true; stop(); },
		resume: function() { userPaused = false; if (!inflight) tick(); },
		paused: function() { return userPaused; },
		pending: function() { return timer !== null; },
		stats: function() {
			return Object.assign({ fast: fast.size(), slow: slow.size(), since: fast.last, slowLast: slow.last, backoff: errors,
				period: period, subscribers: subs.length, offset: offset }, st);
		},
		destroy: function() {
			stop();
			subs.length = 0;
			if (doc && doc.removeEventListener)
				doc.removeEventListener('visibilitychange', onVisibility);
		}
	};
	return api;
}

let pagePoller = null;

function page() {
	if (!pagePoller) {
		const callLive = rpc.declare({ object: 'luci.gpon', method: 'live_get', params: [ 'since', 'slow', 'slow_since' ] });
		const callInv = rpc.declare({ object: 'luci.gpon', method: 'inventory_get' });
		pagePoller = create({ call: callLive, callInventory: callInv,
			pageKey: function() { return (L.env && L.env.dispatchpath || []).join('/'); } });
	}
	return pagePoller;
}

return baseclass.extend({
	create: create,
	rawToObject: rawToObject,
	page: page
});
