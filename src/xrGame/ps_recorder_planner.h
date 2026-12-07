////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_recorder_planner.h
//	Description : PS recorder - action planner switch lines (BRAIN / COMBAT)
//	              state = the world properties the planner actually queried in its last search (id:value),
//	              plan  = the full operator chain it found. No extra evaluate() calls (Lua evaluators have side effects).
////////////////////////////////////////////////////////////////////////////
#pragma once
#include "ps_recorder.h"

template <typename _planner>
void ps_rec_planner_switch(const CObject* object, LPCSTR type, const _planner& planner, u32 from, u32 to, int vetoed)
{
	if (!PS_REC_ON(object))
		return;

	string2048 plan;
	plan[0] = 0;
	{
		u32 n = 0;
		for (auto I = planner.solution().begin(), E = planner.solution().end(); I != E && n < 32; ++I, ++n)
		{
			string16 item;
			xr_sprintf(item, n ? ",%u" : "%u", (u32)*I);
			xr_strcat(plan, item);
		}
	}

	string4096 state;
	state[0] = 0;
	{
		u32 n = 0;
		const auto& conditions = planner.current_state().conditions();
		for (auto I = conditions.begin(), E = conditions.end(); I != E && n < 160; ++I, ++n)
		{
			string32 item;
			xr_sprintf(item, n ? ",%u:%d" : "%u:%d", (u32)(*I).condition(), (*I).value() ? 1 : 0);
			xr_strcat(state, item);
		}
	}

	ps_rec::write(object->ID(), type, "from=%u\tto=%u\tveto=%d\tplan=%s\tstate=%s\tn_eval=%u",
		from, to, vetoed, plan, state, (u32)planner.evaluators().size());
}
