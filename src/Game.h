#pragma once

// Small calls into the game that several modules share (one owner each).
namespace Ashan::Game
{
	// The top-left message line (RE::DebugNotification, ID 52933).
	inline void Notify(const std::string& a_text)
	{
		using func_t = void (*)(const char*, const char*, bool);
		static REL::Relocation<func_t> func{ REL::ID(52933) };
		func(a_text.c_str(), nullptr, true);
	}
}
