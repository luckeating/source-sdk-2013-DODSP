// Ashan UI page. The game (AshanCore) is the one owner of every item: this page only draws the state it is sent
// (AshanUI.inv / AshanUI.hud) and sends back what the player asked for with ashanSend("verb|args"). It never moves an
// item by itself - a drag shows where it would land, and the game answers with the new state.
(function () {
	'use strict';
	var CW = 43.2, CH = 37.35;               // cell size, CSS px (DM's 96 x 83 cell at .45)
	var BELT_X0 = 25, BELT_DX = 47.8;          // belt slot positions in the 480 px belt art
	var S = { cfg: { gridW: 13, gridH: 7, tipDelay: 150, cmpDelay: 800 }, open: false, inv: null, hud: null, mx: -100, my: -100,
		down: null, hover: '', heldLocal: null, tab: 'pack', shift: false,
		cdefs: null, cst: null, cc: { cls: '', vals: null, picks: [], preview: null }, skHover: '', tip: '', msgTimer: 0,
		sdefs: null, book: null, bkSchool: '', bkSpread: 0, bkHover: -1, pageDrag: null, bkMsgTimer: 0 };
	// Item box timing: T.vis = box showing, T.since = when the pointer reached this item, T.warmUntil = a short grace
	// after leaving an item so moving across gaps does not restart the delay.
	var T = { vis: false, since: 0, warmUntil: 0, timer: 0, key: '' };
	function now() { return Date.now(); }

	function send(s) { try { window.ashanSend(s); } catch (e) { } }
	function $(id) { return document.getElementById(id); }
	function el(tag, cls, parent) { var e = document.createElement(tag); if (cls) e.className = cls; if (parent) parent.appendChild(e); return e; }
	function esc(s) { return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }
	// U4: a section is rewritten only when its markup changed. Rewriting identical markup reloads every icon in it
	// and the screen flickers (0.5.3: each attribute click redrew the whole creation panel twice).
	function setHTML(e, html) { if (e && e._ash !== html) { e._ash = html; e.innerHTML = html; } }
	function fmt(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ','); }
	window.onerror = function (msg, src, line) { send('log|js error ' + msg + ' @' + line); };

	// ---------------- magic (0.6.0) ----------------
	// Seven schools: their colours (dark, light) and an emblem drawn for this mod (simple shapes, 100 x 100).
	var SCH = { Fire: ['#c8401c', '#f6a04a'], Water: ['#2463b0', '#7cc0f0'], Earth: ['#4f6b22', '#a9c25a'], Air: ['#3d8aa0', '#bfe6ee'],
		Prime: ['#6a3aa6', '#c9a2f2'], Light: ['#b88412', '#ffe08a'], Dark: ['#2e2140', '#8a6fb0'] };
	var SCH_ORDER = ['Fire', 'Water', 'Earth', 'Air', 'Prime', 'Light', 'Dark'];
	var EMB = {
		Fire: '<path d="M50 8c8 18 30 28 30 52a30 30 0 0 1-60 0c0-14 8-22 14-30 2 10 8 14 12 14-6-12 0-26 4-36z"/>',
		Water: '<path d="M50 8C40 30 24 46 24 64a26 26 0 0 0 52 0C76 46 60 30 50 8z"/>',
		Earth: '<path d="M8 82 36 30l14 22 12-16 30 46z"/>',
		Air: '<path d="M14 40h46a12 12 0 1 0-12-12" fill="none" stroke="currentColor" stroke-width="8" stroke-linecap="round"/><path d="M14 58h62a12 12 0 1 1-12 12" fill="none" stroke="currentColor" stroke-width="8" stroke-linecap="round"/><path d="M20 76h26" stroke="currentColor" stroke-width="8" stroke-linecap="round"/>',
		Prime: '<path d="M50 6 58 38 90 26 64 50 90 74 58 62 50 94 42 62 10 74 36 50 10 26 42 38z"/>',
		Light: '<circle cx="50" cy="50" r="18"/><g stroke="currentColor" stroke-width="7" stroke-linecap="round"><path d="M50 8v14M50 78v14M8 50h14M78 50h14M20 20l10 10M70 70l10 10M80 20 70 30M30 70 20 80"/></g>',
		Dark: '<path d="M62 10a40 40 0 1 0 28 66A34 34 0 0 1 62 10z"/>' };
	var RANK4 = ['Novice', 'Expert', 'Master', 'Grandmaster'];
	function emb(school, size) {
		return '<svg viewBox="0 0 100 100" width="' + size + '" height="' + size + '" style="color:#fff8e6;fill:#fff8e6">' + (EMB[school] || '') + '</svg>';
	}
	function disc(school) { var c = SCH[school] || ['#444', '#888']; return 'background:radial-gradient(circle at 40% 35%,' + c[1] + ',' + c[0] + ' 70%)'; }
	function sealCss(school) { var c = SCH[school] || ['#444', '#888']; return 'background:radial-gradient(circle at 35% 35%,' + c[1] + ',' + c[0] + ' 75%)'; }
	function sdef(id) { var l = S.sdefs || []; for (var i = 0; i < l.length; i++) if (l[i].id === id) return l[i]; return null; }
	var ROMAN = ['I', 'II', 'III', 'IV'];

	// The page in the left hand, its recovery, the active-page pips; the name under the crosshair for a moment after
	// the wheel; the next cast's cost on the mana vial (red when it can't be paid); the quick book while B is held;
	// the belt's scroll group while it is open. The game owns all of it (h.mag): this only draws.
	function renderMagicHud(h) {
		var m = h.mag || {}, box = $('spellBox'), d = m.id ? sdef(m.id) : null, sch = d ? d.schoolName : '';
		box.classList.toggle('hidden', !d);
		if (d) {
			var dk = $('spellDisc');
			if (dk._sch !== sch) { dk._sch = sch; dk.setAttribute('style', disc(sch)); setHTML(dk, emb(sch, 34)); }
			var rec = m.recover != null ? m.recover : 1;
			box.classList.toggle('recover', rec < 1);
			$('spellRing').style.background = rec < 1 ? 'conic-gradient(#9ccbf2 ' + Math.round(rec * 360) + 'deg, rgba(0,0,0,.6) 0)' : 'none';
			var pips = '';
			for (var i = 0; i < (m.slots || 0); i++) pips += (i ? ' ' : '') + (i === m.slot ? '<b>' + ROMAN[i] + '</b>' : ROMAN[i]);
			setHTML($('spellPips'), m.slots > 1 ? pips : '');
			box.title = d.name + ' \u00b7 ' + m.cost + ' mana';
		}
		var mk = $('spellMark'), mm = m.mark;
		mk.classList.toggle('hidden', !mm);
		if (mm) {
			mk.className = mm.k;
			if (mm.k !== 'self') { mk.style.left = (mm.x * window.innerWidth) + 'px'; mk.style.top = (mm.y * window.innerHeight) + 'px'; }
			else { mk.style.left = ''; mk.style.top = ''; }
		}
		var nm = $('spellName');
		nm.classList.toggle('hidden', !m.flash);
		if (m.flash) setHTML(nm, esc(m.flash));
		var mc = $('manaCost');
		if (d && h.mpm > 0) {
			var cost = m.cost || 0, full = 314, have = Math.max(0, h.mpv), short = cost > have;
			var top = Math.min(full, have / h.mpm * full), band = Math.min(top, cost / h.mpm * full);
			mc.classList.remove('hidden');
			mc.classList.toggle('short', short);
			mc.style.height = Math.max(2, short ? top : band) + 'px';
			mc.style.bottom = (111 + (short ? 0 : top - band)) + 'px';
		} else mc.classList.add('hidden');
		var q = $('quickBook');
		q.classList.toggle('hidden', !m.quick);
		if (m.quick) {
			var row = '', sel = m.quick.pages[m.quick.sel], sd = sel && sel.id ? sdef(sel.id) : null;
			m.quick.pages.forEach(function (p, i) {
				var pd = p.id ? sdef(p.id) : null;
				row += pd ? '<div class="qp' + (p.locked ? ' locked' : '') + (i === m.quick.sel ? ' sel' : '') + '" style="' + disc(pd.schoolName) + '">' + emb(pd.schoolName, 26) + '</div>'
					: '<div class="qp empty' + (i === m.quick.sel ? ' sel' : '') + '"></div>';
			});
			setHTML(q, '<div class="qrow">' + row + '</div><div class="qn">' + (sd ? esc(sd.name) + (sel.locked ? ' \u00b7 needs ' + RANK4[sd.rank] + ' ' + sd.schoolName : ' \u00b7 ' + sd.mana + ' mana') : 'Empty page') +
				'</div><div class="qh">wheel to choose \u00b7 let go of B to ready it</div>');
		}
		var g = $('beltGroup');
		g.classList.toggle('hidden', !m.group || S.open);
		if (m.group && !S.open) {
			var gh = '';
			m.group.items.forEach(function (it, i) {
				var gd = sdef(it.id);
				gh += '<div class="gi' + (i === m.group.sel ? ' on' : '') + (it.c ? '' : ' none') + '"><i style="' + sealCss(gd ? gd.schoolName : '') + '"></i>' + esc(gd ? gd.name : it.id) + '<span>' + it.c + '</span></div>';
			});
			setHTML(g, gh);
			g.style.left = ($('belt').offsetLeft + BELT_X0 + m.group.slot * BELT_DX - 70) + 'px';
		}
	}

	// ---- the spell book (Spells tab) ----
	function bookPages() { return S.book && S.book.shown ? S.book.pages : []; }
	// The pages this spread shows: 8 a spread; with a school ribbon chosen, that school's pages and one empty page.
	function bookView() {
		var pages = bookPages(), idx = [];
		for (var i = 0; i < pages.length; i++) {
			var d = pages[i].id ? sdef(pages[i].id) : null;
			if (!S.bkSchool || (d && d.schoolName === S.bkSchool)) idx.push(i);
		}
		if (S.bkSchool) { for (var j = 0; j < pages.length; j++) if (!pages[j].id) { idx.push(j); break; } }
		var spreads = Math.max(1, Math.ceil(idx.length / 8));
		if (S.bkSpread >= spreads) S.bkSpread = spreads - 1;
		return { idx: idx.slice(S.bkSpread * 8, S.bkSpread * 8 + 8), spreads: spreads };
	}
	function plateHtml(i) {
		var p = bookPages()[i], d = p && p.id ? sdef(p.id) : null, held = heldItem();
		if (!d) {
			var drop = !!(held && held.sch) && S.bkHover === i;
			return '<div class="bk-plate ' + (drop ? 'drop' : 'empty') + '" data-page="' + i + '"><div class="bk-med"></div><div class="bk-name">' + (drop ? 'Bind it here' : 'Empty page') + '</div></div>';
		}
		var act = p.active ? '<div class="bk-act">' + ROMAN[p.active - 1] + '</div>' : '';
		var lift = S.pageDrag && S.pageDrag.page === i && S.pageDrag.moved;
		return '<div class="bk-plate' + (p.locked ? ' locked' : '') + (lift ? ' lift' : '') + '" data-page="' + i + '">' + act + '<div class="bk-med" style="' + disc(d.schoolName) + '">' + emb(d.schoolName, 52) + '</div>' +
			'<div class="bk-name">' + esc(d.name) + '</div><div class="bk-info">Mana ' + d.mana + ' \u00b7 ' + RANK4[d.rank] + '</div></div>';
	}
	function renderBook() {
		var bk = $('book'), show = S.open && S.tab === 'spells';
		bk.classList.toggle('hidden', !show);
		if (!show) { $('bkCard').classList.add('hidden'); return; }
		var b = S.book, worn = !!(b && b.shown && S.sdefs);
		$('bkEmpty').classList.toggle('hidden', worn);
		if (!worn) {
			setHTML($('bkHeadL'), ''); setHTML($('bkHeadR'), ''); setHTML($('bkPlatesL'), ''); setHTML($('bkPlatesR'), ''); setHTML($('bkRibbons'), '');
			$('bkBack').classList.add('hidden'); $('bkNext').classList.add('hidden'); $('bkCard').classList.add('hidden');
			return;
		}
		var v = bookView(), left = v.idx.slice(0, 4), right = v.idx.slice(4, 8);
		var used = 0; b.pages.forEach(function (p) { if (p.id) used++; });
		var headL = S.bkSchool
			? '<div class="bk-title" style="color:' + SCH[S.bkSchool][0] + '">' + S.bkSchool + '</div><div class="bk-sub">the pages of this school in your book</div><div class="bk-rule"></div>'
			: '<div class="bk-title">' + esc(b.title) + '</div><div class="bk-sub">' + b.cap + ' pages, ' + used + ' written \u00b7 ' +
				(b.viewing ? 'not worn: put it in the Book slot to cast from it' : b.slots + ' can be active') + '</div><div class="bk-rule"></div>';
		var headR = '<div style="height:42px"></div><div class="bk-sub">' + (v.spreads > 1 ? 'pages ' + (S.bkSpread * 8 + 5) + ' to ' + (S.bkSpread * 8 + 8) : b.viewing ? 'drop scrolls on empty pages' : 'click a page to make it active') + '</div><div class="bk-rule"></div>';
		setHTML($('bkHeadL'), headL); setHTML($('bkHeadR'), headR);
		setHTML($('bkPlatesL'), left.map(plateHtml).join(''));
		setHTML($('bkPlatesR'), right.map(plateHtml).join(''));
		$('bkBack').classList.toggle('hidden', S.bkSpread <= 0);
		$('bkNext').classList.toggle('hidden', S.bkSpread >= v.spreads - 1);
		var have = {};
		b.pages.forEach(function (p) { var d = p.id ? sdef(p.id) : null; if (d) have[d.schoolName] = 1; });
		var rib = '';
		SCH_ORDER.forEach(function (sn) {
			var c = SCH[sn];
			rib += '<div class="bk-rib' + (S.bkSchool === sn ? ' on' : have[sn] ? '' : ' off') + '" data-bk="school:' + sn + '" title="' + sn + '" style="background:linear-gradient(90deg,' + c[0] + ',' + c[1] + ' 140%)">' + emb(sn, 24) + '</div>';
		});
		setHTML($('bkRibbons'), rib);
		renderBookCard();
	}
	// The spell card: the only place a spell's details are shown. It opens on the facing leaf.
	function renderBookCard() {
		var card = $('bkCard'), i = S.bkHover, p = i >= 0 ? bookPages()[i] : null, d = p && p.id ? sdef(p.id) : null;
		if (!d || S.pageDrag || heldItem()) { card.classList.add('hidden'); return; }
		var mine = S.book.schools ? S.book.schools[SCH_ORDER.indexOf(d.schoolName)] : null;
		var h = '<div class="t">' + esc(d.name) + '</div><div class="s">' + d.schoolName + ' \u00b7 ' + RANK4[d.rank] + ' page \u00b7 ' + d.mana + ' mana</div><div class="b">' + esc(d.desc) + '</div>';
		h += '<div class="now">Your ' + d.schoolName + ': <b>' + (mine && mine.rank >= 0 ? RANK4[mine.rank] + ' ' + mine.pts : 'untrained') + '</b></div>';
		for (var k = 0; k < 4; k++) if (d.ranks[k]) h += '<div class="rk' + (mine && mine.rank === k ? ' on' : '') + '"><b>' + RANK4[k].toUpperCase() + '</b>' + esc(d.ranks[k]) + '</div>';
		if (p.locked) h += '<div class="no">Needs ' + RANK4[d.rank] + ' ' + d.schoolName + ' to cast.</div>';
		h += '<div class="hint">' + (S.book.viewing ? '' : p.active ? 'Active page ' + ROMAN[p.active - 1] + ' \u00b7 click to set it aside \u00b7 ' : p.locked ? '' : 'Click to make it active \u00b7 ') + 'drag to the pack to take it out</div>';
		setHTML(card, h);
		card.classList.remove('hidden');
		var onLeft = $('bkPlatesL').contains(document.querySelector('#book [data-page="' + i + '"]'));
		card.style.left = (onLeft ? 357 : 38) + 'px';
		card.style.top = '120px';
	}
	function bookMsg(text) {
		var m = $('bkMsg');
		m.textContent = text;
		clearTimeout(S.bkMsgTimer);
		S.bkMsgTimer = setTimeout(function () { m.textContent = ''; }, 3500);
	}
	// A scroll let go over the book: onto the empty page under the pointer, else the first empty page in view.
	function bookDrop(it) {
		var t = document.elementFromPoint(S.mx, S.my), pg = closestData(t, 'page'), pages = bookPages(), target = -1;
		if (pg && !pages[+pg.dataset.page].id) target = +pg.dataset.page;
		if (target < 0) { var v = bookView().idx; for (var i = 0; i < v.length; i++) if (!pages[v[i]].id) { target = v[i]; break; } }
		if (target < 0) for (var j = 0; j < pages.length; j++) if (!pages[j].id) { target = j; break; }
		if (target < 0) { bookMsg('Every page of this book is written.'); return; }
		send('mag|bind|' + String(it.k).split(':')[0] + '|' + target);
	}
	function overBook() { var b = $('book'); if (b.classList.contains('hidden')) return false; var r = b.getBoundingClientRect(); return S.mx >= r.left && S.mx <= r.right + 60 && S.my >= r.top && S.my <= r.bottom; }
	function bookDown(t, button) {
		if (button !== 0) return false;
		var c = closestData(t, 'bk');
		if (c) {
			var a = c.dataset.bk;
			if (a === 'next') S.bkSpread++;
			else if (a === 'back') S.bkSpread = Math.max(0, S.bkSpread - 1);
			else if (a.indexOf('school:') === 0) { var sn = a.slice(7); S.bkSchool = S.bkSchool === sn ? '' : sn; S.bkSpread = 0; }
			renderBook();
			return true;
		}
		var pg = closestData(t, 'page');
		if (pg && bookPages()[+pg.dataset.page].id) { S.pageDrag = { page: +pg.dataset.page, x: S.mx, y: S.my, moved: false }; return true; }
		return overBook();
	}
	function bookUp() {
		var d = S.pageDrag; if (!d) return false;
		S.pageDrag = null;
		$('pageGhost').classList.add('hidden');
		if (!d.moved) { if (S.book && S.book.viewing) bookMsg('Wear this book to make its pages active.'); else send('mag|active|' + d.page); }
		else if (!overBook()) send('mag|unbind|' + d.page);
		renderBook();
		return true;
	}
	function bookMove() {
		var t = document.elementFromPoint(S.mx, S.my), pg = closestData(t, 'page'), i = pg ? +pg.dataset.page : -1;
		var d = S.pageDrag;
		if (d) {
			if (!d.moved && Math.abs(S.mx - d.x) + Math.abs(S.my - d.y) > 8) { d.moved = true; renderBook(); }
			var gh = $('pageGhost'), pd = sdef(bookPages()[d.page].id);
			if (d.moved && pd) {
				if (gh._sch !== pd.schoolName) { gh._sch = pd.schoolName; gh.setAttribute('style', disc(pd.schoolName)); setHTML(gh, emb(pd.schoolName, 36)); }
				gh.style.left = (S.mx - 30) + 'px'; gh.style.top = (S.my - 30) + 'px';
				gh.classList.remove('hidden');
			}
		}
		if (i !== S.bkHover) { S.bkHover = i; renderBook(); }
	}

	// ---------------- HUD ----------------
	function setVial(cls, frac, full) {
		var f = document.querySelectorAll('.vbox .' + cls);
		for (var i = 0; i < f.length; i++) f[i].style.height = Math.round(Math.max(0, Math.min(1, frac)) * full) + 'px';
	}
	function setIcon(img, src) { if (src) { if (img.getAttribute('src') !== src) img.setAttribute('src', src); img.style.display = ''; } else { img.removeAttribute('src'); img.style.display = 'none'; } }

	function renderBelt(belt) {
		var box = $('beltSlots');
		if (!box.children.length) {
			for (var i = 0; i < 9; i++) {
				var s = el('div', 'bslot', box); s.style.left = (BELT_X0 + i * BELT_DX) + 'px'; s.dataset.belt = i;
				el('img', '', s); el('span', 'c', s);  // the belt art carries the 1-9 numbers
				el('i', 'seal hidden', s); el('span', 'grp', s);  // a scroll's wax seal; how many kinds share the slot
			}
		}
		for (var j = 0; j < 9; j++) {
			var slot = box.children[j], b = belt && belt[j], img = slot.querySelector('img'), c = slot.querySelector('.c');
			slot.classList.toggle('empty', !!b && !b.c);
			slot.classList.toggle('worn', !!(b && b.worn));
			if (b && b.ic) { img.src = b.ic; img.style.display = ''; } else if (!b) { img.removeAttribute('src'); img.style.display = 'none'; }
			c.textContent = b && b.c > 1 ? b.c : '';
			slot.title = b && b.n ? b.n : '';
			var seal = slot.querySelector('.seal'), grp = slot.querySelector('.grp');
			seal.classList.toggle('hidden', !(b && b.sch));
			if (b && b.sch) seal.setAttribute('style', sealCss(b.sch));
			grp.textContent = b && b.more && b.more.length ? '+' + b.more.length : '';
			if (b && b.more && b.more.length) slot.title += ' (+ ' + b.more.map(function (x) { return x.n; }).join(', ') + ')';
		}
	}

	function renderHud(h) {
		S.hud = h;
		setVial('life', h.hp / 1000, 314);
		setVial('adrenaline', h.sp / 1000, 251);
		setVial('mana', h.mp / 1000, 314);
		$('hpNum').textContent = h.hpm ? h.hpv + ' / ' + h.hpm : '';
		$('mpNum').textContent = h.mpm ? h.mpv + ' / ' + h.mpm : '';
		setIcon($('weaponIcon'), h.eq && h.eq.weapon);
		renderMagicHud(h);
		var p = $('prompt');
		if (h.prompt && !S.open) {
			p.querySelector('.key').textContent = h.prompt.key;
			p.querySelector('.verb').textContent = h.prompt.verb;
			p.querySelector('.name').textContent = h.prompt.name;
			p.classList.remove('hidden');
		} else p.classList.add('hidden');
		var e = $('enemy');
		if (h.enemy) {
			e.querySelector('.name').textContent = h.enemy.name;
			e.querySelector('.fill').style.width = (h.enemy.pct / 1000 * 360) + 'px';
			// Identify Monster: health at Normal, level at Expert, resistances at Grandmaster.
			var info = [];
			if (h.enemy.hpm) info.push(h.enemy.hpv + ' / ' + h.enemy.hpm);
			if (h.enemy.lvl) info.push('Level ' + h.enemy.lvl);
			if (h.enemy.res) info.push(h.enemy.res);
			e.querySelector('.info').textContent = info.join(' \u00b7 ');
			e.classList.remove('hidden');
		} else e.classList.add('hidden');
		$('overPlate').classList.toggle('hidden', !h.over);
		if (!S.open) renderBelt(h.belt);
		renderChar();
	}

	// ---------------- inventory ----------------
	function heldItem() { return S.inv && S.inv.held && S.inv.held.length ? S.inv.held[0] : null; }

	function setXp(box, ch) {
		var f = box.querySelector('.fill'), t = box.querySelector('.txt');
		if (!ch || !ch.xpMax) { f.style.width = '0'; t.textContent = ''; return; }
		f.style.width = (Math.max(0, Math.min(1, ch.xp / ch.xpMax)) * 100) + '%';
		t.textContent = fmt(ch.xp) + ' / ' + fmt(ch.xpMax);
	}
	function pct(v) { return v == null ? '-' : v + '%'; }

	// The character strip on the Pack tab (level, experience, the badge). The game owns the numbers (HUD feed: ch).
	function renderChar() {
		var h = S.hud, ch = h && h.ch, st = S.inv;
		var create = !!(ch && ch.create);
		var lvl = ch && !create ? ch.lvl : 0;
		$('plevelText').textContent = create ? 'New character' : lvl ? 'Level ' + lvl : '';
		setXp($('xp'), create ? null : ch);
		var pts = ch && !create ? ch.pts || 0 : 0, waiting = !!(ch && ch.up);
		var badge = $('lvlup');
		badge.classList.toggle('hidden', !(create || pts > 0 || waiting));
		badge.textContent = create ? '!' : pts > 0 ? '+' + pts : '+';
		badge.title = create ? 'Create your character' : (waiting ? 'A level is ready: train at a guild hall. ' : '') + (pts > 0 ? pts + ' point' + (pts > 1 ? 's' : '') + ' to spend. ' : '') + 'Open Character';
		if (S.tab === 'char') renderCharPage();
	}

	// ---------------- Character tab ----------------
	var RANKS = ['Normal', 'Expert', 'Master', 'Grandmaster'];
	function skDef(i) { return S.cdefs.skills[i]; }
	function skIdx(id) { var l = S.cdefs.skills; for (var i = 0; i < l.length; i++) if (l[i].id === id) return i; return -1; }
	function icoHtml(d, on, cls) {
		if (d.icon) return '<img class="' + (cls || 'ic') + '" src="../art/skills/' + d.icon + (on ? '_on' : '_off') + '.png" alt="">';
		return '<span class="sock">' + esc(d.name.charAt(0)) + '</span>';
	}
	function classById(id) { var l = S.cdefs ? S.cdefs.classes : []; for (var i = 0; i < l.length; i++) if (l[i].id === id) return l[i]; return null; }
	function bonusOf(v) { var b = S.cdefs.bonus; return v < 0 ? -6 : v >= b.length ? b[b.length - 1] : b[v]; }
	function signed(n) { return (n > 0 ? '+' : n < 0 ? '−' : '+') + Math.abs(n); }

	function renderCharPage() {
		if (!S.cdefs) return;
		var created = !!(S.cst && S.cst.created), creating = !!(S.cst && !created);
		$('cCreate').classList.toggle('hidden', !creating);
		$('cSheet').classList.toggle('hidden', !created);
		$('crArt').classList.toggle('hidden', !(creating && S.tab === 'char'));
		if (created) renderSheet(); else if (creating) renderCreate();
		updateCard();
	}

	function renderSheet() {
		var c = S.cst, d = S.cdefs;
		$('cName').textContent = S.inv && S.inv.pname || '';
		$('cClassLevel').textContent = c.clsName + ' · Level ' + c.level;
		var span = Math.max(1, c.xpNext - c.xpPrev), into = Math.max(0, Math.min(1, (c.xp - c.xpPrev) / span));
		$('cxp').querySelector('.fill').style.width = (into * 100) + '%';
		$('cxp').querySelector('.txt').textContent = fmt(c.xp) + ' / ' + fmt(c.xpNext) + ' experience';
		var ready = $('cReady');
		ready.classList.toggle('hidden', !c.ready);
		if (c.ready) ready.innerHTML = '<b>LEVEL ' + (c.level + 1) + ' READY</b><span>' + (c.hall ? (c.hall.canTrain ? 'Train here' : esc(c.hall.name) + ' trains to ' + c.hall.cap) : 'Train at a guild hall') + '</span>';
		$('cPtsN').textContent = c.pts;
		$('cPts').classList.toggle('some', c.pts > 0);
		var hall = $('cHall');
		hall.classList.toggle('hidden', !c.hall);
		if (c.hall) {
			$('cHallName').textContent = c.hall.name;
			$('cHallInfo').textContent = 'Trains to level ' + c.hall.cap + ' · you carry ' + fmt(c.gold) + ' gold · right-click a marked skill to learn';
			var tb = $('cTrain');
			tb.classList.toggle('hidden', !c.ready);
			tb.classList.toggle('off', !c.hall.canTrain || c.gold < c.hall.cost);
			tb.textContent = 'Train to level ' + (c.level + 1) + ' · ' + fmt(c.hall.cost) + ' gold';
		}
		var ah = '', world = false;
		for (var a = 0; a < c.attrs.length; a++) {
			var at = c.attrs[a], cls = at.bonus > 0 ? 'up' : at.bonus < 0 ? 'down' : '';
			if (at.world) world = true;
			ah += '<div class="aplate' + (at.world ? ' world' : '') + '" data-tip="attr:' + a + '"' + (at.world ? ' title="' + (at.world > 0 ? 'Raised' : 'Lowered') + ' by the world: ' + signed(at.world) + '"' : '') + '><span class="an">' + esc(d.attrs[a].name) + '</span><span class="av">' + at.val + '</span><span class="ab ' + cls + '">' + signed(at.bonus) + '</span></div>';
		}
		setHTML($('cAttrs'), ah);
		$('cAttrNote').classList.toggle('hidden', !world);
		var v = c.vit || {};
		setHTML($('cVitals'), '<div class="row"><span>Health</span><b>' + v.hp + ' / ' + v.hpm + '</b></div><div class="row"><span>Mana</span><b>' + v.mp + ' / ' + v.mpm + '</b></div><div class="row"><span>Stamina</span><b>' + v.st + ' / ' + v.stm + '</b></div><div class="row"><span>Armour</span><b>' + v.ar + '</b></div>');
		var r = c.res || {}, rn = [['Fire', 'fire'], ['Frost', 'frost'], ['Shock', 'shock'], ['Magic', 'magic'], ['Poison', 'poison'], ['Disease', 'disease']], rh = '';
		rn.forEach(function (p) { rh += '<div class="row"><span>' + p[0] + '</span><b>' + (r[p[1]] || 0) + '%</b></div>'; });
		setHTML($('cRes'), rh);
		var lists = { weapons: '', armour: '', magic: '', other: '' };
		for (var i = 0; i < d.skills.length; i++) lists[d.skills[i].group] += skRow(i);
		setHTML($('skWeapons'), lists.weapons); setHTML($('skArmour'), lists.armour);
		setHTML($('skOther'), lists.other); setHTML($('skMagic'), lists.magic);
	}

	// What this hall could do for the skill right now: 'learn', 'rank' or '' (only offers the player can take: a rank
	// whose skill value is not there yet is not offered).
	function hallOffer(i) {
		var c = S.cst, sk = c.skills[i];
		if (!c.hall || sk.c < 0) return '';
		var t = c.hall.teach[i];
		if (sk.v <= 0) return t >= 0 ? 'learn' : '';
		var next = sk.r + 1;
		return next <= 3 && next <= sk.c && t >= next && sk.v >= S.cdefs.needs[next] ? 'rank' : '';
	}

	function skRow(i) {
		var d = skDef(i), sk = S.cst.skills[i], learned = sk.v > 0, barred = sk.c < 0;
		var cls = 'sk' + (learned ? '' : barred ? ' barred' : ' untrained') + (hallOffer(i) ? ' teach' : '') + (S.skHover === d.id ? ' sel' : '');
		var pips = '';
		for (var k = 0; k < 4; k++) pips += '<i class="pip' + (learned && k <= sk.r ? ' on' + (k === 3 ? ' gm' : '') : k <= sk.c ? ' can' : '') + '"></i>';
		var cost = sk.v + 1;
		var raise = learned ? '<span class="raise' + (S.cst.pts < cost ? ' off' : '') + '" data-act="raise" data-skill="' + d.id + '">+' + cost + '</span>' : '<span class="raise none"></span>';
		return '<div class="' + cls + '" data-skill="' + d.id + '" data-tip="skill:' + d.id + '">' + icoHtml(d, learned) + '<span class="nm">' + esc(d.name) + '</span><span class="pips">' + pips + '</span><span class="val">' + (learned ? sk.v : '') + '</span>' + raise + '</div>';
	}

	// A skill's state for its card: on the sheet the character's; on the creation page what the chosen class would have.
	function skillCtx(i) {
		if (S.cst && S.cst.created) return S.cst.skills[i];
		var cl = classById(S.cc.cls), id = skDef(i).id;
		var have = !!(cl && (cl.start.indexOf(id) >= 0 || S.cc.picks.indexOf(id) >= 0));
		return { v: have ? 1 : 0, r: have ? 0 : -1, c: cl ? cl.ceil[i] : -1, now: '' };
	}
	function skillCardHtml(i) {
		var d = skDef(i), sk = skillCtx(i), learned = sk.v > 0, created = !!(S.cst && S.cst.created);
		var sub = learned ? 'Skill ' + sk.v + ' \u00b7 ' + RANKS[sk.r] : sk.c < 0 ? (created ? 'Your class cannot learn this' : 'This class cannot learn this') : 'Untrained';
		if (sk.c >= 0) sub += ' \u00b7 up to ' + RANKS[sk.c];
		var h = '<div class="st-head">' + icoHtml(d, learned, '') + '<div><div class="st-name">' + esc(d.name) + '</div><div class="st-sub">' + sub + '</div></div></div>';
		h += '<div class="st-desc">' + esc(d.desc || '') + '</div>';
		if (sk.now) h += '<div class="st-now">Now: <b>' + esc(sk.now) + '</b></div>';
		for (var k = 0; k < 4; k++) {
			var done = learned && k <= sk.r, never = k > sk.c;
			h += '<div class="st-rank' + (done ? ' done' : '') + (never ? ' never' : '') + (k === 3 ? ' gm' : '') + '"><div class="st-mark"><i></i></div><div><span class="st-rn">' + RANKS[k] + '</span>' + (d.live[k] ? '' : '<span class="st-later">later</span>') + '<br><span class="st-eff">' + esc(d.eff[k]) + '</span></div></div>';
		}
		if (sk.c < 0) {
			var who = [];
			S.cdefs.classes.forEach(function (cl) { if (cl.ceil[i] >= 0) who.push(cl.name + ' (' + RANKS[cl.ceil[i]] + ')'); });
			h += '<div class="st-act no">' + (who.length ? 'Taught to: ' + esc(who.join(', ')) : 'No class learns this yet') + '</div>';
		} else if (created) {
			var off = hallOffer(i), gold = S.cdefs.gold;
			if (off === 'learn') h += '<div class="st-act">Right-click to learn it here \u00b7 ' + fmt(gold[0]) + ' gold</div>';
			else if (off === 'rank') h += '<div class="st-act">Right-click to learn ' + RANKS[sk.r + 1] + ' here \u00b7 ' + fmt(gold[sk.r + 1]) + ' gold</div>';
		}
		return h;
	}
	// An attribute's card: what it does (the game's own words and numbers), and what this value gives.
	function attrCardHtml(a) {
		var d = S.cdefs.attrs[a], val = S.cst && S.cst.created ? S.cst.attrs[a].val : ccVals()[a], b = bonusOf(val);
		var h = '<div class="st-name">' + esc(d.name) + '</div><div class="ic-q">' + esc(d.quip || '') + '</div><div class="ic-b">' + esc(d.desc || '') + '</div>';
		h += '<div class="st-now">' + esc(d.name) + ' ' + val + ' gives a bonus of <b>' + signed(b) + '</b>. The bonus is ' + esc(S.cdefs.bonusSteps || '') + '.</div>';
		if (!(S.cst && S.cst.created)) h += '<div class="st-act no">From ' + d.min + ' to ' + d.max + ' here. After that only the world changes it.</div>';
		return h;
	}
	function classCardHtml(id) {
		var cl = classById(id); if (!cl) return '';
		var gm = [];
		for (var i = 0; i < cl.ceil.length; i++) if (cl.ceil[i] === 3) gm.push(skDef(i).name);
		var h = '<div class="st-name">' + esc(cl.name) + '</div><div class="ic-q">' + esc(cl.epithet || '') + '</div>';
		h += '<div class="ic-b">' + fmt(Math.round(cl.hpLvl)) + ' health a level' + (cl.manaStat ? ', ' + fmt(Math.round(cl.spLvl)) + ' mana a level from ' + esc(cl.manaStat) : ', no mana') + '.</div>';
		if (gm.length) h += '<div class="st-now">Grandmaster in: <b>' + esc(gm.join(', ')) + '</b></div>';
		if (id !== S.cc.cls) h += '<div class="st-act">Click to choose</div>';
		return h;
	}
	function cardHtml(key) {
		var p = key.split(':');
		if (p[0] === 'skill') { var i = skIdx(p[1]); return i >= 0 ? skillCardHtml(i) : ''; }
		if (p[0] === 'attr') return attrCardHtml(+p[1]);
		if (p[0] === 'class') return classCardHtml(p[1]);
		if (p[0] === 'points') return '<div class="st-name">Attribute points</div><div class="ic-b">Spend all ' + S.cdefs.budget + ' before you begin. Each attribute can go 2 below where it starts and up to 25. There is no changing them later, except by what you find in the world.</div>';
		return '';
	}
	// One card for every hover on the Character tab: beside the panel when the thing is in the panel, above it when it
	// is on the line-up (the class medallions).
	function updateCard() {
		var tip = $('skillTip');
		var ok = S.open && S.tab === 'char' && S.cdefs && S.cst && S.tip;
		var el = ok ? tipAnchor() : null;
		var html = el ? cardHtml(S.tip) : '';
		if (!html) { tip.classList.add('hidden'); return; }
		setHTML($('skillTipBody'), html);
		tip.classList.remove('hidden');
		var r = el.getBoundingClientRect(), pr = $('panel').getBoundingClientRect(), W = window.innerWidth, H = window.innerHeight, g = 12, m = 8;
		var tw = tip.offsetWidth, th = tip.offsetHeight;
		if (r.left >= pr.left) clampTo(tip, pr.left - g - tw, r.top + r.height / 2 - th / 2, W, H, m);
		else clampTo(tip, r.left + r.width / 2 - tw / 2, r.top - g - th, W, H, m);
	}
	function updateSkillTip() { updateCard(); }
	// The card's anchor is the element under the pointer. A name lookup can find a hidden copy (the sheet keeps its
	// rows while creation shows, the same skill sits in two lists) and a hidden element measures 0,0: the card then
	// lands in the top-left corner. After a redraw the old element is gone, so the pointer is asked again.
	function tipAnchor() {
		var e = S.tipEl;
		if (!e || !document.body.contains(e)) e = S.tipEl = closestData(document.elementFromPoint(S.mx, S.my), 'tip');
		if (!e || e.dataset.tip !== S.tip) return null;
		var r = e.getBoundingClientRect();
		return r.width > 0 && r.height > 0 ? e : null;
	}

	// ---- character creation ----
	function ccVals() {
		if (!S.cc.vals) S.cc.vals = S.cdefs.attrs.map(function (a) { return a.start; });
		return S.cc.vals;
	}
	function ccLeft() {
		var v = ccVals(), used = 0;
		for (var i = 0; i < v.length; i++) used += v[i] - S.cdefs.attrs[i].start;
		return S.cdefs.budget - used;
	}
	// The steps a new character goes through. Today only the calling; name, gender, race and origin come before it later.
	var CREATE_STEPS = [{ id: 'calling', name: 'Calling' }];
	function ccClass() {
		var cl = classById(S.cc.cls);
		if (!cl && S.cdefs && S.cdefs.classes.length) { cl = S.cdefs.classes[0]; S.cc.cls = cl.id; }
		return cl;
	}
	function heroSrc(cl, n) { return '../art/classes/' + cl.id + '/' + n + '.png'; }
	// The line-up: the front hero in the middle, the other two behind and to the sides. Each picture is fitted into its
	// box (height and width), so a wide hero never hides the two behind him.
	var LINEUP = [{ id: 'crF', cx: 365, top: 56, h: 600, w: 430 }, { id: 'crL', cx: 160, top: 92, h: 500, w: 330 }, { id: 'crR', cx: 575, top: 104, h: 480, w: 330 }];
	function fitHero(img, p) {
		var nw = img.naturalWidth, nh = img.naturalHeight;
		var h = nw && nh ? Math.min(p.h, p.w * nh / nw) : p.h;
		img.style.height = Math.round(h) + 'px';
		img.style.top = Math.round(p.top + (p.h - h) * 0.6) + 'px';
		img.style.left = p.cx + 'px';
		img.style.transform = 'translateX(-50%)';
	}
	function renderLineup(cl) {
		var names = cl.lineup || [];
		LINEUP.forEach(function (p, i) {
			var img = $(p.id), n = names[i];
			img.classList.toggle('hidden', !n);
			if (!n) return;
			var src = heroSrc(cl, n);
			img.onload = function () { fitHero(img, p); };
			if (img.getAttribute('src') !== src) img.setAttribute('src', src);
			fitHero(img, p);
		});
	}
	function renderCreate() {
		var d = S.cdefs, cl = ccClass();
		if (!cl) { $('crWhy').textContent = 'No classes found (AshanCore_Classes.ini).'; return; }
		// left: the line-up, the name, the medallions
		renderLineup(cl);
		$('crName').textContent = cl.name; $('crEpithet').textContent = cl.epithet || ''; $('crDesc').textContent = cl.desc || '';
		var mh = '<span class="crArrow" data-act="prevclass">\u2039</span>';
		d.classes.forEach(function (c) {
			mh += '<div class="crMed' + (c.id === cl.id ? ' on' : '') + '" data-cc-class="' + c.id + '" data-tip="class:' + c.id + '"><div class="ring">' +
				(c.emblem ? '<img src="../art/skills/' + c.emblem + '_on.png" alt="">' : '') + '</div><span>' + esc(c.name) + '</span></div>';
		});
		setHTML($('crClasses'), mh + '<span class="crArrow" data-act="nextclass">\u203a</span>');
		// right: steps, numbers, Grandmaster list, attributes, skills
		setHTML($('crSteps'), CREATE_STEPS.map(function (st, i) { return '<span class="' + (st.id === 'calling' ? 'on' : '') + '">' + (i + 1) + ' \u00b7 ' + esc(st.name) + '</span>'; }).join(''));
		// The numbers come from the plugin (one owner for the formulas). The last answer stays on screen until the next
		// one lands a frame later, so they never blank out between clicks.
		var pv = S.cc.preview, dash = '\u2013', pkey = cl.id + '|' + ccVals().join(',');
		if (S.cc.asked !== pkey) { S.cc.asked = pkey; send('char|preview|' + pkey); }
		var start = cl.start.map(function (id) { return skDef(skIdx(id)).name; }).join(', ');
		setHTML($('crNums'),
			'<div><div class="lbl">Health</div><div class="big hp">' + (pv ? fmt(pv.hp) : dash) + '</div><div class="sub">' + (pv ? '+' + fmt(Math.round(pv.hpLvl)) + ' a level' : '') + '</div></div>' +
			'<div><div class="lbl">Mana</div><div class="big mp">' + (cl.manaStat ? (pv ? fmt(pv.mp) : dash) : 'None') + '</div><div class="sub">' + (cl.manaStat && pv ? '+' + fmt(Math.round(pv.mpLvl)) + ' a level, from ' + esc(cl.manaStat) : '') + '</div></div>' +
			'<div><div class="lbl">Stamina</div><div class="big st">' + (pv ? fmt(pv.st) : dash) + '</div><div class="sub">' + (pv ? '+' + fmt(Math.round(pv.stLvl)) + ' a level' : '') + '</div></div>' +
			'<div><div class="lbl">Starts with</div><div style="font-size:16px;margin-top:5px">' + esc(start) + '</div></div>');
		var gm = '';
		for (var i = 0; i < cl.ceil.length; i++) if (cl.ceil[i] === 3) gm += '<span class="gmchip" data-tip="skill:' + skDef(i).id + '">' + esc(skDef(i).name) + '</span>';
		setHTML($('crGM'), '<span class="crLbl">Can reach Grandmaster in</span><div class="chips">' + gm + '</div>');
		var v = ccVals(), left = ccLeft(), ah = '';
		for (var k = 0; k < d.attrs.length; k++) {
			var at = d.attrs[k], b = bonusOf(v[k]), pctv = Math.max(0, Math.min(1, (v[k] - at.min) / Math.max(1, at.max - at.min)));
			ah += '<div class="crAttr" data-tip="attr:' + k + '"><span class="an">' + esc(at.name) + '</span><span class="bar"><i style="width:' + (pctv * 100).toFixed(0) + '%"></i></span>' +
				'<span class="av">' + v[k] + '</span><span class="ab ' + (b > 0 ? 'up' : b < 0 ? 'down' : '') + '">' + signed(b) + '</span>' +
				'<span class="pmb' + (v[k] > at.min ? '' : ' off') + '" data-cc-attr="' + k + '" data-d="-1">\u2212</span><span class="pmb' + (v[k] < at.max && left > 0 ? '' : ' off') + '" data-cc-attr="' + k + '" data-d="1">+</span></div>';
		}
		setHTML($('crAttrs'), ah);
		$('crLeft').textContent = left;
		$('crSeal').classList.toggle('done', left === 0);
		var sh = '';
		cl.start.forEach(function (id) { var x = skIdx(id); sh += '<span class="ccsk fixed" data-tip="skill:' + id + '">' + icoHtml(skDef(x), true, '') + esc(skDef(x).name) + '</span>'; });
		for (var j = 0; j < d.skills.length; j++) {
			if (cl.ceil[j] < 0 || cl.start.indexOf(d.skills[j].id) >= 0) continue;
			var on = S.cc.picks.indexOf(d.skills[j].id) >= 0;
			sh += '<span class="ccsk' + (on ? ' on' : '') + '" data-cc-skill="' + d.skills[j].id + '" data-tip="skill:' + d.skills[j].id + '">' + icoHtml(d.skills[j], on, '') + esc(d.skills[j].name) + '</span>';
		}
		setHTML($('crSkills'), sh);
		$('crSkillHead').textContent = 'Two more skills \u00b7 ' + S.cc.picks.length + ' of ' + d.extraSkills;
		var need = d.extraSkills - S.cc.picks.length;
		var why = left !== 0 ? 'Spend all ' + d.budget + ' points (' + left + ' left).' : need > 0 ? 'Choose ' + need + ' more skill' + (need === 1 ? '' : 's') + '.' : '';
		$('crWhy').textContent = why || 'Ready.';
		$('crBegin').classList.toggle('off', !!why);
	}
	function ccClick(t) {
		var c = closestData(t, 'ccClass'), a = closestData(t, 'ccAttr'), k = closestData(t, 'ccSkill'), act = closestData(t, 'act');
		if (act && (act.dataset.act === 'prevclass' || act.dataset.act === 'nextclass')) {
			var l = S.cdefs.classes, i = 0;
			for (var n = 0; n < l.length; n++) if (l[n].id === S.cc.cls) i = n;
			i = (i + (act.dataset.act === 'nextclass' ? 1 : l.length - 1)) % l.length;
			S.cc.cls = l[i].id; S.cc.picks = [];
		} else if (c) {
			if (S.cc.cls !== c.dataset.ccClass) { S.cc.cls = c.dataset.ccClass; S.cc.picks = []; }
		} else if (a) {
			var i2 = +a.dataset.ccAttr, dlt = +a.dataset.d, v = ccVals(), at = S.cdefs.attrs[i2];
			if (dlt > 0 && v[i2] < at.max && ccLeft() > 0) v[i2]++;
			if (dlt < 0 && v[i2] > at.min) v[i2]--;
		} else if (k) {
			var id = k.dataset.ccSkill, p = S.cc.picks.indexOf(id);
			if (p >= 0) S.cc.picks.splice(p, 1); else if (S.cc.picks.length < S.cdefs.extraSkills) S.cc.picks.push(id);
		} else return false;
		renderCreate();
		updateCard();
		return true;
	}
	function ccSend() {
		if (!ccClass() || ccLeft() !== 0 || S.cc.picks.length !== S.cdefs.extraSkills) return;
		send('char|create|' + S.cc.cls + '|' + ccVals().join(',') + '|' + S.cc.picks.join('|'));
	}

	function charMsg(text, ok) {
		var m = $('cMsg');
		m.textContent = text;
		m.classList.toggle('no', !ok);
		m.classList.remove('hidden');
		clearTimeout(S.msgTimer);
		S.msgTimer = setTimeout(function () { m.classList.add('hidden'); }, 4000);
	}

	// Clicks on the Character tab. Left: raise, train, creation; right-click a marked skill at a hall: learn it or its next rank.
	function charDown(t, button) {
		if (!S.cdefs) return false;
		if (S.cst && !S.cst.created && button === 0) {
			var act = closestData(t, 'act');
			if (act && act.dataset.act === 'create') { ccSend(); return true; }
			return ccClick(t);
		}
		if (!S.cst || !S.cst.created) return false;
		if (button === 0) {
			var b = closestData(t, 'act');
			if (!b) return false;
			if (b.dataset.act === 'raise') send('char|raise|' + b.dataset.skill);
			else if (b.dataset.act === 'train') send('char|train');
			return true;
		}
		if (button === 2) {
			var row = closestData(t, 'skill');
			if (!row) return false;
			var off = hallOffer(skIdx(row.dataset.skill));
			if (off) send('char|' + off + '|' + row.dataset.skill);
			return true;
		}
		return false;
	}

	// ---------------- tabs ----------------
	// Built pages; the others are placeholders in the band. Spells shows the pack with the worn book open beside it.
	var TABS = { pack: 'pagePack', char: 'pageChar', spells: 'pagePack' };
	function packShown() { return S.tab === 'pack' || S.tab === 'spells'; }
	function setTab(t) {
		if (!TABS[t] || heldItem()) return;                // a carried item stays on the Pack page
		S.tab = t;
		// Pages other than Pack hide the vials and the belt: their numbers are on the page, and the page needs the room.
		document.body.classList.toggle('tabfull', TABS[t] !== 'pagePack');
		['pagePack', 'pageChar'].forEach(function (id) { $(id).classList.toggle('hidden', id !== TABS[t]); });
		var tabs = document.querySelectorAll('.tab');
		for (var i = 0; i < tabs.length; i++) tabs[i].classList.toggle('on', tabs[i].dataset.tab === t);
		setHover('');
		updateTooltip(true);
		S.skHover = ''; S.tip = ''; S.tipEl = null;
		if (t === 'char') renderCharPage(); else { $('skillTip').classList.add('hidden'); $('crArt').classList.add('hidden'); }
		S.bkHover = -1; S.pageDrag = null;
		renderBook();
	}

	function itemEl(it, cls) {
		var d = el('div', cls || 'item');
		d.dataset.u = it.u;
		var img = el('img', '', d); img.src = it.ic; img.alt = it.n;
		if (it.c > 1) { var c = el('span', 'c', d); c.textContent = it.c; }
		if (it.q) d.classList.add('quest');
		if (it.sch) el('i', 'seal', d).setAttribute('style', sealCss(it.sch));
		return d;
	}

	function renderGrid(st) {
		var g = $('grid'), ghost = $('ghost'), cells = $('cells');
		g.style.width = (st.w * CW) + 'px';
		g.style.height = (st.h * CH) + 'px';
		if (cells.dataset.size !== st.w + 'x' + st.h) {
			cells.innerHTML = '';
			for (var cy = 0; cy < st.h; cy++) for (var cx = 0; cx < st.w; cx++) {
				var c = el('div', 'cell', cells);
				c.style.left = (cx * CW) + 'px'; c.style.top = (cy * CH) + 'px'; c.style.width = CW + 'px'; c.style.height = CH + 'px';
			}
			cells.dataset.size = st.w + 'x' + st.h;
		}
		var old = g.querySelectorAll('.item');
		for (var i = 0; i < old.length; i++) g.removeChild(old[i]);
		for (var j = 0; j < st.items.length; j++) {
			var it = st.items[j], d = itemEl(it);
			d.style.left = (it.x * CW) + 'px'; d.style.top = (it.y * CH) + 'px';
			d.style.width = (it.w * CW) + 'px'; d.style.height = (it.h * CH) + 'px';
			g.insertBefore(d, ghost);
		}
		$('gold').textContent = fmt(st.gold);
		$('gsize').textContent = st.w + ' × ' + st.h;
	}

	function renderEquip(st) {
		var slots = document.querySelectorAll('.slot');
		for (var i = 0; i < slots.length; i++) {
			var s = slots[i], name = s.dataset.slot, it = st.eq ? st.eq[name] : null;
			s.innerHTML = '';
			s.classList.remove('twohand');
			s.removeAttribute('data-u');
			if (it) {
				var img = el('img', '', s); img.src = it.ic; img.alt = it.n; s.dataset.u = it.u;
				if (it.c > 1) { var c = el('span', 'c', s); c.textContent = it.c; }
			} else if (name === 'off' && st.twoHanded && st.eq && st.eq.main) {
				var g2 = el('img', '', s); g2.src = st.eq.main.ic; s.classList.add('twohand');
			} else if (s.dataset.ghost) {
				var g = el('img', 'ghostimg', s); g.src = s.dataset.ghost;
			}
		}
		var other = $('otherList'); other.innerHTML = '';
		(st.other || []).forEach(function (it) { var d = itemEl(it, 'mini slotmini'); d.title = it.n; other.appendChild(d); });
		$('other').classList.toggle('hidden', !(st.other && st.other.length));
	}

	function renderOverflow(st) {
		var list = $('overflowList'); list.innerHTML = '';
		var extra = (st.held || []).slice(1);
		(st.overflow || []).concat(extra).forEach(function (it) { var d = itemEl(it, 'mini'); d.title = it.n; list.appendChild(d); });
		$('overflow').classList.toggle('hidden', !list.children.length);
	}

	function renderInv(st) {
		S.inv = st;
		S.heldLocal = null;
		$('pname').textContent = st.pname || '';
		renderGrid(st); renderEquip(st); renderOverflow(st); renderBelt(st.belt); renderChar(); renderBook();
		updateHeld(); updateGhost(); updateTooltip();
	}

	// ---------------- pointer ----------------
	function findItem(u) {
		if (!S.inv || !u) return null;
		var lists = [S.inv.items, S.inv.held, S.inv.overflow, S.inv.other || []];
		for (var i = 0; i < lists.length; i++) for (var j = 0; j < lists[i].length; j++) if (lists[i][j].u === u) return lists[i][j];
		if (S.inv.eq) for (var k in S.inv.eq) if (S.inv.eq[k] && S.inv.eq[k].u === u) return S.inv.eq[k];
		return null;
	}
	function closestData(t, key) { while (t && t !== document.body) { if (t.dataset && t.dataset[key] != null) return t; t = t.parentNode; } return null; }

	// Where the held item would go: grid cell (top-left so the item is centred on the cursor) and what it covers.
	function gridTarget(it) {
		var g = $('grid'), r = g.getBoundingClientRect();
		if (S.mx < r.left - CW || S.mx > r.right + CW || S.my < r.top - CH || S.my > r.bottom + CH) return null;
		var x = Math.round((S.mx - r.left) / CW - it.w / 2), y = Math.round((S.my - r.top) / CH - it.h / 2);
		var inside = x >= 0 && y >= 0 && x + it.w <= S.inv.w && y + it.h <= S.inv.h;
		var covered = {};
		S.inv.items.forEach(function (o) { if (x < o.x + o.w && o.x < x + it.w && y < o.y + o.h && o.y < y + it.h) covered[o.u] = 1; });
		var n = Object.keys(covered).length;
		return { x: x, y: y, inside: inside, n: n };
	}

	function updateGhost() {
		var gh = $('ghost'), it = heldItem();
		var t = it && S.open ? gridTarget(it) : null;
		if (!t) { gh.classList.add('hidden'); return; }
		gh.className = !t.inside || t.n > 1 ? 'bad' : t.n === 1 ? 'swap' : 'ok';
		gh.style.left = (Math.max(0, t.x) * CW) + 'px'; gh.style.top = (Math.max(0, t.y) * CH) + 'px';
		gh.style.width = (it.w * CW) + 'px'; gh.style.height = (it.h * CH) + 'px';
		var slots = document.querySelectorAll('.slot');
		for (var i = 0; i < slots.length; i++) slots[i].classList.remove('target', 'bad');
	}

	function updateHeld() {
		var h = $('held'), it = heldItem();
		if (!it || !S.open) { h.classList.add('hidden'); return; }
		var img = h.querySelector('img');
		if (img.getAttribute('src') !== it.ic) img.src = it.ic;
		h.querySelector('.count').textContent = it.c > 1 ? it.c : '';
		h.style.width = (it.w * CW) + 'px'; h.style.height = (it.h * CH) + 'px';
		h.style.left = (S.mx - it.w * CW / 2) + 'px'; h.style.top = (S.my - it.h * CH / 2) + 'px';
		h.classList.remove('hidden');
	}

	// Which worn item a pack item is compared with: the slot it would go to (weapons: the main hand).
	function cmpSlot(it) {
		if (!it || !it.st || it.st === 'use' || it.st === 'other' || it.st === 'belt' || String(it.u).indexOf('eq:') === 0) return null;
		return it.st;
	}
	function delta(d) {
		if (Math.abs(d) < 0.5) return '<span class="d same">same</span>';
		return '<span class="d ' + (d > 0 ? 'up' : 'down') + '">' + (d > 0 ? '+' : '\u2212') + Math.round(Math.abs(d)) + '</span>';
	}

	function tipHtml(it, cmp) {
		var dims = it.w && it.h ? ' · ' + it.w + ' × ' + it.h : '';
		var lines = '<div class="tn">' + esc(it.n) + '</div><div class="tt">' + esc(it.t) + dims + (it.c > 1 ? ' · ' + it.c + ' in this stack' : '') + '</div>';
		var worn = cmp ? cmp.worn : null;
		if (it.dmg != null) lines += '<div class="tl">Damage ' + it.dmg + (worn && worn.dmg != null ? delta(it.dmg - worn.dmg) : '') + '</div>';
		if (it.ar) lines += '<div class="tl">Armour ' + Math.round(it.ar) + (worn ? delta(it.ar - (worn.ar || 0)) : '') + '</div>';
		if (it.ench) lines += '<div class="te">' + esc(it.ench) + '</div>';
		if (cmp && !worn) lines += '<div class="tc">Nothing worn there</div>';
		if (it.spell && sdef(it.spell)) {
			var sd = sdef(it.spell);
			lines += '<div class="te">' + sd.schoolName + ' \u00b7 ' + RANK4[sd.rank] + ' page</div>';
		}
		var readable = it.ty === 'book' || it.ty === 'note' || it.ty === 'spelltome';
		var hint = it.st === 'book' ? 'Right-click to open \u00b7 wear it in the Book slot' : readable ? 'Right-click to read' : it.st === 'use' ? 'Right-click to use' :
			it.st === 'belt' ? 'Bind it into a book, or put it on the belt to read' : it.st ? 'Right-click to equip' : '';
		if (it.q) hint = 'Quest item' + (hint ? ' · ' + hint : '');
		lines += '<div class="th">' + (hint ? hint + ' · ' : '') + 'Value ' + (it.val || 0) + '</div>';
		return lines;
	}

	function fits(x, y, w, h, W, H, m) { return x >= m && x + w <= W - m && y >= m && y + h <= H - m; }
	function clampTo(el, x, y, W, H, m) {
		el.style.left = Math.max(m, Math.min(W - m - el.offsetWidth, x)) + 'px';
		el.style.top = Math.max(m, Math.min(H - m - el.offsetHeight, y)) + 'px';
	}

	// The item box sits beside the hovered item, not the cursor (Diablo 2): left of it first (toward the middle of
	// the screen), then above, below, right. It holds still while the pointer stays on the item. After cmpDelay on
	// one item (or while Shift is held) the worn item's box opens further out, so the hovered item stays nearest.
	function updateTooltip(force) {
		var tip = $('tooltip'), wt = $('tipWorn');
		var it = S.open && packShown() && !heldItem() && T.vis ? findItem(S.hover) : null;
		if (!it) { tip.classList.add('hidden'); wt.classList.add('hidden'); T.key = ''; return; }
		var slot = cmpSlot(it), cmp = slot ? { worn: S.inv.eq ? S.inv.eq[slot] : null } : null;
		var showWorn = !!(cmp && cmp.worn && (S.shift || now() - T.since >= S.cfg.cmpDelay));
		var key = S.hover + '|' + showWorn + '|' + (S.inv.seq || 0);
		if (!force && key === T.key) return;
		T.key = key;
		setHTML($('tipBody'), tipHtml(it, cmp));
		if (showWorn) setHTML($('tipWornBody'), tipHtml(cmp.worn, null));
		tip.classList.remove('hidden');
		wt.classList.toggle('hidden', !showWorn);
		var src = document.querySelector('[data-u="' + S.hover.replace(/"/g, '\\"') + '"]');
		var r = src ? src.getBoundingClientRect() : { left: S.mx, right: S.mx, top: S.my, bottom: S.my, width: 0, height: 0 };
		var W = window.innerWidth, H = window.innerHeight, g = 10, m = 8, tw = tip.offsetWidth, th = tip.offsetHeight;
		var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
		var tries = [[r.left - g - tw, cy - th / 2], [cx - tw / 2, r.top - g - th], [cx - tw / 2, r.bottom + g], [r.right + g, cy - th / 2]];
		var pick = tries[0];
		for (var i = 0; i < tries.length; i++) if (fits(tries[i][0], tries[i][1], tw, th, W, H, m)) { pick = tries[i]; break; }
		clampTo(tip, pick[0], pick[1], W, H, m);
		if (!showWorn) return;
		var bx = tip.offsetLeft, by = tip.offsetTop, ww = wt.offsetWidth, wh = wt.offsetHeight;
		var wtries = [[bx - g - ww, by], [bx, by + th + g], [bx, by - g - wh], [bx + tw + g, by]];
		var wp = wtries[0];
		for (var j = 0; j < wtries.length; j++) {
			var x = wtries[j][0], y = wtries[j][1];
			var hitsItem = x < r.right && x + ww > r.left && y < r.bottom && y + wh > r.top;
			if (fits(x, y, ww, wh, W, H, m) && !hitsItem) { wp = wtries[j]; break; }
		}
		clampTo(wt, wp[0], wp[1], W, H, m);
	}

	function setHover(u) {
		if ((u || '') === S.hover) return;
		S.hover = u || '';
		send('hover|' + S.hover);
		T.since = now();
		clearTimeout(T.timer);
		if (!S.hover) {
			if (T.vis) T.warmUntil = now() + 300;
			T.vis = false;
		} else if (T.vis || now() < T.warmUntil || !S.cfg.tipDelay) {
			T.vis = true;                                 // already reading items: follow at once
		} else {
			T.vis = false;
			T.timer = setTimeout(function () { if (S.hover) { T.vis = true; updateTooltip(true); } }, S.cfg.tipDelay);
		}
		updateTooltip(true);
	}
	setInterval(function () { if (T.vis) updateTooltip(); }, 100);  // the worn box opens after the dwell

	// Release the held item where the cursor is.
	function placeHeld() {
		var it = heldItem(); if (!it) return;
		var tEl = document.elementFromPoint(S.mx, S.my);
		var slot = closestData(tEl, 'slot'), belt = closestData(tEl, 'belt');
		if (S.tab === 'spells' && overBook()) { if (it.sch) bookDrop(it); else bookMsg('Only spell scrolls bind into a book.'); return; }
		if (slot) { send('equip|' + it.u + '|' + slot.dataset.slot); return; }
		if (belt) { send('belt|' + belt.dataset.belt + '|' + it.u); return; }
		var t = gridTarget(it);
		if (t) { if (t.inside && t.n <= 1) send('place|' + it.u + '|' + t.x + '|' + t.y); return; }
		var panel = $('panel').getBoundingClientRect();
		if (S.mx < panel.left) send('drop|' + it.u);   // onto the world
	}

	function onDown(e) {
		if (!S.open) return;
		S.down = { x: S.mx, y: S.my, button: e.button, hadHeld: !!heldItem() };
		var t = document.elementFromPoint(S.mx, S.my);
		if (e.button === 0) {
			var tab = closestData(t, 'tab');
			if (tab) {
				if (tab.dataset.tab === 'spells' && S.book && S.book.viewing) send('mag|view|');  // the Spells tab is the worn book
				setTab(tab.dataset.tab); return;
			}
			if (t && t.id === 'lvlup') { setTab('char'); return; }
		}
		if (S.tab === 'char') { charDown(t, e.button); return; }
		if (S.tab === 'spells' && !heldItem() && bookDown(t, e.button)) return;
		var item = closestData(t, 'u'), belt = closestData(t, 'belt');
		if (e.button === 2) {
			if (heldItem()) return;
			if (item && item.classList.contains('slot')) send('unequip|' + item.dataset.u);
			else if (item) send('use|' + item.dataset.u);
			else if (belt) send('beltclear|' + belt.dataset.belt);
			return;
		}
		if (e.button !== 0) return;
		if (heldItem()) { placeHeld(); S.down.placed = true; return; }
		if (item) {
			if (item.classList.contains('slot')) send('unequip|' + item.dataset.u);
			else send('lift|' + item.dataset.u);
			S.down.lifted = item.dataset.u;
		} else if (belt) {
			send('beltuse|' + belt.dataset.belt);
		}
	}

	function onUp(e) {
		if (S.open && e.button === 0 && bookUp()) { S.down = null; return; }
		if (!S.open || !S.down || e.button !== 0) { S.down = null; return; }
		var moved = Math.abs(S.mx - S.down.x) + Math.abs(S.my - S.down.y) > 8;
		// Drag-and-release places; a click without moving keeps it on the cursor (Diablo 2 click-click).
		if (moved && S.down.lifted && heldItem()) placeHeld();
		S.down = null;
	}

	function onMove(e) {
		S.mx = e.clientX; S.my = e.clientY;
		var c = $('cursor'); c.style.left = (S.mx - 2) + 'px'; c.style.top = (S.my - 2) + 'px';
		if (!S.open) return;
		var t = document.elementFromPoint(S.mx, S.my), item = packShown() ? closestData(t, 'u') : null;
		setHover(item ? item.dataset.u : '');
		if (S.tab === 'char') {
			var sr = closestData(t, 'skill'), id = sr && sr.classList.contains('sk') ? sr.dataset.skill : '';
			if (id !== S.skHover) {
				var old = document.querySelector('.sk.sel'); if (old) old.classList.remove('sel');
				S.skHover = id; if (sr && id) sr.classList.add('sel');
			}
			var te = closestData(t, 'tip');
			if (te !== S.tipEl) { S.tipEl = te; S.tip = te ? te.dataset.tip : ''; updateCard(); }
		}
		if (S.tab === 'spells') bookMove();
		updateHeld(); updateGhost(); updateTooltip();
	}

	document.addEventListener('mousemove', onMove);
	document.addEventListener('mousedown', onDown);
	document.addEventListener('mouseup', onUp);
	document.addEventListener('contextmenu', function (e) { e.preventDefault(); });

	// Dark Messiah's book frame from stretched pieces (see the .f9 note in ui.css). b = border width in CSS px.
	// Big frames keep the side ornaments; small ones (the tooltip) only have room for corners and plain lines.
	function frame9(el, b, big) {
		var s = b / 52, A = '../art/frame/';
		function px(v) { return (Math.round(v * 100) / 100) + 'px'; }
		function piece(name, w, h, stretch) {
			var i = document.createElement('i');
			i.style.backgroundImage = 'url(' + A + name + '.png)';
			if (stretch) i.className = 's';
			else { if (w) i.style.width = px(w * s); if (h) i.style.height = px(h * s); }
			return i;
		}
		function strip(cls, css, parts) {
			var d = document.createElement('div'); d.className = cls;
			for (var k in css) d.style[k] = css[k];
			parts.forEach(function (p) { d.appendChild(p); });
			return d;
		}
		var f = document.createElement('div'); f.className = 'f9';
		f.style.left = f.style.top = f.style.right = f.style.bottom = px(-b);
		var B = px(b);
		var c = document.createElement('div');
		c.style.left = c.style.top = c.style.right = c.style.bottom = B;
		c.style.background = 'url(' + A + 'c.png) 0 0 / 100% 100% no-repeat';
		f.appendChild(c);
		['t', 'b'].forEach(function (e) {
			var css = { left: '0', right: '0', height: B }; css[e === 't' ? 'top' : 'bottom'] = '0';
			f.appendChild(strip('row', css, big
				? [piece(e + '1', 256, 52), piece(e + 'p', 0, 0, true), piece(e + '2', 72, 52), piece(e + 'p', 0, 0, true), piece(e + '3', 257, 52)]
				: [piece(e + 'c1', 52, 52), piece(e + 'p', 0, 0, true), piece(e + 'c3', 52, 52)]));
		});
		['l', 'r'].forEach(function (e) {
			var css = { top: B, bottom: B, width: B }; css[e === 'l' ? 'left' : 'right'] = '0';
			f.appendChild(strip('col', css, big
				? [piece(e + '1', 52, 209), piece(e + 'p', 0, 0, true), piece(e + '2', 52, 293), piece(e + 'p', 0, 0, true), piece(e + '3', 52, 209)]
				: [piece(e + 'p', 0, 0, true)]));
		});
		el.insertBefore(f, el.firstChild);
	}
	frame9($('panel'), 26, true);
	frame9($('tooltip'), 18, false);
	frame9($('tipWorn'), 18, false);
	frame9($('skillTip'), 18, false);

	// ---------------- API for the game ----------------
	window.AshanUI = {
		config: function (c) {
			if (c.tipDelay == null) c.tipDelay = 150;
			if (c.cmpDelay == null) c.cmpDelay = 800;
			S.cfg = c; this.setOpen(!!c.open);
		},
		setOpen: function (o) {
			S.open = o;
			document.body.classList.toggle('open', o);
			$('panel').classList.toggle('hidden', !o);
			$('cursor').classList.toggle('hidden', !o);
			S.shift = false;
			if (o) setTab('pack');
			if (!o) { $('book').classList.add('hidden'); $('pageGhost').classList.add('hidden'); S.pageDrag = null; if (S.book && S.book.viewing) send('mag|view|'); }
			if (!o) { document.body.classList.remove('tabfull'); S.hover = ''; T.vis = false; $('tooltip').classList.add('hidden'); $('tipWorn').classList.add('hidden'); $('skillTip').classList.add('hidden'); S.skHover = ''; S.tip = ''; S.tipEl = null; $('held').classList.add('hidden'); $('ghost').classList.add('hidden'); }
			if (S.hud) renderHud(S.hud);
			if (S.inv && o) renderInv(S.inv);
		},
		inv: function (st) { renderInv(st); },
		hud: function (h) { renderHud(h); },
		shift: function (b) { S.shift = !!b; updateTooltip(true); },
		setTab: function (t) { setTab(t); },
		charDefs: function (d) { S.cdefs = d; if (S.tab === 'char') renderCharPage(); },
		charState: function (c) { S.cst = c; if (S.tab === 'char') renderCharPage(); },
		charMsg: function (text, ok) { charMsg(text, ok); },
		spellDefs: function (d) { S.sdefs = d; renderBook(); },
		book: function (b) { S.book = b; renderBook(); },
		// a spell book right-clicked in the pack: the game opened it, the page shows it beside the pack
		openBook: function () { S.bkSpread = 0; S.bkSchool = ''; setTab('spells'); },
		bookMsg: function (text) { bookMsg(text); },
		// UI autopilot: the book as drawn ("test|book|<worn>|<plates drawn>|<pages>|<active ribbons>|").
		bookCheck: function () {
			var plates = document.querySelectorAll('#book .bk-plate').length, acts = document.querySelectorAll('#book .bk-act').length;
			send('test|book|' + (S.book && S.book.worn ? 1 : 0) + '|' + plates + '|' + (S.book && S.book.pages ? S.book.pages.length : 0) + '|' + acts + '|');
		},
		charPreview: function (p) { S.cc.preview = p; if (S.tab === 'char' && S.cst && !S.cst.created) renderCreate(); },
		// Self-test of the creation screen: (1) a point spent and taken back rewrites only what changed (the
		// medallions, skill chips and line-up stay the same elements, the numbers never blank); (2) every card
		// opens beside the thing it describes. Answers "test|create|<ok>|<total>|<first failure>|".
		createCheck: function () {
			var fails = [], total = 0;
			function chk(c, what) { total++; if (!c && fails.length < 3) fails.push(what); }
			var med = $('crClasses').querySelector('.crMed'), chip = $('crSkills').firstChild, hero = $('crF');
			var plus = document.querySelector('#crAttrs .pmb[data-d="1"]:not(.off)'), minus;
			chk(!!plus, 'no + button');
			if (plus) {
				ccClick(plus);
				chk($('crNums').textContent.indexOf('\u2013') < 0, 'numbers blanked after a point');
				chk($('crClasses').querySelector('.crMed') === med, 'medallions redrawn by a point');
				chk($('crSkills').firstChild === chip, 'skill chips redrawn by a point');
				chk($('crF') === hero, 'line-up redrawn by a point');
				minus = document.querySelector('#crAttrs .crAttr:first-child .pmb[data-d="-1"]');
				if (minus) ccClick(minus);
			}
			var keep = { mx: S.mx, my: S.my, tip: S.tip, el: S.tipEl }, W = window.innerWidth, H = window.innerHeight;
			var all = document.querySelectorAll('#cCreate [data-tip], #crArt [data-tip]');
			for (var i = 0; i < all.length; i++) {
				var e = all[i], r = e.getBoundingClientRect();
				if (r.width <= 0 || r.height <= 0) continue;
				var cx = r.left + r.width / 2, cy = r.top + r.height / 2;
				if (cx < 0 || cy < 0 || cx >= W || cy >= H || closestData(document.elementFromPoint(cx, cy), 'tip') !== e) continue;  // scrolled away or covered
				S.mx = cx; S.my = cy; S.tipEl = null; S.tip = e.dataset.tip; updateCard();
				var tp = $('skillTip'), q = tp.getBoundingClientRect(), key = e.dataset.tip;
				if (tp.classList.contains('hidden')) { chk(false, key + ' shows no card'); continue; }
				var beside = q.right <= r.left + 1 && q.top <= cy && q.bottom >= cy;
				var above = q.bottom <= r.top + 1 && q.left <= cx && q.right >= cx;
				chk(beside || above, key + ' card at ' + Math.round(q.left) + ',' + Math.round(q.top));
			}
			S.mx = keep.mx; S.my = keep.my; S.tip = keep.tip; S.tipEl = keep.el; updateCard();
			send('test|create|' + (total - fails.length) + '|' + total + '|' + fails.join('; ') + '|');
		},
		// UI autopilot: load every class's line-up and report "test|art|<loaded>|<total>|<missing,...>|".
		artCheck: function () {
			var list = [];
			(S.cdefs ? S.cdefs.classes : []).forEach(function (cl) { (cl.lineup || []).forEach(function (n) { list.push(heroSrc(cl, n)); }); });
			var done = 0, ok = 0, miss = [];
			function fin() { if (++done === list.length) send('test|art|' + ok + '|' + list.length + '|' + miss.join(',') + '|'); }
			if (!list.length) { send('test|art|0|0||'); return; }
			list.forEach(function (src) {
				var im = new Image();
				im.onload = function () { ok++; fin(); };
				im.onerror = function () { miss.push(src.replace('../art/classes/', '')); fin(); };
				im.src = src;
			});
		},
		calib: function () { send('calib|' + S.mx + '|' + window.innerWidth); },
		// UI autopilot: count what is drawn and tell the game
		// ("test|page|<items>|<held>|<state seq>|<open tab>|<skill rows>|<sheet level>|<create shown>|").
		selfCheck: function () {
			var n = document.querySelectorAll('#grid .item').length;
			var h = heldItem() ? 1 : 0;
			var shown = packShown() ? !$('pagePack').classList.contains('hidden') && $('pageChar').classList.contains('hidden')
				: !$('pageChar').classList.contains('hidden') && $('pagePack').classList.contains('hidden');
			var rows = document.querySelectorAll('#cSheet .sk').length;
			var lv = S.cst && S.cst.created ? ($('cClassLevel').textContent.match(/Level (\d+)/) || [0, ''])[1] : '';
			var cr = $('cCreate').classList.contains('hidden') ? 0 : 1;
			send('test|page|' + n + '|' + h + '|' + (S.inv && S.inv.seq != null ? S.inv.seq : '') + '|' + (shown ? S.tab : 'mismatch') + '|' + rows + '|' + lv + '|' + cr + '|');
		}
	};
	renderBelt(null);
	send('ready');
})();
