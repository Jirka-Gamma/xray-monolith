////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_dodge.cpp
//	Description : PS shot-driven dodge (see ps_dodge.h)
////////////////////////////////////////////////////////////////////////////
#include "pch_script.h"
#include "ps_dodge.h"
#include "ai/stalker/ai_stalker.h"
#include "stalker_animation_manager.h"
#include "stalker_animation_pair.h"
#include "stalker_movement_manager_smart_cover.h"
#include "detail_path_manager.h"
#include "restricted_object.h"
#include "ai_space.h"
#include "level_graph.h"
#include "ai_object_location.h"
#include "script_engine.h"
#include "script_game_object.h"
#include "Level.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_blend.h"

namespace ps_dodge
{
	int g_enable = 0;
	float g_speed_loss = 0.6f;

	static const int ND = 12;          // frames of the sideways part of a unit (a chain may start from here on)
	static const float FPS = 30.f;
	static const float FAST = 10.f;    // accrue/falloff of the hand-over back to the gait (0.1 s)

	struct Tab
	{
		int frames;
		xr_vector<float> lat;   // m per frame along +XFORM.i
		xr_vector<float> cum;   // cumulative lat at the start of frame i (size frames+1)
		xr_vector<float> duck;  // 0..1
	};
	static xr_map<shared_str, Tab*> s_tabs;

	static const Tab* tab(LPCSTR name)
	{
		shared_str key(name);
		xr_map<shared_str, Tab*>::iterator it = s_tabs.find(key);
		if (it != s_tabs.end())
			return (*it).second;
		Tab* t = 0;
		if (pSettings->section_exist(name) && pSettings->line_exist(name, "frames") && pSettings->line_exist(name, "lat") &&
			pSettings->line_exist(name, "duck"))
		{
			t = xr_new<Tab>();
			t->frames = pSettings->r_s32(name, "frames");
			LPCSTR sl = pSettings->r_string(name, "lat");
			LPCSTR sd = pSettings->r_string(name, "duck");
			string64 buf;
			const int nl = _GetItemCount(sl), nd = _GetItemCount(sd);
			for (int i = 0; i < t->frames; ++i)
			{
				t->lat.push_back(i < nl ? (float)atof(_GetItem(sl, i, buf)) : 0.f);
				t->duck.push_back(i < nd ? (float)atof(_GetItem(sd, i, buf)) : 0.f);
			}
			t->cum.push_back(0.f);
			for (int i = 0; i < t->frames; ++i)
				t->cum.push_back(t->cum.back() + t->lat[i]);
			if (t->frames < ND + 1)
			{
				xr_delete(t);
				t = 0;
			}
		}
		s_tabs.insert(mk_pair(key, t));
		return t;
	}

	struct State
	{
		int base;        // 0 run, 1 walk
		int n;           // gait frames per cycle
		int f0;          // gait frame at the clip start
		int side;        // +1 / -1 along axis
		Fvector axis;    // XFORM.i at the request (horizontal)
		bool chain;
		MotionID motion;
		const Tab* t;
		bool started;
		bool ending;
		float k;         // clip frame
		float applied;   // lateral already applied, m (signed along axis)
		bool queued;
		int queued_side;
		u32 t0;
		float resume;    // gait phase 0..1 to resume at
	};
	static xr_map<u16, State> s_st;
	static u32 s_started = 0, s_chain = 0, s_queued = 0, s_ended = 0, s_rejected = 0, s_timeout = 0, s_blocked = 0;

	static const char* s_base_name[2] = {"norm_run_fwd_0", "norm_walk_fwd_0"};
	static const char* s_base_tag[2] = {"run", "walk"};
	static const int s_base_n[2] = {21, 30};

	static int gait_of(IKinematicsAnimated* ka, const MotionID& m)
	{
		for (int b = 0; b < 2; ++b)
		{
			MotionID id = ka->ID_Cycle_Safe(s_base_name[b]);
			if (id.valid() && id == m)
				return b;
		}
		return -1;
	}

	static bool clip(IKinematicsAnimated* ka, int base, bool chain, int side, int f0, MotionID& m, const Tab*& t)
	{
		string64 name;
		xr_sprintf(name, "ps_dg_%s_%c_%c_%02d", s_base_tag[base], chain ? 'c' : 'e', side > 0 ? 'p' : 'n', f0);
		m = ka->ID_Cycle_Safe(name);
		if (!m.valid())
			return false;
		t = tab(name);
		return t != 0;
	}

	// free sideways? level graph straight line, restrictors (anomalies are out-restrictors), static geometry rays
	static bool free_side(CAI_Stalker& npc, const Fvector& axis, int side, float dist)
	{
		Fvector dir;
		dir.mul(axis, (float)side);
		const Fvector& p0 = npc.Position();
		Fvector p1;
		p1.mad(p0, dir, dist + 0.25f);
		CLevelGraph& g = ai().level_graph();
		if (!g.valid_vertex_position(p1))
			return false;
		const u32 v1 = g.vertex_id(p1);
		if (!g.valid_vertex_id(v1))
			return false;
		if (!g.check_vertex_in_direction(npc.ai_location().level_vertex_id(), p0, v1))
			return false;
		if (!npc.movement().restrictions().accessible(p1))
			return false;
		for (int i = 0; i < 2; ++i)
		{
			Fvector s = p0;
			s.y += i ? 1.2f : 0.5f;
			collide::rq_result R;
			if (Level().ObjectSpace.RayPick(s, dir, dist + 0.35f, collide::rqtStatic, R, &npc))
				return false;
		}
		return true;
	}

	static void start(State& st, CAI_Stalker& npc, IKinematicsAnimated* ka, int base, int f0, int side, bool chain,
	                  const MotionID& m, const Tab* t)
	{
		st.base = base;
		st.n = s_base_n[base];
		st.f0 = f0;
		st.side = side;
		st.chain = chain;
		st.motion = m;
		st.t = t;
		st.started = false;
		st.ending = false;
		st.k = 0.f;
		st.applied = 0.f;
		st.queued = false;
		st.t0 = Device.dwTimeGlobal;
		if (g_enable > 1)
			Msg("# [ps_dodge] %s %u %s f0=%d side=%d travel=%.2f", chain ? "chain" : "start", npc.ID(), s_base_tag[base], f0,
			    side, t->cum.back());
	}

	LPCSTR request(u16 id, int side)
	{
		if (!g_enable)
			return "off";
		CObject* O = Level().Objects.net_Find(id);
		CAI_Stalker* npc = smart_cast<CAI_Stalker*>(O);
		if (!npc || !npc->g_Alive())
			return "no_npc";
		IKinematicsAnimated* ka = smart_cast<IKinematicsAnimated*>(npc->Visual());
		if (!ka)
			return "no_visual";
		CStalkerAnimationManager& am = npc->animation();
		if (!am.script_animations().empty())
			return "script_anim";
		if (npc->movement().in_smart_cover())
			return "smart_cover";

		xr_map<u16, State>::iterator it = s_st.find(id);
		if (it != s_st.end())
		{
			State& st = (*it).second;
			if (st.ending)
				return "ending";
			const int ns = -st.side;
			if (st.k < (float)ND)
			{
				st.queued = true;
				st.queued_side = ns;
				++s_queued;
				return "queued";
			}
			// rising: chain now from the current gait frame
			const int fc = (st.f0 + iFloor(st.k)) % st.n;
			int s2 = ns;
			if (!free_side(*npc, st.axis, s2, 0.6f))
				s2 = -s2;
			MotionID m;
			const Tab* t;
			if (!free_side(*npc, st.axis, s2, 0.6f) || !clip(ka, st.base, true, s2, fc, m, t))
			{
				++s_rejected;
				return "chain_blocked";
			}
			start(st, *npc, ka, st.base, fc, s2, true, m, t);
			++s_chain;
			return "chain";
		}

		const int base = gait_of(ka, am.legs().animation());
		if (base < 0)
			return "not_gait";
		CBlend* B = am.legs().blend();
		if (!B || B->timeTotal <= EPS_L)
			return "no_blend";
		const float ph = fmod(B->timeCurrent, B->timeTotal) / B->timeTotal;
		const int f0 = iFloor(ph * s_base_n[base]) % s_base_n[base];

		Fvector axis = npc->XFORM().i;
		axis.y = 0.f;
		if (axis.square_magnitude() < EPS_L)
			return "no_axis";
		axis.normalize();
		int sd = side >= 0 ? 1 : -1;
		if (side == 0)
			sd = (Random.randI(2) ? 1 : -1);
		if (!free_side(*npc, axis, sd, 0.6f))
		{
			sd = -sd;
			if (!free_side(*npc, axis, sd, 0.6f))
			{
				++s_blocked;
				return "blocked";
			}
		}
		MotionID m;
		const Tab* t;
		if (!clip(ka, base, false, sd, f0, m, t))
		{
			++s_rejected;
			return "no_clip";
		}
		State& st = s_st[id];
		st.axis = axis;
		start(st, *npc, ka, base, f0, sd, false, m, t);
		++s_started;
		return sd > 0 ? "start_p" : "start_n";
	}

	LPCSTR stats()
	{
		static string256 buf;
		xr_sprintf(buf, "active=%u started=%u chain=%u queued=%u ended=%u blocked=%u rejected=%u timeout=%u",
		           (u32)s_st.size(), s_started, s_chain, s_queued, s_ended, s_blocked, s_rejected, s_timeout);
		return buf;
	}

	void forget(u16 id) { s_st.erase(id); }

	void npc_fired(CObject* shooter)
	{
		CAI_Stalker* npc = smart_cast<CAI_Stalker*>(shooter);
		if (!npc || !npc->g_Alive())
			return;
		::luabind::functor<void> funct;
		if (!ai().script_engine().functor("_G.ps_dodge_npc_fired", funct))
			return;
		funct(npc->lua_game_object());
	}

	bool legs_override(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& legs, MotionID& out)
	{
		xr_map<u16, State>::iterator it = s_st.find(npc.ID());
		if (it == s_st.end())
			return false;
		State& st = (*it).second;
		if (!npc.g_Alive() || Device.dwTimeGlobal - st.t0 > 3000)
		{
			if (npc.g_Alive())
				++s_timeout;
			s_st.erase(it);
			return false;
		}
		if (st.ending)
			return false;
		if (st.started && legs.animation() == st.motion && legs.blend())
			st.k = legs.blend()->timeCurrent * FPS;
		if (st.queued && st.k >= (float)ND)
		{
			const int fc = (st.f0 + ND) % st.n;
			int s2 = st.queued_side;
			if (!free_side(npc, st.axis, s2, 0.6f))
				s2 = -s2;
			MotionID m;
			const Tab* t;
			if (free_side(npc, st.axis, s2, 0.6f) && clip(ka, st.base, true, s2, fc, m, t))
			{
				start(st, npc, ka, st.base, fc, s2, true, m, t);
				++s_chain;
			}
			else
			{
				st.queued = false;
				++s_rejected;
			}
		}
		if (st.k >= (float)(st.t->frames - 1))
		{
			st.ending = true;
			st.resume = float((st.f0 + st.t->frames - 1) % st.n) / float(st.n);
			return false;
		}
		out = st.motion;
		return true;
	}

	void after_legs_play(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& legs)
	{
		xr_map<u16, State>::iterator it = s_st.find(npc.ID());
		if (it == s_st.end())
			return;
		State& st = (*it).second;
		if (!st.ending)
		{
			if (!st.started && legs.animation() == st.motion && legs.blend())
			{
				legs.blend()->timeCurrent = 0.f;
				st.started = true;
			}
			return;
		}
		if (legs.animation() == st.motion)
			return;
		// back on the gait: same phase the clip ended on, fast hand-over
		CBlend* B = legs.blend();
		if (B)
		{
			if (gait_of(ka, legs.animation()) == st.base)
				B->timeCurrent = st.resume * B->timeTotal;
			B->blendAccrue = FAST;
			const u16 part = B->bone_or_part;
			const u32 cnt = ka->LL_PartBlendsCount(part);
			for (u32 i = 0; i < cnt; ++i)
			{
				CBlend* O = ka->LL_PartBlend(part, i);
				if (O && O != B && O->motionID == st.motion)
					O->blendFalloff = FAST;
			}
		}
		npc.movement().detail().make_inactual();
		if (g_enable > 1)
			Msg("# [ps_dodge] end %u lateral=%.2f k=%.1f", npc.ID(), st.applied, st.k);
		++s_ended;
		s_st.erase(it);
	}

	float time_scale(u16 id)
	{
		xr_map<u16, State>::iterator it = s_st.find(id);
		if (it == s_st.end() || !(*it).second.started || (*it).second.ending)
			return 1.f;
		const State& st = (*it).second;
		const int i = clampr(iFloor(st.k), 0, st.t->frames - 1);
		return 1.f - g_speed_loss * st.t->duck[i];
	}

	void lateral(u16 id, Fvector& dest_position)
	{
		xr_map<u16, State>::iterator it = s_st.find(id);
		if (it == s_st.end() || !(*it).second.started)
			return;
		State& st = (*it).second;
		float k = clampr(st.k, 0.f, (float)st.t->frames);
		const int i = clampr(iFloor(k), 0, st.t->frames - 1);
		const float target = st.t->cum[i] + (k - (float)i) * st.t->lat[i];
		const float d = target - st.applied;
		if (_abs(d) < 1e-5f)
			return;
		dest_position.mad(st.axis, d);
		st.applied = target;
	}
}
