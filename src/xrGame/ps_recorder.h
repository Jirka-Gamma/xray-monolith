////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_recorder.h
//	Description : PS combat "flight recorder": one TSV file per session in $app_data_root$,
//	              line = t_ms <TAB> npc_id <TAB> type <TAB> key=value ...  (see PS_engine_recorder_SPEC.md)
//	              Off by default; one flag test when off.
////////////////////////////////////////////////////////////////////////////
#pragma once

class CObject;

namespace ps_rec
{
	extern int		g_on;		// ps_rec 0/1
	extern int		g_frame;	// ps_rec_frame: per-frame AIM lines
	extern int		g_ticks;	// ps_rec_ticks: TICK lines (schedule updates)
	extern float	g_radius;	// ps_rec_radius: watch NPCs within this distance of the actor when no id list is set

	bool			watched		(u16 id, const Fvector& position);
	bool			watched		(const CObject* object);
	void			write		(u16 id, LPCSTR type, LPCSTR format, ...);
	void			set_ids		(LPCSTR list);
	LPCSTR			ids_string	();
	void			flush		();
	void			stop		();
}

namespace ps_rec
{
	// cover search breakdown for one watched NPC (set only around its find_best_cover)
	struct cover_candidate
	{
		Fvector	position;
		float	value;		// final value (lower = better)
		float	cover;		// min(high, low) cover byte in the enemy direction
		float	neighbour;	// +10 when the node has a neighbour towards the enemy
		float	ally;		// +1000 per teammate within 1.5 m
		float	weight;		// restrictor weight (danger / reserved covers)
	};

	struct cover_collector
	{
		u32				seen;
		u32				rejected_band;		// outside min/max enemy distance
		u32				rejected_threat;	// threat on the way
		u32				count;
		cover_candidate	top[5];

		void reset() { seen = rejected_band = rejected_threat = count = 0; }
		void add(const Fvector& position, float value, float cover, float neighbour, float ally, float weight)
		{
			cover_candidate c;
			c.position = position; c.value = value; c.cover = cover; c.neighbour = neighbour; c.ally = ally; c.weight = weight;
			u32 i = count < 5 ? count++ : 5;
			if (i == 5)
			{
				if (value >= top[4].value)
					return;
				i = 4;
			}
			while (i > 0 && top[i - 1].value > value)
			{
				top[i] = top[i - 1];
				--i;
			}
			top[i] = c;
		}
	};

	extern thread_local cover_collector* g_cover_collector;
}

#define PS_REC_ON(object) (ps_rec::g_on && ps_rec::watched(object))
