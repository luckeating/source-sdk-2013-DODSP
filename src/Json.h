#pragma once

// A tiny JSON writer for the game -> page pushes (no parsing: the page sends plain "verb|arg|arg" strings).
#include <cstdio>
#include <string>
#include <string_view>

namespace Ashan::Json
{
	inline void Esc(std::string& a_out, std::string_view a_s)
	{
		a_out += '"';
		for (const char c : a_s) {
			switch (c) {
			case '"':
				a_out += "\\\"";
				break;
			case '\\':
				a_out += "\\\\";
				break;
			case '\n':
				a_out += "\\n";
				break;
			case '\r':
				break;
			case '\t':
				a_out += "\\t";
				break;
			default:
				if (static_cast<unsigned char>(c) < 0x20) {
					char b[8];
					std::snprintf(b, sizeof(b), "\\u%04x", c);
					a_out += b;
				} else {
					a_out += c;
				}
			}
		}
		a_out += '"';
	}

	// Object builder: Obj o; o.s("name", x).n("w", 2).raw("items", "[...]"); o.str()
	class Obj
	{
	public:
		Obj& s(std::string_view a_k, std::string_view a_v)
		{
			Key(a_k);
			Esc(_b, a_v);
			return *this;
		}
		Obj& n(std::string_view a_k, double a_v)
		{
			Key(a_k);
			char buf[32];
			if (a_v == static_cast<long long>(a_v)) {
				std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(a_v));
			} else {
				std::snprintf(buf, sizeof(buf), "%.4g", a_v);
			}
			_b += buf;
			return *this;
		}
		Obj& b(std::string_view a_k, bool a_v)
		{
			Key(a_k);
			_b += a_v ? "true" : "false";
			return *this;
		}
		Obj& raw(std::string_view a_k, std::string_view a_json)
		{
			Key(a_k);
			_b += a_json.empty() ? std::string_view("null") : a_json;
			return *this;
		}
		std::string str() const { return _b + "}"; }

	private:
		void Key(std::string_view a_k)
		{
			_b += _first ? "" : ",";
			_first = false;
			Esc(_b, a_k);
			_b += ':';
		}
		std::string _b{ "{" };
		bool        _first{ true };
	};

	class Arr
	{
	public:
		Arr& raw(std::string_view a_json)
		{
			_b += _first ? "" : ",";
			_first = false;
			_b += a_json.empty() ? std::string_view("null") : a_json;
			return *this;
		}
		std::string str() const { return _b + "]"; }
		bool        empty() const { return _first; }

	private:
		std::string _b{ "[" };
		bool        _first{ true };
	};
}
