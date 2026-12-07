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

#define PS_REC_ON(object) (ps_rec::g_on && ps_rec::watched(object))
