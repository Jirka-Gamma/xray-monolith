#include "stdafx.h"
#include "ps_group.h"
#include "agent_manager.h"
#include "agent_member_manager.h"
#include "member_order.h"
#include "ai/stalker/ai_stalker.h"

namespace ps_group
{
int g_mode = 0;
float g_base_ms = 1000.f;
float g_per_m_ms = 20.f;
float g_range = 60.f;

namespace
{
struct key_t
{
	const CAgentManager* a;
	u16 id;
	bool operator<(const key_t& o) const { return a < o.a || (a == o.a && id < o.id); }
};
xr_map<key_t, u32> s_first;   // first time anyone in the group knew the object
u32 s_shared = 0, s_held = 0, s_out_of_range = 0, s_last_clean = 0;
}

MemorySpace::squad_mask_type allowed(CAgentManager& agent, u16 id, MemorySpace::squad_mask_type known,
                                     MemorySpace::squad_mask_type candidates)
{
	if (!g_mode)
		return candidates;
	const u32 now = Device.dwTimeGlobal;
	if (now - s_last_clean > 30000)
	{
		s_last_clean = now;
		for (auto it = s_first.begin(); it != s_first.end();)
			it = (now - it->second > 300000) ? s_first.erase(it) : std::next(it);
	}
	const key_t k = {&agent, id};
	auto f = s_first.find(k);
	if (f == s_first.end())
		f = s_first.insert(std::make_pair(k, now)).first;
	const float elapsed = float(now - f->second);

	const auto& members = agent.member().members();
	MemorySpace::squad_mask_type add = 0;
	for (u32 j = 0; j < members.size(); ++j)
	{
		const MemorySpace::squad_mask_type bj = MemorySpace::squad_mask_type(1) << j;
		if (!(candidates & bj) || (known & bj))
			continue;
		const Fvector& pj = members[j]->object().Position();
		float best = flt_max;
		for (u32 i = 0; i < members.size(); ++i)
		{
			const MemorySpace::squad_mask_type bi = MemorySpace::squad_mask_type(1) << i;
			if (!(known & bi))
				continue;
			best = _min(best, pj.distance_to(members[i]->object().Position()));
		}
		if (best > g_range)
		{
			++s_out_of_range;
			continue;
		}
		if (elapsed >= g_base_ms + g_per_m_ms * best)
		{
			add |= bj;
			++s_shared;
		}
		else
			++s_held;
	}
	return add;
}

LPCSTR stats()
{
	static string256 buf;
	xr_sprintf(buf, "mode=%d base=%.0f per_m=%.0f range=%.0f | shared=%u held=%u out_of_range=%u tracked=%u", g_mode, g_base_ms,
	           g_per_m_ms, g_range, s_shared, s_held, s_out_of_range, (u32)s_first.size());
	return buf;
}
}
