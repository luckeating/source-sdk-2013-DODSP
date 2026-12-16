// Ashan UI page. The game (AshanCore) is the one owner of every item: this page only draws the state it is sent
// (AshanUI.inv / AshanUI.hud) and sends back what the player asked for with ashanSend("verb|args"). It never moves an
// item by itself - a drag shows where it would land, and the game answers with the new state.
(function () {
	'use strict';
	var CW = 43.2, CH = 37.35;               // cell size, CSS px (DM's 96 x 83 cell at .45)
	var BELT_X0 = 25, BELT_DX = 47.8;          // belt slot positions in the 480 px belt art
	var S = { cfg: { gridW: 13, gridH: 7 }, open: false, inv: null, hud: null, mx: -100, my: -100,
		down: null, hover: '', heldLocal: null };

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
			e.classList.remove('hidden');
		} else e.classList.add('hidden');
		$('overPlate').classList.toggle('hidden', !h.over);
		if (!S.open) renderBelt(h.belt);
		renderStats();
	}

	// ---------------- inventory ----------------
	function heldItem() { return S.inv && S.inv.held && S.inv.held.length ? S.inv.held[0] : null; }

	function renderStats() {
		var h = S.hud, st = S.inv;
		$('sHealth').textContent = h ? h.hpm : '-';
		$('sMana').textContent = h ? h.mpm : '-';
		var dmg = '-', ar = 0, any = false;
		if (st && st.eq) {
			if (st.eq.main && st.eq.main.dmg != null) dmg = st.eq.main.dmg;
			for (var k in st.eq) if (st.eq[k] && st.eq[k].ar) { ar += st.eq[k].ar; any = true; }
		}
		$('sDamage').textContent = dmg;
		$('sArmour').textContent = any ? Math.round(ar) : '0';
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
		$('plevel').textContent = st.plevel ? 'Level ' + st.plevel : '';
		renderGrid(st); renderEquip(st); renderOverflow(st); renderBelt(st.belt); renderStats();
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

	function tipHtml(it) {
		var dims = it.w && it.h ? ' · ' + it.w + ' × ' + it.h : '';
		var lines = '<div class="tn">' + esc(it.n) + '</div><div class="tt">' + esc(it.t) + dims + (it.c > 1 ? ' · ' + it.c + ' in this stack' : '') + '</div>';
		if (it.dmg != null) lines += '<div class="tl">Damage ' + it.dmg + '</div>';
		if (it.ar) lines += '<div class="tl">Armour ' + Math.round(it.ar) + '</div>';
		if (it.ench) lines += '<div class="te">' + esc(it.ench) + '</div>';
		var hint = it.st === 'use' ? 'Right-click to use' : it.st ? 'Right-click to equip' : '';
		if (it.q) hint = 'Quest item' + (hint ? ' · ' + hint : '');
		lines += '<div class="th">' + (hint ? hint + ' · ' : '') + 'Value ' + (it.val || 0) + '</div>';
		return lines;
	}

	function updateTooltip() {
		var tip = $('tooltip');
		var it = S.open && !heldItem() ? findItem(S.hover) : null;
		if (!it) { tip.classList.add('hidden'); return; }
		$('tipBody').innerHTML = tipHtml(it);
		tip.classList.remove('hidden');
		var panel = $('panel').getBoundingClientRect();
		tip.style.left = Math.max(8, panel.left - 322) + 'px';
		tip.style.top = Math.max(8, Math.min(window.innerHeight - tip.offsetHeight - 8, S.my - 30)) + 'px';
	}

	function setHover(u) {
		if (u === S.hover) return;
		S.hover = u || '';
		send('hover|' + S.hover);
		updateTooltip();
	}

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
		var t = document.elementFromPoint(S.mx, S.my), item = closestData(t, 'u');
		setHover(item ? item.dataset.u : '');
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

	// ---------------- API for the game ----------------
	window.AshanUI = {
		config: function (c) { S.cfg = c; this.setOpen(!!c.open); },
		setOpen: function (o) {
			S.open = o;
			document.body.classList.toggle('open', o);
			$('panel').classList.toggle('hidden', !o);
			$('cursor').classList.toggle('hidden', !o);
			if (!o) { S.hover = ''; $('tooltip').classList.add('hidden'); $('held').classList.add('hidden'); $('ghost').classList.add('hidden'); }
			if (S.hud) renderHud(S.hud);
			if (S.inv && o) renderInv(S.inv);
		},
		inv: function (st) { renderInv(st); },
		hud: function (h) { renderHud(h); },
		calib: function () { send('calib|' + S.mx + '|' + window.innerWidth); },
		// UI autopilot: count what is drawn and tell the game ("test|page|<items>|<held>|").
		selfCheck: function () {
			var n = document.querySelectorAll('#grid .item').length;
			var h = heldItem() ? 1 : 0;
			send('test|page|' + n + '|' + h + '|' + (S.inv && S.inv.seq != null ? S.inv.seq : '') + '|');
		}
	};
	renderBelt(null);
	send('ready');
})();
