////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_hooks.cpp
//	Description : PS Lua hooks H2-H6 (see ps_hooks.h)
////////////////////////////////////////////////////////////////////////////
#include "pch_script.h"
#include "ps_hooks.h"
#include "ps_recorder.h"
#include "ai_space.h"
#include "script_engine.h"
#include "script_game_object.h"
#include "ai/stalker/ai_stalker.h"

namespace ps_hooks
{
	int g_mask = 0;
	float g_block_radius = 5.f;
	float g_detour_ratio = 0.5f;

	bool evaluate_cover(CAI_Stalker* npc, const Fvector& cover, const Fvector& enemy, float engine_value, bool external,
	                    float& result)
	{
		::luabind::functor<::luabind::object> funct;
		if (!ai().script_engine().functor("_G.CAI_Stalker__EvaluateCover", funct))
			return (false);
		::luabind::object value = funct(npc->lua_game_object(), cover, enemy, engine_value, external);
		if (!value || value.type() != LUA_TNUMBER)
			return (false);
		result = ::luabind::object_cast<float>(value);
		return (true);
	}

	bool cover_invalidate(CAI_Stalker* npc, LPCSTR reason)
	{
		::luabind::functor<bool> funct;
		if (!ai().script_engine().functor("_G.CAI_Stalker__CoverInvalidate", funct))
			return (true);
		const bool allow = funct(npc->lua_game_object(), reason);
		if (!allow && PS_REC_ON(npc))
			ps_rec::write(npc->ID(), "HOOK", "hook=CoverInvalidate\treason=%s\tresult=keep", reason);
		return (allow);
	}

	bool cover_blocked(CAI_Stalker* npc, CAI_Stalker* blocker)
	{
		::luabind::functor<bool> funct;
		if (!ai().script_engine().functor("_G.CAI_Stalker__CoverBlockedByMember", funct))
			return (true);
		const bool allow = funct(npc->lua_game_object(), blocker->lua_game_object());
		if (!allow && PS_REC_ON(npc))
			ps_rec::write(npc->ID(), "HOOK", "hook=CoverBlockedByMember\tby=%u\tresult=keep", (u32)blocker->ID());
		return (allow);
	}

	int look_out(CAI_Stalker* npc, Fvector& point)
	{
		point.set(0.f, 0.f, 0.f);
		::luabind::functor<::luabind::object> funct;
		if (!ai().script_engine().functor("_G.CAI_Stalker__LookOut", funct))
			return (0);
		::luabind::object value = funct(npc->lua_game_object());
		int result = 0;
		if (value)
		{
			if (value.type() == LUA_TSTRING)
				result = xr_strcmp(::luabind::object_cast<LPCSTR>(value), "stay") ? 0 : 1;
			else if (value.type() == LUA_TUSERDATA)
			{
				point = ::luabind::object_cast<Fvector>(value);
				result = 2;
			}
		}
		if (result && PS_REC_ON(npc))
			ps_rec::write(npc->ID(), "HOOK", "hook=LookOut\tresult=%s\tpoint=%.1f,%.1f,%.1f", result == 1 ? "stay" : "point",
			              VPUSH(point));
		return (result);
	}

	u32 smart_cover_wait(CAI_Stalker* npc, u32 engine_ms)
	{
		::luabind::functor<float> funct;
		if (!ai().script_engine().functor("_G.CAI_Stalker__SmartCoverWait", funct))
			return (engine_ms);
		const float ms = funct(npc->lua_game_object(), float(engine_ms));
		if (!(ms >= 0.f) || ms > 600000.f)
			return (engine_ms);
		if (PS_REC_ON(npc))
			ps_rec::write(npc->ID(), "HOOK", "hook=SmartCoverWait\tms=%u", u32(ms));
		return (u32(ms));
	}

	int g_sc_pistols = 0;
	static xr_map<u16, u32> s_last_shot;
	void note_shot(u16 id) { s_last_shot[id] = Device.dwTimeGlobal; }
	u32 last_shot(u16 id)
	{
		xr_map<u16, u32>::const_iterator i = s_last_shot.find(id);
		return (i == s_last_shot.end()) ? 0 : (*i).second;
	}
}
