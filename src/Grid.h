#pragma once

// The pack grid: pure logic, no game types, so the host tests (tests/test_grid.cpp) run exactly this code.
//
// Ownership (invariant G0): the game's inventory is the one owner of WHAT the player carries. This grid only
// remembers WHERE each carried unit sits. Every rebuild starts from the game's list ("needs") and the remembered
// spots; a remembered spot that no longer fits is dropped and the unit re-placed. Nothing here can add or remove
// an item - it can only fail to find a spot, and then the unit is "overflow" (still carried, shown in the overflow
// tray, and the player is over-encumbered until it has a spot).
//
// Invariants checked by Validate() and the host tests:
//   G1 every unit the game says is carried appears exactly once: placed, floating (held on the cursor) or overflow
//   G2 placed units are inside the grid and never overlap
//   G3 a unit's size is the size its item says (shapes never change while placed)
#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace Ashan::Grid
{
	// A stack-group of identical items (same base form + same variant: enchantment, temper, name, owner...).
	// `units` = how many grid entries it needs (count split by stack size).
	struct Need
	{
		std::string key;  // stable variant key, e.g. "0001397E:0" (base form id : variant hash)
		int         w{ 1 }, h{ 1 };
		int         units{ 1 };
	};

	struct Spot
	{
		int x{ -1 }, y{ -1 };
		bool operator==(const Spot&) const = default;
	};

	// One grid entry: unit `idx` of variant `key`.
	struct UnitId
	{
		std::string key;
		int         idx{ 0 };
		auto        operator<=>(const UnitId&) const = default;
		std::string Str() const { return key + "#" + std::to_string(idx); }
		static std::optional<UnitId> Parse(const std::string& a_s)
		{
			const auto p = a_s.rfind('#');
			if (p == std::string::npos || p == 0 || p + 1 >= a_s.size()) {
				return std::nullopt;
			}
			try {
				return UnitId{ a_s.substr(0, p), std::stoi(a_s.substr(p + 1)) };
			} catch (...) {
				return std::nullopt;
			}
		}
	};

	struct Placed
	{
		UnitId id;
		int    x{ 0 }, y{ 0 }, w{ 1 }, h{ 1 };
	};

	enum class PlaceResult
	{
		kPlaced,      // moved into the free spot
		kSwapped,     // moved in; the one unit it covered is now floating (held)
		kOutOfBounds,
		kBlocked,     // covers two or more units
		kUnknown      // no such unit
	};

	class Pack
	{
	public:
		Pack(int a_w = 13, int a_h = 7) :
			_w((std::clamp)(a_w, 1, 64)), _h((std::clamp)(a_h, 1, 64)) {}

		int W() const { return _w; }
		int H() const { return _h; }

		// Rebuild from the game's list. Remembered spots are kept where they still fit (in key order, so the result
		// is deterministic); the rest go first-fit, largest first, column by column (Diablo 2's auto-place).
		// Floating units stay floating if the game still has them. Whatever is left is overflow.
		void Rebuild(const std::vector<Need>& a_needs)
		{
			std::map<std::string, const Need*> byKey;
			for (const auto& n : a_needs) {
				if (n.units > 0 && n.w > 0 && n.h > 0) {
					byKey[n.key] = &n;
				}
			}
			_size.clear();
			for (const auto& [k, n] : byKey) {
				_size[k] = { (std::min)(n->w, _w), (std::min)(n->h, _h) };
			}
			auto exists = [&](const UnitId& a_id) {
				const auto it = byKey.find(a_id.key);
				return it != byKey.end() && a_id.idx >= 0 && a_id.idx < it->second->units;
			};

			// Floating units the game still has stay in hand.
			std::vector<UnitId> floating;
			for (const auto& f : _floating) {
				if (exists(f)) {
					floating.push_back(f);
				}
			}
			_floating = floating;

			std::vector<Placed>  placed;
			std::vector<UnitId>  todo;
			std::vector<uint8_t> cells(static_cast<size_t>(_w * _h), 0);
			auto                 isFloating = [&](const UnitId& a_id) { return std::find(_floating.begin(), _floating.end(), a_id) != _floating.end(); };

			for (const auto& [k, n] : byKey) {
				const auto [w, h] = _size[k];
				for (int i = 0; i < n->units; ++i) {
					const UnitId id{ k, i };
					if (isFloating(id)) {
						continue;
					}
					const auto r = _remembered.find(id);
					if (r != _remembered.end() && Fits(cells, r->second.x, r->second.y, w, h)) {
						Mark(cells, r->second.x, r->second.y, w, h, 1);
						placed.push_back({ id, r->second.x, r->second.y, w, h });
					} else {
						todo.push_back(id);
					}
				}
			}
			// Largest first: big shapes need the room; small ones fill the gaps.
			std::stable_sort(todo.begin(), todo.end(), [&](const UnitId& a, const UnitId& b) {
				const auto [aw, ah] = _size[a.key];
				const auto [bw, bh] = _size[b.key];
				return aw * ah > bw * bh;
			});
			_overflow.clear();
			for (const auto& id : todo) {
				const auto [w, h] = _size[id.key];
				if (const auto s = FirstFit(cells, w, h)) {
					Mark(cells, s->x, s->y, w, h, 1);
					placed.push_back({ id, s->x, s->y, w, h });
				} else {
					_overflow.push_back(id);
				}
			}
			_placed = std::move(placed);
			// Remembered = exactly what is placed now (G0: the grid never remembers a unit the game lacks).
			_remembered.clear();
			for (const auto& p : _placed) {
				_remembered[p.id] = { p.x, p.y };
			}
		}

		// Would `a_count` more units of a w x h item fit right now, on top of what is placed (floating and overflow
		// units also need room, so they count against it)? Used to refuse a pickup before it happens.
		bool CanFit(int a_w, int a_h, int a_count) const
		{
			if (a_count <= 0) {
				return true;
			}
			std::vector<uint8_t> cells(static_cast<size_t>(_w * _h), 0);
			for (const auto& p : _placed) {
				Mark(cells, p.x, p.y, p.w, p.h, 1);
			}
			// Units waiting for a spot get first claim on the room.
			std::vector<std::pair<int, int>> want;
			for (const auto& f : _floating) {
				want.push_back(SizeOf(f));
			}
			for (const auto& o : _overflow) {
				want.push_back(SizeOf(o));
			}
			for (int i = 0; i < a_count; ++i) {
				want.push_back({ (std::min)(a_w, _w), (std::min)(a_h, _h) });
			}
			std::stable_sort(want.begin(), want.end(), [](auto& a, auto& b) { return a.first * a.second > b.first * b.second; });
			for (const auto& [w, h] : want) {
				const auto s = FirstFit(cells, w, h);
				if (!s) {
					return false;
				}
				Mark(cells, s->x, s->y, w, h, 1);
			}
			return true;
		}

		// Pick a placed or overflow unit up onto the cursor. Its cells are freed.
		bool Lift(const UnitId a_id)  // by value: callers pass ids that live inside the vectors this edits
		{
			if (IsFloating(a_id)) {
				return true;
			}
			if (const auto it = FindPlaced(a_id); it != _placed.end()) {
				_lastSpot[a_id] = { it->x, it->y };
				_placed.erase(it);
				_remembered.erase(a_id);
				_floating.push_back(a_id);
				return true;
			}
			if (const auto it = std::find(_overflow.begin(), _overflow.end(), a_id); it != _overflow.end()) {
				_overflow.erase(it);
				_floating.push_back(a_id);
				return true;
			}
			return false;
		}

		// Put a floating (or placed) unit down with its top-left at x,y. Covering exactly one other unit swaps them
		// (that one is lifted onto the cursor), like Diablo 2.
		PlaceResult Place(const UnitId a_id, int a_x, int a_y, UnitId* a_swappedOut = nullptr)
		{
			if (!Known(a_id)) {
				return PlaceResult::kUnknown;
			}
			const auto [w, h] = SizeOf(a_id);
			if (a_x < 0 || a_y < 0 || a_x + w > _w || a_y + h > _h) {
				return PlaceResult::kOutOfBounds;
			}
			std::vector<UnitId> covered;
			for (const auto& p : _placed) {
				if (p.id == a_id) {
					continue;
				}
				if (a_x < p.x + p.w && p.x < a_x + w && a_y < p.y + p.h && p.y < a_y + h) {
					covered.push_back(p.id);
				}
			}
			if (covered.size() > 1) {
				return PlaceResult::kBlocked;
			}
			if (const auto it = FindPlaced(a_id); it != _placed.end()) {
				_placed.erase(it);
			}
			_floating.erase(std::remove(_floating.begin(), _floating.end(), a_id), _floating.end());
			_overflow.erase(std::remove(_overflow.begin(), _overflow.end(), a_id), _overflow.end());
			PlaceResult res = PlaceResult::kPlaced;
			if (covered.size() == 1) {
				const auto other = covered.front();
				const auto it = FindPlaced(other);
				_lastSpot[other] = { it->x, it->y };
				_placed.erase(it);
				_remembered.erase(other);
				_floating.push_back(other);
				if (a_swappedOut) {
					*a_swappedOut = other;
				}
				res = PlaceResult::kSwapped;
			}
			_placed.push_back({ a_id, a_x, a_y, w, h });
			_remembered[a_id] = { a_x, a_y };
			return res;
		}

		// Put a floating unit back: its last spot if free, else first fit, else overflow. Used when the menu closes
		// with something in hand, or a drop onto the world / an equip slot is refused.
		void Settle(const UnitId a_id)
		{
			if (!IsFloating(a_id)) {
				return;
			}
			_floating.erase(std::remove(_floating.begin(), _floating.end(), a_id), _floating.end());
			const auto [w, h] = SizeOf(a_id);
			std::vector<uint8_t> cells(static_cast<size_t>(_w * _h), 0);
			for (const auto& p : _placed) {
				Mark(cells, p.x, p.y, p.w, p.h, 1);
			}
			std::optional<Spot> s;
			if (const auto l = _lastSpot.find(a_id); l != _lastSpot.end() && Fits(cells, l->second.x, l->second.y, w, h)) {
				s = l->second;
			} else {
				s = FirstFit(cells, w, h);
			}
			if (s) {
				_placed.push_back({ a_id, s->x, s->y, w, h });
				_remembered[a_id] = *s;
			} else {
				_overflow.push_back(a_id);
			}
		}
		void SettleAll()
		{
			const auto f = _floating;
			for (const auto& id : f) {
				Settle(id);
			}
		}

		// Drop the memory of a unit (it left the pack: dropped, equipped, used up). The next Rebuild agrees anyway.
		void Forget(const UnitId a_id)
		{
			if (const auto it = FindPlaced(a_id); it != _placed.end()) {
				_placed.erase(it);
			}
			_floating.erase(std::remove(_floating.begin(), _floating.end(), a_id), _floating.end());
			_overflow.erase(std::remove(_overflow.begin(), _overflow.end(), a_id), _overflow.end());
			_remembered.erase(a_id);
		}

		// The last unit of a variant leaving shifts nothing; but units are numbered 0..n-1, so when one leaves from
		// the middle the highest index takes its spot's memory (so the stack the player sees doesn't jump).
		void Renumber(const std::string& a_key, int a_gone, int a_unitsBefore)
		{
			const UnitId last{ a_key, a_unitsBefore - 1 };
			const UnitId gone{ a_key, a_gone };
			if (a_gone == a_unitsBefore - 1) {
				return;
			}
			const auto rl = _remembered.find(last);
			Forget(gone);
			if (rl != _remembered.end()) {
				const Spot s = rl->second;
				_remembered.erase(last);
				_remembered[gone] = s;
			}
			if (IsFloating(last)) {
				std::replace(_floating.begin(), _floating.end(), last, gone);
			}
			std::replace(_overflow.begin(), _overflow.end(), last, gone);
		}

		const std::vector<Placed>& PlacedUnits() const { return _placed; }
		const std::vector<UnitId>& Floating() const { return _floating; }
		const std::vector<UnitId>& Overflow() const { return _overflow; }
		bool                       IsFloating(const UnitId& a_id) const { return std::find(_floating.begin(), _floating.end(), a_id) != _floating.end(); }
		bool                       Known(const UnitId& a_id) const { return _size.contains(a_id.key); }
		std::pair<int, int>        SizeOf(const UnitId& a_id) const
		{
			const auto it = _size.find(a_id.key);
			return it == _size.end() ? std::pair{ 1, 1 } : it->second;
		}
		// Over-encumbered: something carried has no spot (overflow or still in hand).
		bool Overfull() const { return !_overflow.empty(); }

		// Persistence: the remembered spots only (a save never stores what is carried - the game does that).
		const std::map<UnitId, Spot>& Remembered() const { return _remembered; }
		void                          SetRemembered(std::map<UnitId, Spot> a_r)
		{
			_remembered = std::move(a_r);
			_placed.clear();
			_floating.clear();
			_overflow.clear();
			_lastSpot.clear();
		}
		void Resize(int a_w, int a_h)
		{
			_w = (std::clamp)(a_w, 1, 64);
			_h = (std::clamp)(a_h, 1, 64);
		}

		// G1..G3 against the game's list. Returns an empty string when all hold, else the first broken one.
		std::string Validate(const std::vector<Need>& a_needs) const
		{
			std::map<UnitId, int> seen;
			std::vector<uint8_t>  cells(static_cast<size_t>(_w * _h), 0);
			for (const auto& p : _placed) {
				seen[p.id]++;
				if (p.x < 0 || p.y < 0 || p.x + p.w > _w || p.y + p.h > _h) {
					return "G2 out of bounds: " + p.id.Str();
				}
				for (int y = p.y; y < p.y + p.h; ++y) {
					for (int x = p.x; x < p.x + p.w; ++x) {
						if (cells[static_cast<size_t>(y * _w + x)]++) {
							return "G2 overlap at " + std::to_string(x) + "," + std::to_string(y) + ": " + p.id.Str();
						}
					}
				}
				const auto [w, h] = SizeOf(p.id);
				if (w != p.w || h != p.h) {
					return "G3 size changed: " + p.id.Str();
				}
			}
			for (const auto& f : _floating) {
				seen[f]++;
			}
			for (const auto& o : _overflow) {
				seen[o]++;
			}
			size_t expected = 0;
			for (const auto& n : a_needs) {
				if (n.units <= 0) {
					continue;
				}
				for (int i = 0; i < n.units; ++i) {
					++expected;
					const auto it = seen.find({ n.key, i });
					if (it == seen.end()) {
						return "G1 missing: " + UnitId{ n.key, i }.Str();
					}
					if (it->second != 1) {
						return "G1 duplicated: " + UnitId{ n.key, i }.Str();
					}
				}
			}
			if (seen.size() != expected) {
				return "G1 grid holds a unit the game does not";
			}
			return {};
		}

	private:
		std::vector<Placed>::iterator FindPlaced(const UnitId& a_id)
		{
			return std::find_if(_placed.begin(), _placed.end(), [&](const Placed& p) { return p.id == a_id; });
		}
		bool Fits(const std::vector<uint8_t>& a_cells, int a_x, int a_y, int a_w, int a_h) const
		{
			if (a_x < 0 || a_y < 0 || a_x + a_w > _w || a_y + a_h > _h) {
				return false;
			}
			for (int y = a_y; y < a_y + a_h; ++y) {
				for (int x = a_x; x < a_x + a_w; ++x) {
					if (a_cells[static_cast<size_t>(y * _w + x)]) {
						return false;
					}
				}
			}
			return true;
		}
		void Mark(std::vector<uint8_t>& a_cells, int a_x, int a_y, int a_w, int a_h, uint8_t a_v) const
		{
			for (int y = a_y; y < a_y + a_h; ++y) {
				for (int x = a_x; x < a_x + a_w; ++x) {
					a_cells[static_cast<size_t>(y * _w + x)] = a_v;
				}
			}
		}
		// Diablo 2 auto-place: columns left to right, top to bottom inside each column.
		std::optional<Spot> FirstFit(const std::vector<uint8_t>& a_cells, int a_w, int a_h) const
		{
			for (int x = 0; x + a_w <= _w; ++x) {
				for (int y = 0; y + a_h <= _h; ++y) {
					if (Fits(a_cells, x, y, a_w, a_h)) {
						return Spot{ x, y };
					}
				}
			}
			return std::nullopt;
		}

		int                                        _w, _h;
		std::map<std::string, std::pair<int, int>> _size;
		std::vector<Placed>                        _placed;
		std::vector<UnitId>                        _floating;
		std::vector<UnitId>                        _overflow;
		std::map<UnitId, Spot>                     _remembered;
		std::map<UnitId, Spot>                     _lastSpot;
	};
}
