#include "Input.h"

#include "Settings.h"

#include <atomic>
#include <chrono>
#include <mutex>

namespace Ashan::Input
{
	namespace
	{
		std::atomic<bool>         g_jumpHeld{ false };
		std::atomic<bool>         g_jumpPress{ false };
		std::atomic<std::int64_t> g_jumpPressMs{ 0 };
		std::atomic<std::int64_t> g_jumpTimingMs{ 0 };
		std::atomic<int>          g_forceCrouch{ 0 };  // bit per owner

		std::atomic<bool>  g_ovOn{ false };
		std::atomic<float> g_ovFwd{ 0 }, g_ovSide{ 0 };
		std::atomic<bool>  g_ovJump{ false };
		std::atomic<int>   g_ovPace{ -1 };

		std::atomic<std::uint32_t> g_hotkey{ 0 };
		void (*g_hotkeyFn)() = nullptr;

		void NotePress()
		{
			const auto now = NowMs();
			g_jumpPress = true;
			g_jumpPressMs = now;
			g_jumpTimingMs = now;
		}

		class Watch : public RE::BSTEventSink<RE::InputEvent*>
		{
		public:
			static Watch* Get()
			{
				static Watch s;
				return &s;
			}
			RE::BSEventNotifyControl ProcessEvent(RE::InputEvent* const* a_event, RE::BSTEventSource<RE::InputEvent*>*) override
			{
				auto* ue = RE::UserEvents::GetSingleton();
				for (auto* e = a_event ? *a_event : nullptr; e && ue; e = e->next) {
					if (e->GetEventType() != RE::INPUT_EVENT_TYPE::kButton) {
						continue;
					}
					auto* b = e->AsButtonEvent();
					if (!b) {
						continue;
					}
					if (b->QUserEvent() == ue->jump) {
						if (b->IsDown()) {
							g_jumpHeld = true;
							if (!g_ovOn) {
								NotePress();
							}
						} else if (b->IsUp()) {
							g_jumpHeld = false;
						}
					}
					if (b->GetDevice() == RE::INPUT_DEVICE::kKeyboard && b->IsDown() && g_hotkey.load() != 0 &&
						b->GetIDCode() == g_hotkey.load() && g_hotkeyFn) {
						g_hotkeyFn();
					}
				}
				return RE::BSEventNotifyControl::kContinue;
			}
		};
	}

	std::int64_t NowMs()
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
	}

	bool Move(float& a_fwd, float& a_side)
	{
		if (g_ovOn) {
			a_fwd = g_ovFwd;
			a_side = g_ovSide;
			return true;
		}
		auto* pc = RE::PlayerControls::GetSingleton();
		auto* cm = RE::ControlMap::GetSingleton();
		if (!pc || !cm || !cm->IsMovementControlsEnabled()) {
			a_fwd = a_side = 0.0f;
			return false;
		}
		a_fwd = pc->data.moveInputVec.y;
		a_side = pc->data.moveInputVec.x;
		return true;
	}

	bool JumpHeld() { return g_ovOn ? g_ovJump.load() : g_jumpHeld.load(); }
	bool TakeJumpPress()
	{
		// A press counts for 200 ms: one made on the ground and never used must not fire later (grabbing a ladder).
		return g_jumpPress.exchange(false) && NowMs() - g_jumpPressMs.load() < 200;
	}
	void ClearJumpTiming() { g_jumpTimingMs = 0; }
	std::int64_t PeekJumpTimingMs() { return g_jumpTimingMs.load(); }
	std::int64_t LastJumpPressMs() { return g_jumpPressMs.load(); }
	std::int64_t TakeJumpTimingMs() { return g_jumpTimingMs.exchange(0); }

	bool CrouchWanted()
	{
		if (g_forceCrouch.load() != 0) {
			return true;
		}
		auto* player = RE::PlayerCharacter::GetSingleton();
		const auto* st = player ? player->AsActorState() : nullptr;
		return st && st->IsSneaking();
	}

	void ForceCrouch(int a_owner, bool a_on)
	{
		const int bit = 1 << a_owner;
		if (a_on) {
			g_forceCrouch.fetch_or(bit);
		} else {
			g_forceCrouch.fetch_and(~bit);
		}
	}

	int PaceOverride() { return g_ovOn ? g_ovPace.load() : -1; }

	void SetOverride(bool a_on, const Override& a_o)
	{
		g_ovFwd = a_o.fwd;
		g_ovSide = a_o.side;
		g_ovJump = a_o.jumpHeld;
		g_ovPace = a_o.pace;
		g_ovOn = a_on;
		if (!a_on) {
			ForceCrouch(1, false);
		}
	}
	bool Overridden() { return g_ovOn.load(); }

	void PressJump()
	{
		NotePress();
		// The game's own jump start (JumpHandler 42423 tail-jumps here with the player): sets jumpHeight and asks
		// the controller for the jumping state, so the jump runs through every hook a real one does.
		using Jump_t = void (*)(RE::Actor*);
		static REL::Relocation<Jump_t> jump{ REL::ID(37257) };
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			jump(player);
		}
	}

	void Install()
	{
		if (auto* dm = RE::BSInputDeviceManager::GetSingleton()) {
			dm->AddEventSink(Watch::Get());
			SKSE::log::info("input: watching the Jump key (press / hold)");
		}
	}

	void SetHotkey(std::uint32_t a_code, void (*a_fn)())
	{
		g_hotkeyFn = a_fn;
		g_hotkey = a_code;
	}
}
