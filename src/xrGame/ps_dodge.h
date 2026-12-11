////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_dodge.h
//	Description : PS dodge manoeuvre of stalkers (STALKER 2 like), v2.
//	              One full-body manoeuvre played as the GLOBAL animation: entry (from the gait, any frame) -> low lunge pose ->
//	              reverse (another lunge to the other side, while being shot at, up to 3) -> exit to the crouch pose or back
//	              to the gait (same gait frame as the clip ends on). The NPC does not aim (spine/head aim rotations go to
//	              identity) and does not fire during the manoeuvre. The clips are in place; the engine moves the NPC along the
//	              clip table (dx, dy per frame in the NPC frame) instead of the path, checked against the AI graph.
//	              Clips: ps_lg_<run|walk>_e_<p|n>_<ff>_<slot>, ps_lg_r_<p|n>_<slot>, ps_lg_c_<p|n>_<slot>,
//	              ps_lg_g_<run|walk>_<p|n>_<slot>; tables: system ltx sections of the same name (frames, dx, dy[, resume]).
//	              Console: ps_dodge 0/1/2 (0 = upstream behaviour, 2 = + log). Lua: level.ps_dodge(id, side, pref) -> string,
//	              level.ps_dodge_stats() -> string; _G.ps_dodge_npc_fired(npc) is called on every NPC shot.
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

	LPCSTR request(u16 id, int side, int pref);
	LPCSTR stats();
	bool active(u16 id);

	// CStalkerAnimationManager
	bool global_override(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& global, MotionID& out);
	void after_global_play(CAI_Stalker& npc, CStalkerAnimationPair& global);
	void after_normal(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& torso, CStalkerAnimationPair& legs);
	// CMovementManager::move_along_path: true = the manoeuvre moved the NPC (dest_position), skip the path step
	bool move(u16 id, Fvector& dest_position);
	// CWeaponMagazined: an NPC fired
	void npc_fired(CObject* shooter);
}
