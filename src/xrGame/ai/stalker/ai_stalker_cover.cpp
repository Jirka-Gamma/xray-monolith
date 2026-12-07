////////////////////////////////////////////////////////////////////////////
//	Module 		: ai_stalker_cover.cpp
//	Created 	: 25.04.2006
//  Modified 	: 25.04.2006
//	Author		: Dmitriy Iassenev
//	Description : 
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "ai_stalker.h"
#include "../../ps_hooks.h"
#include "../../cover_point.h"
#include "../../cover_evaluators.h"
#include "../../ai_space.h"
#include "../../cover_manager.h"
#include "../../stalker_movement_restriction.h"
#include "../../level_graph.h"
#include "../../inventory_item.h"
#include "../../agent_member_manager.h"
#include "../../memory_manager.h"
#include "../../enemy_manager.h"
#include "../../stalker_movement_manager_smart_cover.h"
#include "../../smart_cover.h"
#include "../../smart_cover_planner_target_selector.h"
#include "../../smart_cover_animation_planner.h"
#include "../../script_game_object.h"
#include "../../stalker_decision_space.h"
#include "../../weapon.h"
#include "../../ps_recorder.h"

extern const float MIN_SUITABLE_ENEMY_DISTANCE = 3.f;

float g_ai_cover_search_near_radius = 10.f;
float g_ai_cover_search_far_radius  = 30.f;
float g_ai_cover_pistol_max_dist    = 10.f;
float g_ai_cover_shotgun_max_dist   = 5.f;
float g_ai_cover_sniper_min_dist    = 20.f;
float g_ai_cover_default_max_dist   = 20.f;

#ifdef _DEBUG
static int g_advance_search_count		= 0;
static int g_near_cover_search_count	= 0;
static int g_far_cover_search_count		= 0;
#endif // _DEBUG

void CAI_Stalker::subscribe_on_best_cover_changed(const on_best_cover_changed_delegate& delegate)
{
	VERIFY(m_cover_delegates.end() == std::find(m_cover_delegates.begin(),m_cover_delegates.end(),delegate));
	m_cover_delegates.push_back(delegate);
}

void CAI_Stalker::unsubscribe_on_best_cover_changed(const on_best_cover_changed_delegate& delegate)
{
	cover_delegates::iterator I = std::find(m_cover_delegates.begin(), m_cover_delegates.end(), delegate);
	VERIFY(I != m_cover_delegates.end());
	m_cover_delegates.erase(I);
}

void CAI_Stalker::on_best_cover_changed(const CCoverPoint* new_cover, const CCoverPoint* old_cover)
{
#if 0
	if (new_cover) {
		if (!new_cover->m_is_smart_cover)
			Msg							("[%6d][%s], now it is cover", Device.dwTimeGlobal, cName().c_str());
		else
			Msg							(
				"[%6d][%s], now it is smart cover %s",
				Device.dwTimeGlobal,
				cName().c_str(),
				static_cast<smart_cover::cover const *>(new_cover)->object().cName().c_str()
			);
	}
#endif

	cover_delegates::const_iterator I = m_cover_delegates.begin();
	cover_delegates::const_iterator E = m_cover_delegates.end();
	for (; I != E; ++I)
		(*I)(new_cover, old_cover);

	{
		::luabind::functor<void> funct;
		if (ai().script_engine().functor("_G.CAI_Stalker__OnBestCoverChanged", funct))
		{
			const bool is_smart = new_cover && new_cover->m_is_smart_cover;
			LPCSTR cover_name = "";
			if (is_smart)
				cover_name = *static_cast<smart_cover::cover const*>(new_cover)->object().cName();
			funct(lua_game_object(), new_cover ? &new_cover->position() : nullptr, is_smart, cover_name);
		}
	}
}

void CAI_Stalker::compute_enemy_distances(float& minimum_enemy_distance, float& maximum_enemy_distance)
{
	minimum_enemy_distance = MIN_SUITABLE_ENEMY_DISTANCE;
	maximum_enemy_distance = 170.f;

	if (best_weapon())
	{
		int weapon_type = best_weapon()->object().ef_weapon_type();
		switch (weapon_type)
		{
			// pistols
		case 5:
			maximum_enemy_distance = g_ai_cover_pistol_max_dist;
			break;
			// shotguns
		case 9:
			maximum_enemy_distance = g_ai_cover_shotgun_max_dist;
			break;
			// sniper rifles
		case 11:
		case 12:
			if (g_ai_cover_sniper_min_dist > 0.f)
				minimum_enemy_distance = g_ai_cover_sniper_min_dist;
			break;
		default:
			maximum_enemy_distance = g_ai_cover_default_max_dist;
			break;
		}
	}

	{
		::luabind::functor<float> min_funct;
		if (ai().script_engine().functor("_G.CAI_Stalker__GetMinCombatDist", min_funct))
		{
			float result = min_funct(lua_game_object(), minimum_enemy_distance);
			if (_valid(result) && result >= 0.f)
				minimum_enemy_distance = result;
			else
				ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
				                                "CAI_Stalker [%s]: _g.CAI_Stalker__GetMinCombatDist returned invalid value %f, ignoring",
				                                *cName(), result);
		}
	}
	{
		::luabind::functor<float> max_funct;
		if (ai().script_engine().functor("_G.CAI_Stalker__GetMaxCombatDist", max_funct))
		{
			float result = max_funct(lua_game_object(), maximum_enemy_distance);
			if (_valid(result) && result >= 0.f)
				maximum_enemy_distance = result;
			else
				ai().script_engine().script_log(ScriptStorage::eLuaMessageTypeError,
				                                "CAI_Stalker [%s]: _g.CAI_Stalker__GetMaxCombatDist returned invalid value %f, ignoring",
				                                *cName(), result);
		}
	}

    if (minimum_enemy_distance > maximum_enemy_distance)
        std::swap(minimum_enemy_distance, maximum_enemy_distance);
}

const CCoverPoint* CAI_Stalker::find_best_cover(const Fvector& position_to_cover_from)
{
#ifdef _DEBUG
	//	Msg									("* [%6d][%s] search for new cover performed",Device.dwTimeGlobal,*cName());
#endif
#ifdef _DEBUG
	++g_near_cover_search_count;
#endif
	float minimum_enemy_distance, maximum_enemy_distance;
	compute_enemy_distances(minimum_enemy_distance, maximum_enemy_distance);
	m_ps_cover_dmin = minimum_enemy_distance;
	m_ps_cover_dmax = maximum_enemy_distance;

	if (!best_weapon())
		m_ce_best->can_use_smart_covers(false);
	else
	{
		CWeapon* weapon = smart_cast<CWeapon*>(best_weapon());
		if (!weapon)
			m_ce_best->can_use_smart_covers(false);
		else
		{
			if (weapon->BaseSlot() != INV_SLOT_3)
				m_ce_best->can_use_smart_covers(false);
			else
				m_ce_best->can_use_smart_covers(true);
		}
	}

	m_ce_best->setup(position_to_cover_from, minimum_enemy_distance, maximum_enemy_distance, minimum_enemy_distance);
	const CCoverPoint* point = ai().cover_manager().best_cover(Position(), g_ai_cover_search_near_radius, *m_ce_best,
	                                                           CStalkerMovementRestrictor(this, true));
	if (point)
		return (point);

#ifdef _DEBUG
	++g_far_cover_search_count;
#endif
	m_ce_best->setup(position_to_cover_from, minimum_enemy_distance, maximum_enemy_distance, minimum_enemy_distance);
	point = ai().cover_manager().best_cover(Position(), g_ai_cover_search_far_radius, *m_ce_best, CStalkerMovementRestrictor(this, true));
	return (point);
}

float CAI_Stalker::best_cover_value(const Fvector& position_to_cover_from)
{
	m_ce_best->setup(position_to_cover_from, MIN_SUITABLE_ENEMY_DISTANCE, 170.f, MIN_SUITABLE_ENEMY_DISTANCE);
	m_ce_best->initialize(Position(), true);
	m_ce_best->evaluate(m_best_cover, CStalkerMovementRestrictor(this, true).weight(m_best_cover));
	return (m_ce_best->best_value());
}

void CAI_Stalker::best_cover_can_try_advance()
{
	if (!m_best_cover_actual)
		return;

	if (m_best_cover_advance_cover == m_best_cover)
		return;

	m_best_cover_can_try_advance = true;
}

void CAI_Stalker::update_best_cover_actuality(const Fvector& position_to_cover_from)
{
	if (!m_best_cover_actual)
		return;

	if (!m_best_cover)
	{
		m_best_cover_actual = false;
		m_ps_cover_reason = "none";
		return;
	}

	if (m_best_cover->m_is_smart_cover)
	{
		float value;
		smart_cover::cover const* cover = static_cast<smart_cover::cover const*>(m_best_cover);
		smart_cover::loophole* loophole = cover->best_loophole(position_to_cover_from, value, false,
		                                                       movement().current_params().cover() == m_best_cover);
		if (!loophole)
		{
			m_ce_best->invalidate();
			m_best_cover_actual = false;
			m_ps_cover_reason = "smart_no_loophole";
			return;
		}
	}

	if (m_best_cover->position().distance_to_sqr(position_to_cover_from) < _sqr(MIN_SUITABLE_ENEMY_DISTANCE) &&
		ps_cover_invalidate("enemy_close"))
	{
#if 0//def _DEBUG
		Msg								("* [%6d][%s] enemy too close",Device.dwTimeGlobal,*cName());
#endif
		return;
	}

	float cover_value = best_cover_value(position_to_cover_from);
	if (cover_value >= m_best_cover_value + 1.f && ps_cover_invalidate("worse"))
	{
#if 0//def _DEBUG
		Msg								("* [%6d][%s] cover became too bad",Device.dwTimeGlobal,*cName());
#endif
		return;
	}

	//	if (cover_value >= 1.5f*m_best_cover_value) {
	//		m_best_cover_actual				= false;
	//		Msg								("* [%6d][%s] cover became too bad2",Device.dwTimeGlobal,*cName());
	//		return;
	//	}

	if (false) //!m_best_cover_can_try_advance)
		return;

	if (m_best_cover_advance_cover == m_best_cover)
		return;

	m_best_cover_advance_cover = m_best_cover;
	m_best_cover_can_try_advance = false;

#ifdef _DEBUG
	//	Msg									("* [%6d][%s] advance search performed",Device.dwTimeGlobal,*cName());
#endif
#ifdef _DEBUG
	++g_advance_search_count;
#endif
	m_ce_best->setup(position_to_cover_from, MIN_SUITABLE_ENEMY_DISTANCE, 170.f, MIN_SUITABLE_ENEMY_DISTANCE);
	const CCoverPoint* ps_old_cover = m_best_cover;
	m_best_cover = ai().cover_manager().
	                    best_cover(Position(), 10.f, *m_ce_best, CStalkerMovementRestrictor(this, true));
	if (PS_REC_ON(this) && m_best_cover != ps_old_cover)
	{
		// the "advance" step replaces the cover silently (no on_best_cover_changed, no Lua veto)
		Fvector o = ps_old_cover ? ps_old_cover->position() : Fvector().set(0, 0, 0);
		Fvector n = m_best_cover ? m_best_cover->position() : Fvector().set(0, 0, 0);
		ps_rec::write(ID(), "COVER", "reason=advance\tchanged=1\tveto=0\told=%.1f,%.1f,%.1f\tnew=%.1f,%.1f,%.1f\tenemy=%.1f,%.1f,%.1f",
			o.x, o.y, o.z, n.x, n.y, n.z, position_to_cover_from.x, position_to_cover_from.y, position_to_cover_from.z);
	}
}

const CCoverPoint* CAI_Stalker::best_cover(const Fvector& position_to_cover_from)
{
	//	shared_str const					&cover_id = movement().current_params().cover_id();
	//	if (cover_id != "")
	//		return							(ai().cover_manager().smart_cover(cover_id));

	update_best_cover_actuality(position_to_cover_from);

	if (m_best_cover_actual)
	{
		agent_manager().member().member(this).cover(m_best_cover);
		return (m_best_cover);
	}

	m_best_cover_actual = true;

	static thread_local ps_rec::cover_collector ps_collector;
	const bool ps_on = PS_REC_ON(this);
	if (ps_on)
	{
		ps_collector.reset();
		ps_rec::g_cover_collector = &ps_collector;
	}
	const CCoverPoint* best_cover = find_best_cover(position_to_cover_from);
	ps_rec::g_cover_collector = 0;
	const CCoverPoint* ps_old_cover = m_best_cover;
	bool ps_veto = false;
	if (best_cover != m_best_cover)
	{
		// Let Lua veto replacing the held cover before on_best_cover_changed clears the cover props.
		// allow = false keeps m_best_cover. Only when a cover is already held; no functor means allow.
		bool allow = true;
		if (m_best_cover)
		{
			luabind::functor<bool> repick_funct;
			if (ai().script_engine().functor("_G.CAI_Stalker__AllowCoverRepick", repick_funct))
				allow = repick_funct(lua_game_object());
		}
		ps_veto = !allow;
		if (allow)
		{
			on_best_cover_changed(best_cover, m_best_cover);
			m_best_cover = best_cover;
			m_best_cover_advance_cover = 0;
			m_best_cover_can_try_advance = false;
		}
	}

	m_best_cover_value = m_best_cover ? best_cover_value(position_to_cover_from) : flt_max;

	if (ps_on)
	{
		Fvector o = ps_old_cover ? ps_old_cover->position() : Fvector().set(0, 0, 0);
		Fvector n = best_cover ? best_cover->position() : Fvector().set(0, 0, 0);
		string1024 top;
		top[0] = 0;
		for (u32 i = 0; i < ps_collector.count; ++i)
		{
			const ps_rec::cover_candidate& c = ps_collector.top[i];
			string256 item;
			xr_sprintf(item, "%s%.1f,%.1f,%.1f:%.2f(c%.2f+n%.0f+a%.0f)/w%.2f", i ? ";" : "", c.position.x, c.position.y,
				c.position.z, c.value, c.cover, c.neighbour, c.ally, c.weight);
			xr_strcat(top, item);
		}
		ps_rec::write(ID(), "COVER",
			"reason=%s\tchanged=%d\tveto=%d\told=%.1f,%.1f,%.1f\tnew=%.1f,%.1f,%.1f\tvalue=%.2f\tdmin=%.1f\tdmax=%.1f\tenemy=%.1f,%.1f,%.1f\tsmart=%d\tseen=%u\trej_band=%u\trej_threat=%u\ttop=%s",
			m_ps_cover_reason, best_cover != ps_old_cover ? 1 : 0, ps_veto ? 1 : 0, o.x, o.y, o.z, n.x, n.y, n.z,
			m_best_cover_value == flt_max ? -1.f : m_best_cover_value, m_ps_cover_dmin, m_ps_cover_dmax,
			position_to_cover_from.x, position_to_cover_from.y, position_to_cover_from.z,
			best_cover && best_cover->m_is_smart_cover ? 1 : 0, ps_collector.seen, ps_collector.rejected_band,
			ps_collector.rejected_threat, top);
	}
	m_ps_cover_reason = "-";

	agent_manager().member().member(this).cover(m_best_cover);

	return (m_best_cover);
}

void CAI_Stalker::on_restrictions_change()
{
	inherited::on_restrictions_change();
	ps_cover_invalidate("restrictions");
#ifdef _DEBUG
	Msg									("* [%6d][%s] on_restrictions_change",Device.dwTimeGlobal,*cName());
#endif
}

void CAI_Stalker::on_enemy_change(const CEntityAlive* enemy)
{
	inherited::on_enemy_change(enemy);
	m_item_actuality = false;
	ps_cover_invalidate("enemy_change");
#ifdef _DEBUG
	//	Msg									("* [%6d][%s] on_enemy_change",Device.dwTimeGlobal,*cName());
#endif
}

void CAI_Stalker::on_danger_location_add(const CDangerLocation& location)
{
	const bool in_open = !m_best_cover;
	const bool cover_threatened = !in_open &&
		m_best_cover->position().distance_to_sqr(location.position()) <= _sqr(location.m_radius);

	if (cover_threatened)
	{
#ifdef _DEBUG
		//		Msg								("* [%6d][%s] on_danger_add",Device.dwTimeGlobal,*cName());
#endif
		ps_cover_invalidate("danger_add");
	}

	{
		::luabind::functor<void> funct;
		if (ai().script_engine().functor("_G.CAI_Stalker__OnDangerLocationAdd", funct))
			funct(lua_game_object(), location.position(), location.m_radius, in_open, cover_threatened);
	}
}

void CAI_Stalker::on_danger_location_remove(const CDangerLocation& location)
{
	if (!m_best_cover)
	{
		if (Position().distance_to_sqr(location.position()) <= _sqr(location.m_radius))
		{
#ifdef _DEBUG
			//			Msg							("* [%6d][%s] on_danger_remove",Device.dwTimeGlobal,*cName());
#endif
			ps_cover_invalidate("danger_remove");
		}

		return;
	}

	if (m_best_cover->position().distance_to_sqr(location.position()) <= _sqr(location.m_radius))
	{
#ifdef _DEBUG
		//		Msg								("* [%6d][%s] on_danger_remove",Device.dwTimeGlobal,*cName());
#endif
		ps_cover_invalidate("danger_remove");
	}
}

void CAI_Stalker::on_cover_blocked(const CCoverPoint* cover)
{
#ifdef _DEBUG
	//	Msg									("* [%6d][%s] cover is blocked",Device.dwTimeGlobal,*cName());
#endif
	ps_cover_invalidate("blocked_by_member");
}

bool CAI_Stalker::ps_cover_invalidate(LPCSTR reason)
{
	// PS hook H3: let Lua keep the current cover instead of re-searching on every event
	if (ps_hooks::on(ps_hooks::eCoverInvalidate) && m_best_cover && !ps_hooks::cover_invalidate(this, reason))
		return (false);
	m_best_cover_actual = false;
	m_ps_cover_reason = reason;
	return (true);
}

void CAI_Stalker::best_cover_invalidate()
{
	m_best_cover_actual = false;
	m_ps_cover_reason = "invalidate_call";
}

bool CAI_Stalker::use_smart_covers_only() const
{
	VERIFY(m_ce_best);
	return (m_ce_best->use_smart_covers_only());
}

void CAI_Stalker::use_smart_covers_only(bool value)
{
	VERIFY(m_ce_best);
	m_ce_best->use_smart_covers_only(value);
}
