////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_dodge.h
//	Description : PS shot-driven dodge for stalkers.
//	              A dodge replaces ONLY the legs part animation for ~0.4-0.7 s (torso, arms, weapon keep the game aim
//	              animation, so every weapon slot stays correct). The clip is in place; the engine moves the NPC sideways
//	              along the clip's own per-frame table (the motion that keeps the planted foot in place) inside the normal
//	              path movement, and slows the forward speed while ducking. The clip starts on the current gait frame and
//	              ends upright on the gait; the locomotion resumes at that frame, so there is no pop and nothing to snap back.
//	              Clips: ps_dg_<run|walk>_<e|c>_<p|n>_<ff>  (e = entry from the gait, c = chain = starts ducked,
//	              p/n = sideways along +/- XFORM.i, ff = start frame of the gait cycle). Tables: system ltx section of the
//	              same name: frames, lat (m per frame, +i), duck (0..1 per frame).
//	              Console: ps_dodge 0/1 (default 0 = upstream behaviour). Lua: level.ps_dodge(id, side) -> string,
//	              level.ps_dodge_stats() -> string.
////////////////////////////////////////////////////////////////////////////
#pragma once

#include "../Include/xrRender/animation_motion.h"

class CAI_Stalker;
class CObject;
class CStalkerAnimationPair;
class IKinematicsAnimated;

namespace ps_dodge
{
	extern int g_enable;
	extern float g_speed_loss; // ps_dodge_speed_loss: forward speed factor at full duck = 1 - this (0.6)

	LPCSTR request(u16 id, int side);
	LPCSTR stats();

	// animation hooks (CStalkerAnimationManager)
	bool legs_override(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& legs, MotionID& out);
	void after_legs_play(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& legs);
	// movement hooks (CMovementManager::move_along_path)
	float time_scale(u16 id);
	void lateral(u16 id, Fvector& dest_position);
	void forget(u16 id);
	// an NPC fired (CWeaponMagazined): Lua _G.ps_dodge_npc_fired(npc) picks his enemy and asks for a dodge
	void npc_fired(CObject* shooter);
}
