////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_hooks.h
//	Description : PS Lua hooks H2-H6 for the stalker combat AI.
//	              Every hook is OFF unless its bit is set in the console mask `ps_hooks`,
//	              so with the default mask (0) the engine behaves exactly as upstream.
//	              Bits: 1 EvaluateCover, 2 CoverInvalidate, 4 CoverBlockedByMember, 8 LookOut.
//	              H6 (operator weights) needs no engine code: Lua already has
//	              cast_planner(npc:motivation_action_manager():action(id)):action(op):set_weight(w).
////////////////////////////////////////////////////////////////////////////
#pragma once

class CAI_Stalker;

namespace ps_hooks
{
	enum
	{
		eEvaluateCover = 1 << 0,
		eCoverInvalidate = 1 << 1,
		eCoverBlockedByMember = 1 << 2,
		eLookOut = 1 << 3,
		eSmartCoverWait = 1 << 4,
	};

	extern int g_mask;
	extern int g_sc_pistols; // ps_sc_pistols: 1 = smart covers also with slot-2 weapons (pistols); engine: slot 3 only
	IC bool smart_cover_weapon_slot(u32 slot) { return slot == 3 || (g_sc_pistols && slot == 2); }
	// last unsilenced shot time (Device.dwTimeGlobal) per shooter id; 0 = none. Read from Lua: level.ps_last_shot(id)
	void note_shot(u16 id);
	u32 last_shot(u16 id);
	extern float g_block_radius; // ps_cover_block_radius: agent cover reservation radius (engine: 5 m)
	extern float g_detour_ratio; // ps_detour_ratio: share of squad members that may detour at once (engine: 0.5)

	IC bool on(int bit) { return (g_mask & bit) != 0; }

	// H2: _G.CAI_Stalker__EvaluateCover(npc, cover_pos, enemy_pos, engine_value, is_external) -> number|nil
	//     lower value = better (engine convention); nil keeps the engine value
	bool evaluate_cover(CAI_Stalker* npc, const Fvector& cover, const Fvector& enemy, float engine_value, bool external,
	                    float& result);
	// H3: _G.CAI_Stalker__CoverInvalidate(npc, reason) -> bool (false = keep the current cover)
	bool cover_invalidate(CAI_Stalker* npc, LPCSTR reason);
	// H4: _G.CAI_Stalker__CoverBlockedByMember(npc, blocker) -> bool (false = do not take the cover from npc)
	bool cover_blocked(CAI_Stalker* npc, CAI_Stalker* blocker);
	// H5: _G.CAI_Stalker__LookOut(npc) -> "engine" | "stay" | vector
	//     returns 0 engine, 1 stay, 2 point (written to `point`)
	int look_out(CAI_Stalker* npc, Fvector& point);
	// H9: _G.CAI_Stalker__SmartCoverWait(npc, engine_ms) -> ms. How long an NPC in a loophole keeps waiting for an
	//     enemy it does not see before it may leave (engine: ai_wait_in_smart_cover_time, 30 s fixed). Asked on entering
	//     the smart cover action and every time the enemy is seen again, so Lua can draw a new random value each time.
	u32 smart_cover_wait(CAI_Stalker* npc, u32 engine_ms);
}
