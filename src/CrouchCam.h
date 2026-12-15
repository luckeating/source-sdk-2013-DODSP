#pragma once

// Stage 1g (0.1.14): crouch camera. While the crouch hull is in use, the whole 1st-person skeleton (camera bone + arms)
// is lowered so the eye sits at fCrouchEyeHeight above the feet (DM duck eye 28 HU = 50 u), inside the 64 u crouch hull.
//
// Why the whole skeleton: the camera is the "Camera1st [Cam1]" bone of the 1st-person skeleton and the arms are bones of
// the same skeleton, so lowering only the camera would raise the arms on screen (MOVEMENT_FINDINGS, crouch camera).
// Why every frame: the 0.1.13 probe showed the game rewrites the skeleton root's local position from the player's
// position every frame (local == player pos in all 68 samples; its parent sits at the world origin).
//
// Where: FirstPersonState::Update (vtable slot 3, ID 50724), before the original runs. That function reads the camera
// bone through GetTranslation (slot 5), so the lowered position is what the camera uses this frame.
namespace Ashan::CrouchCam
{
	// Hooks FirstPersonState::Update. Call once at plugin load.
	void Install();

	// For the probe: current skeleton offset (game units, >= 0), the animation's own eye height above the feet
	// (camera bone above the skeleton root, independent of our offset), and that eye height low-passed (what the
	// offset is measured from: crouched view = base - offset = fCrouchEyeHeight).
	// 0.2.0 duck-jump: the hull swapped in the air while the feet moved by the hull difference - jump the view blend
	// to the end state so the eye stays where it was (Source keeps the eye still through an in-air duck).
	void SnapCrouched(bool a_crouched);
	// 0.2.0 landing dip: kick the view down (a spring brings it back), u/s of the spring. Thread-safe.
	void Kick(float a_speed);
	// Total view offset from the extra effects (dip + stair smoothing), for the probe.
	float GetExtraOffset();

	float GetOffset();
	float GetAnimEye();
	float GetSneakEye();
}
