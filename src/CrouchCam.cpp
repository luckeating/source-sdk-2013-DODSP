#include "CrouchCam.h"

#include "Hull.h"
#include "Settings.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace Ashan::CrouchCam
{
	namespace
	{
		std::atomic<float> g_offset{ 0.0f };
		std::atomic<float> g_animEye{ 0.0f };
		std::atomic<float> g_sneakEyePub{ 86.0f };

		float g_blend = 0.0f;      // 0 = standing view, 1 = fully crouched view (eased with smoothstep)
		float g_baseEye = -1.0f;   // the animation's eye height, low-passed on the ground (< 0 = not seeded yet)
		float g_applied = 0.0f;    // offset we wrote into the skeleton root last time
		bool  g_warnedMismatch = false;
		bool  g_loggedFirst = false;

		void Apply(RE::FirstPersonState* a_state)
		{
			const auto& m = Settings::GetMovement();
			if (!m.crouchCamera || !a_state) {
				return;
			}
			auto* player = RE::PlayerCharacter::GetSingleton();
			if (!player) {
				return;
			}
			auto* root = player->GetInfoRuntimeData().firstPerson3D.get();
			auto* camBone = a_state->firstPersonCameraObj;
			if (!root || !camBone) {
				return;
			}

			const float dt = (std::clamp)(RE::GetSecondsSinceLastFrame(), 0.0f, 0.1f);
			const float feet = player->GetPositionZ();

			const bool crouched = Hull::IsCrouched();

			// Ease in and out over fCrouchCamTime seconds (Source's duck view takes 0.4 s).
			const float step = m.crouchCamTime > 0.001f ? dt / m.crouchCamTime : 1.0f;
			g_blend = crouched ? (std::min)(1.0f, g_blend + step) : (std::max)(0.0f, g_blend - step);
			const float s = g_blend * g_blend * (3.0f - 2.0f * g_blend);

			if (s <= 0.0f && g_applied <= 0.0f) {
				// Standing and nothing of ours applied: leave the skeleton to the game (probe value only).
				g_animEye.store(camBone->world.translate.z - root->world.translate.z);
				g_offset.store(0.0f);
				return;
			}

			// The game writes the root's local z = feet every frame. Accept either that or our own last write; anything
			// else means something else owns the root right now (cutscene, furniture...), so leave it alone.
			auto&      lz = root->local.translate.z;
			const bool fresh = std::abs(lz - feet) < 1.0f;
			const bool ours = std::abs(lz - (feet - g_applied)) < 1.0f;
			if (!fresh && !ours) {
				if (!g_warnedMismatch) {
					g_warnedMismatch = true;
					SKSE::log::info("crouch camera: 1st-person root local z {:.1f} is neither the feet ({:.1f}) nor feet - our offset ({:.1f}); not touching it",
						lz, feet, g_applied);
				}
				g_applied = 0.0f;
				g_offset.store(0.0f);
				return;
			}

			RE::NiUpdateData update{};
			update.time = 0.0f;
			update.flags.set(RE::NiUpdateData::Flag::kDisableCollision);

			// 0.1.16: measure THIS frame's pose. Refresh the skeleton's world positions first, then read the camera bone
			// above the root (offset-free: both carry the same root offset). 0.1.15 read last frame's world positions and
			// smoothed them, so a weapon draw's quick 86 <-> 120 pose swaps showed as a small bounce while moving.
			root->Update(update);
			const float animEye = camBone->world.translate.z - root->world.translate.z;
			g_animEye.store(animEye);

			// Pin the crouched view exactly: offset = this pose's eye - fCrouchEyeHeight, on the ground. In the air the
			// offset holds, so a crouch-jump still moves the view with the body.
			bool onGround = true;
			if (auto* ctrl = player->GetCharController()) {
				onGround = ctrl->context.currentState == RE::hkpCharacterStateType::kOnGround;
			}
			if (animEye > 20.0f && animEye < 200.0f && (onGround || g_baseEye < 0.0f)) {
				g_baseEye = animEye;
			}
			g_sneakEyePub.store(g_baseEye);

			const float offset = s * (std::max)(0.0f, g_baseEye - m.crouchEyeHeight);

			lz = feet - offset;
			g_applied = offset;
			g_offset.store(offset);
			root->Update(update);

			if (!g_loggedFirst && offset > 1.0f) {
				g_loggedFirst = true;
				SKSE::log::info("crouch camera: first lowering - anim eye {:.0f}, offset {:.1f}, camera bone now {:.0f} above the feet",
					animEye, offset, camBone->world.translate.z - feet);
			}
		}

		struct UpdateHook
		{
			static void thunk(RE::FirstPersonState* a_this, RE::BSTSmartPointer<RE::TESCameraState>& a_next)
			{
				Apply(a_this);
				func(a_this, a_next);
			}
			static inline REL::Relocation<decltype(thunk)> func;
		};
	}

	void Install()
	{
		const auto& m = Settings::GetMovement();
		if (!m.crouchCamera) {
			SKSE::log::info("crouch camera: off (bCrouchCamera = 0)");
			return;
		}
		REL::Relocation<std::uintptr_t> vtbl{ RE::VTABLE_FirstPersonState[0] };
		UpdateHook::func = vtbl.write_vfunc(0x3, UpdateHook::thunk);
		SKSE::log::info("crouch camera: FirstPersonState::Update hooked; crouched eye {:.0f} u, ease {:.2f} s", m.crouchEyeHeight, m.crouchCamTime);
	}

	float GetOffset() { return g_offset.load(); }
	float GetAnimEye() { return g_animEye.load(); }
	float GetSneakEye() { return g_sneakEyePub.load(); }
}
