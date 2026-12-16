// Ashan UI page. The game (AshanCore) is the one owner of every item: this page only draws the state it is sent
// (AshanUI.inv / AshanUI.hud) and sends back what the player asked for with ashanSend("verb|args"). It never moves an
// item by itself - a drag shows where it would land, and the game answers with the new state.
(function () {
	'use strict';
	var CW = 43.2, CH = 37.35;               // cell size, CSS px (DM's 96 x 83 cell at .45)
	var BELT_X0 = 25, BELT_DX = 47.8;          // belt slot positions in the 480 px belt art
	var S = { cfg: { gridW: 13, gridH: 7, tipDelay: 150, cmpDelay: 800 }, open: false, inv: null, hud: null, mx: -100, my: -100,
		down: null, hover: '', heldLocal: null, tab: 'pack', shift: false,
		cdefs: null, cst: null, cc: { cls: '', vals: null, picks: [] }, skHover: '', msgTimer: 0 };
	// Item box timing: T.vis = box showing, T.since = when the pointer reached this item, T.warmUntil = a short grace
	// after leaving an item so moving across gaps does not restart the delay.
	var T = { vis: false, since: 0, warmUntil: 0, timer: 0, key: '' };
	function now() { return Date.now(); }

	function send(s) { try { window.ashanSend(s); } catch (e) { } }
	function $(id) { return document.getElementById(id); }
	function el(tag, cls, parent) { var e = document.createElement(tag); if (cls) e.className = cls; if (parent) parent.appendChild(e); return e; }
	function esc(s) { return String(s == null ? '' : s).replace(/[&<>"]/g, function (c) { return { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]; }); }
	function fmt(n) { return String(n).replace(/\B(?=(\d{3})+(?!\d))/g, ','); }
	window.onerror = function (msg, src, line) { send('log|js error ' + msg + ' @' + line); };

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
			}
		}
		for (var j = 0; j < 9; j++) {
			var slot = box.children[j], b = belt && belt[j], img = slot.querySelector('img'), c = slot.querySelector('.c');
			slot.classList.toggle('empty', !!b && !b.c);
			slot.classList.toggle('worn', !!(b && b.worn));
			if (b && b.ic) { img.src = b.ic; img.style.display = ''; } else if (!b) { img.removeAttribute('src'); img.style.display = 'none'; }
			c.textContent = b && b.c > 1 ? b.c : '';
			slot.title = b && b.n ? b.n : '';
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
		setIcon($('spellIcon'), h.eq && h.eq.spell);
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
		var created = !!(S.cst && S.cst.created);
		$('cCreate').classList.toggle('hidden', created);
		$('cSheet').classList.toggle('hidden', !created);
		if (created) renderSheet(); else renderCreate();
		updateSkillTip();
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
			ah += '<div class="aplate' + (at.world ? ' world' : '') + '"' + (at.world ? ' title="' + (at.world > 0 ? 'Raised' : 'Lowered') + ' by the world: ' + signed(at.world) + '"' : '') + '><span class="an">' + esc(d.attrs[a].name) + '</span><span class="av">' + at.val + '</span><span class="ab ' + cls + '">' + signed(at.bonus) + '</span></div>';
		}
		$('cAttrs').innerHTML = ah;
		$('cAttrNote').classList.toggle('hidden', !world);
		var v = c.vit || {};
		$('cVitals').innerHTML = '<div class="row"><span>Health</span><b>' + v.hp + ' / ' + v.hpm + '</b></div><div class="row"><span>Mana</span><b>' + v.mp + ' / ' + v.mpm + '</b></div><div class="row"><span>Stamina</span><b>' + v.st + ' / ' + v.stm + '</b></div><div class="row"><span>Armour</span><b>' + v.ar + '</b></div>';
		var r = c.res || {}, rn = [['Fire', 'fire'], ['Frost', 'frost'], ['Shock', 'shock'], ['Magic', 'magic'], ['Poison', 'poison'], ['Disease', 'disease']], rh = '';
		rn.forEach(function (p) { rh += '<div class="row"><span>' + p[0] + '</span><b>' + (r[p[1]] || 0) + '%</b></div>'; });
		$('cRes').innerHTML = rh;
		var lists = { weapons: '', armour: '', magic: '', other: '' };
		for (var i = 0; i < d.skills.length; i++) lists[d.skills[i].group] += skRow(i);
		$('skWeapons').innerHTML = lists.weapons; $('skArmour').innerHTML = lists.armour;
		$('skOther').innerHTML = lists.other; $('skMagic').innerHTML = lists.magic;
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
		return '<div class="' + cls + '" data-skill="' + d.id + '">' + icoHtml(d, learned) + '<span class="nm">' + esc(d.name) + '</span><span class="pips">' + pips + '</span><span class="val">' + (learned ? sk.v : '') + '</span>' + raise + '</div>';
	}

	function skillTipHtml(i) {
		var d = skDef(i), sk = S.cst.skills[i], learned = sk.v > 0;
		var sub = learned ? 'Skill ' + sk.v + ' · ' + RANKS[sk.r] + ' · ' + d.attr : sk.c < 0 ? 'Your class cannot learn this' : 'Untrained · ' + d.attr;
		var h = '<div class="st-head">' + icoHtml(d, learned, '') + '<div><div class="st-name">' + esc(d.name) + '</div><div class="st-sub">' + sub + '</div></div></div>';
		for (var k = 0; k < 4; k++) {
			var done = learned && k <= sk.r, never = k > sk.c;
			h += '<div class="st-rank' + (done ? ' done' : '') + (never ? ' never' : '') + (k === 3 ? ' gm' : '') + '"><div class="st-mark"><i></i></div><div><span class="st-rn">' + RANKS[k] + '</span>' + (d.live[k] ? '' : '<span class="st-later">later</span>') + '<br><span class="st-eff">' + esc(d.eff[k]) + '</span></div></div>';
		}
		if (sk.c < 0) {
			var who = [];
			S.cdefs.classes.forEach(function (cl) { if (cl.ceil[i] >= 0) who.push(cl.name); });
			h += '<div class="st-act no">' + (who.length ? 'Taught to: ' + esc(who.join(', ')) : 'No class learns this yet') + '</div>';
		} else {
			var off = hallOffer(i), gold = S.cdefs.gold;
			if (off === 'learn') h += '<div class="st-act">Right-click to learn it here · ' + fmt(gold[0]) + ' gold</div>';
			else if (off === 'rank') h += '<div class="st-act">Right-click to learn ' + RANKS[sk.r + 1] + ' here · ' + fmt(gold[sk.r + 1]) + ' gold</div>';
		}
		return h;
	}

	function updateSkillTip() {
		var tip = $('skillTip');
		var i = S.open && S.tab === 'char' && S.cdefs && S.cst && S.cst.created && S.skHover ? skIdx(S.skHover) : -1;
		if (i < 0) { tip.classList.add('hidden'); return; }
		$('skillTipBody').innerHTML = skillTipHtml(i);
		tip.classList.remove('hidden');
		var row = document.querySelector('.sk[data-skill="' + S.skHover + '"]');
		if (!row) { tip.classList.add('hidden'); return; }
		// Beside the panel, over the game, level with the row: never over the sheet itself.
		var r = row.getBoundingClientRect(), pr = $('panel').getBoundingClientRect(), W = window.innerWidth, H = window.innerHeight, g = 12, m = 8;
		var tw = tip.offsetWidth, th = tip.offsetHeight, cy = r.top + r.height / 2;
		clampTo(tip, pr.left - g - tw, cy - th / 2, W, H, m);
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
	function renderCreate() {
		var d = S.cdefs, cl = classById(S.cc.cls), h = '';
		d.classes.forEach(function (c) { h += '<div class="cclass' + (c.id === S.cc.cls ? ' on' : '') + '" data-cc-class="' + c.id + '">' + esc(c.name) + '</div>'; });
		$('ccClasses').innerHTML = h || '<div class="cnote">No classes found (AshanCore_Classes.ini).</div>';
		if (cl) {
			var start = cl.start.map(function (id) { return skDef(skIdx(id)).name; }).join(' and ');
			$('ccClassInfo').innerHTML = esc(cl.desc) + '<br><b>Health</b> ' + cl.hp + ' + ' + cl.hpLvl + ' a level · <b>Mana</b> ' + (cl.sp || cl.spLvl ? cl.sp + ' + ' + cl.spLvl + ' a level' : 'none') + ' · <b>Starts with</b> ' + esc(start);
		} else $('ccClassInfo').textContent = 'Choose a class. It decides what you can ever learn, and how far.';
		var v = ccVals(), left = ccLeft(), ah = '';
		for (var i = 0; i < d.attrs.length; i++) {
			var a = d.attrs[i], b = bonusOf(v[i]);
			ah += '<div class="ccattr"><span class="an">' + esc(a.name) + '</span><span class="av">' + v[i] + '</span><span class="ab">' + signed(b) + '</span><div class="pm"><span class="' + (v[i] > a.min ? '' : 'off') + '" data-cc-attr="' + i + '" data-d="-1">−</span><span class="' + (v[i] < a.max && left > 0 ? '' : 'off') + '" data-cc-attr="' + i + '" data-d="1">+</span></div></div>';
		}
		$('ccAttrs').innerHTML = ah;
		$('ccLeft').textContent = left + ' point' + (left === 1 ? '' : 's') + ' left of ' + d.budget;
		var sh = '';
		if (cl) {
			cl.start.forEach(function (id) { var x = skIdx(id); sh += '<span class="ccsk fixed">' + icoHtml(skDef(x), true, '') + esc(skDef(x).name) + '</span>'; });
			for (var j = 0; j < d.skills.length; j++) {
				if (cl.ceil[j] < 0 || cl.start.indexOf(d.skills[j].id) >= 0) continue;
				var on = S.cc.picks.indexOf(d.skills[j].id) >= 0;
				sh += '<span class="ccsk' + (on ? ' on' : '') + '" data-cc-skill="' + d.skills[j].id + '">' + icoHtml(d.skills[j], on, '') + esc(d.skills[j].name) + '</span>';
			}
		}
		$('ccSkills').innerHTML = sh;
		$('ccPicked').textContent = cl ? S.cc.picks.length + ' of ' + d.extraSkills + ' chosen' : '';
		var why = !cl ? 'Choose a class.' : left !== 0 ? 'Spend all ' + d.budget + ' points (' + left + ' left).' : S.cc.picks.length !== d.extraSkills ? 'Choose ' + d.extraSkills + ' more skills.' : '';
		$('ccWhy').textContent = why;
		document.querySelector('[data-act="create"]').classList.toggle('off', !!why);
	}
	function ccClick(t) {
		var c = closestData(t, 'ccClass'), a = closestData(t, 'ccAttr'), k = closestData(t, 'ccSkill');
		if (c) { if (S.cc.cls !== c.dataset.ccClass) { S.cc.cls = c.dataset.ccClass; S.cc.picks = []; } }
		else if (a) {
			var i = +a.dataset.ccAttr, dlt = +a.dataset.d, v = ccVals(), at = S.cdefs.attrs[i];
			if (dlt > 0 && v[i] < at.max && ccLeft() > 0) v[i]++;
			if (dlt < 0 && v[i] > at.min) v[i]--;
		} else if (k) {
			var id = k.dataset.ccSkill, p = S.cc.picks.indexOf(id);
			if (p >= 0) S.cc.picks.splice(p, 1); else if (S.cc.picks.length < S.cdefs.extraSkills) S.cc.picks.push(id);
		} else return false;
		renderCreate();
		return true;
	}
	function ccSend() {
		if (!S.cc.cls || ccLeft() !== 0 || S.cc.picks.length !== S.cdefs.extraSkills) return;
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
	var TABS = { pack: 'pagePack', char: 'pageChar' };   // built pages; the others are placeholders in the band
	function setTab(t) {
		if (!TABS[t] || heldItem()) return;                // a carried item stays on the Pack page
		S.tab = t;
		// Pages other than Pack hide the vials and the belt: their numbers are on the page, and the page needs the room.
		document.body.classList.toggle('tabfull', t !== 'pack');
		for (var k in TABS) $(TABS[k]).classList.toggle('hidden', k !== t);
		var tabs = document.querySelectorAll('.tab');
		for (var i = 0; i < tabs.length; i++) tabs[i].classList.toggle('on', tabs[i].dataset.tab === t);
		setHover('');
		updateTooltip(true);
		S.skHover = '';
		if (t === 'char') renderCharPage(); else $('skillTip').classList.add('hidden');
	}

	function itemEl(it, cls) {
		var d = el('div', cls || 'item');
		d.dataset.u = it.u;
		var img = el('img', '', d); img.src = it.ic; img.alt = it.n;
		if (it.c > 1) { var c = el('span', 'c', d); c.textContent = it.c; }
		if (it.q) d.classList.add('quest');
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
		renderGrid(st); renderEquip(st); renderOverflow(st); renderBelt(st.belt); renderChar();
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
		if (!it || !it.st || it.st === 'use' || it.st === 'other' || String(it.u).indexOf('eq:') === 0) return null;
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
		var hint = it.st === 'use' ? 'Right-click to use' : it.st ? 'Right-click to equip' : '';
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
		var it = S.open && S.tab === 'pack' && !heldItem() && T.vis ? findItem(S.hover) : null;
		if (!it) { tip.classList.add('hidden'); wt.classList.add('hidden'); T.key = ''; return; }
		var slot = cmpSlot(it), cmp = slot ? { worn: S.inv.eq ? S.inv.eq[slot] : null } : null;
		var showWorn = !!(cmp && cmp.worn && (S.shift || now() - T.since >= S.cfg.cmpDelay));
		var key = S.hover + '|' + showWorn + '|' + (S.inv.seq || 0);
		if (!force && key === T.key) return;
		T.key = key;
		$('tipBody').innerHTML = tipHtml(it, cmp);
		if (showWorn) $('tipWornBody').innerHTML = tipHtml(cmp.worn, null);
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
			if (tab) { setTab(tab.dataset.tab); return; }
			if (t && t.id === 'lvlup') { setTab('char'); return; }
		}
		if (S.tab === 'char') { charDown(t, e.button); return; }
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
		var t = document.elementFromPoint(S.mx, S.my), item = S.tab === 'pack' ? closestData(t, 'u') : null;
		setHover(item ? item.dataset.u : '');
		if (S.tab === 'char') {
			var sr = closestData(t, 'skill'), id = sr && sr.classList.contains('sk') ? sr.dataset.skill : '';
			if (id !== S.skHover) {
				var old = document.querySelector('.sk.sel'); if (old) old.classList.remove('sel');
				S.skHover = id; if (sr && id) sr.classList.add('sel');
				updateSkillTip();
			}
		}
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
			if (!o) { document.body.classList.remove('tabfull'); S.hover = ''; T.vis = false; $('tooltip').classList.add('hidden'); $('tipWorn').classList.add('hidden'); $('skillTip').classList.add('hidden'); S.skHover = ''; $('held').classList.add('hidden'); $('ghost').classList.add('hidden'); }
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
		calib: function () { send('calib|' + S.mx + '|' + window.innerWidth); },
		// UI autopilot: count what is drawn and tell the game
		// ("test|page|<items>|<held>|<state seq>|<open tab>|<skill rows>|<sheet level>|<create shown>|").
		selfCheck: function () {
			var n = document.querySelectorAll('#grid .item').length;
			var h = heldItem() ? 1 : 0;
			var shown = S.tab === 'pack' ? !$('pagePack').classList.contains('hidden') && $('pageChar').classList.contains('hidden')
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
