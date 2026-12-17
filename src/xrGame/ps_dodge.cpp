////////////////////////////////////////////////////////////////////////////
//	Module 		: ps_dodge.cpp
//	Description : PS dodge manoeuvre of stalkers, v2 (see ps_dodge.h)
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
#include "Inventory.h"
#include "Weapon.h"
#include "Level.h"
#include "../Include/xrRender/KinematicsAnimated.h"
#include "../Include/xrRender/animation_blend.h"

namespace ps_dodge
{
	int g_enable = 0;

	static const float FPS = 30.f;
	static const float FAST = 10.f;
	static const int MAX_REV = 3;

	enum EKind { kEntry, kRev, kCrouch, kGait };

	struct Tab
	{
		int frames;
		int resume;
		xr_vector<float> cx, cy; // cumulative offsets at the start of frame i (size frames+1), NPC frame (x = XFORM.i, y = XFORM.k)
	};
	static xr_map<shared_str, Tab*> s_tabs;

	static void parse(LPCSTR s, int n, xr_vector<float>& cum)
	{
		string64 buf;
		const int cnt = _GetItemCount(s);
		cum.clear();
		cum.push_back(0.f);
		for (int i = 0; i < n; ++i)
			cum.push_back(cum.back() + (i < cnt ? (float)atof(_GetItem(s, i, buf)) : 0.f));
	}

	static const Tab* tab(LPCSTR name)
	{
		shared_str key(name);
		xr_map<shared_str, Tab*>::iterator it = s_tabs.find(key);
		if (it != s_tabs.end())
			return (*it).second;
		Tab* t = 0;
		if (pSettings->section_exist(name) && pSettings->line_exist(name, "frames") && pSettings->line_exist(name, "dx") &&
			pSettings->line_exist(name, "dy"))
		{
			t = xr_new<Tab>();
			t->frames = pSettings->r_s32(name, "frames");
			t->resume = pSettings->line_exist(name, "resume") ? pSettings->r_s32(name, "resume") : -1;
			parse(pSettings->r_string(name, "dx"), t->frames, t->cx);
			parse(pSettings->r_string(name, "dy"), t->frames, t->cy);
			if (t->frames < 4)
				xr_delete(t);
		}
		s_tabs.insert(mk_pair(key, t));
		return t;
	}

	struct State
	{
		int kind;
		int base;        // 0 run, 1 walk (the gait it came from)
		int side;        // +1 / -1: the low pose side (along XFORM.i)
		int slot;
		int pref;        // 0 auto, 1 crouch, 2 gait
		int revs;
		bool more;       // shot at again during the current clip
		MotionID motion;
		const Tab* t;
		bool started;
		bool ending;
		float k;
		Fvector2 applied;
		Fvector ax, ay;  // NPC frame captured at the clip start
		u32 t0;
		int resume;      // gait frame to resume on (gait exit), -1 = none
	};
	static xr_map<u16, State> s_st;
	static u32 s_started = 0, s_rev = 0, s_crouch = 0, s_gait = 0, s_more = 0, s_ended = 0, s_blocked = 0, s_rejected = 0, s_timeout = 0;

	// bases: 0 run, 1 walk, 2 stand (combat stance legs; the entry is not phase dependent there)
	static const char* s_base_name[3] = {"norm_run_fwd_0", "norm_walk_fwd_0", "norm_idle_0"};
	static const char* s_base_tag[3] = {"run", "walk", "stand"};
	static const int s_base_n[3] = {21, 30, 1};
	static xr_map<shared_str, u32> s_not_gait; // legs motions we could not start from (diagnostics)

	static int gait_of(IKinematicsAnimated* ka, const MotionID& m)
	{
		for (int b = 0; b < 3; ++b)
		{
			MotionID id = ka->ID_Cycle_Safe(s_base_name[b]);
			if (id.valid() && id == m)
				return b;
		}
		MotionID id = ka->ID_Cycle_Safe("norm_idle_1");
		if (id.valid() && id == m)
			return 2;
		return -1;
	}

	// motion names are not available in release builds: look the legs motion up among the usual stalker legs names
	static LPCSTR legs_name(IKinematicsAnimated* ka, const MotionID& m)
	{
		static string64 buf;
		static const char* st[] = {"norm", "cr"};
		static const char* mv[] = {"walk", "run"};
		static const char* dr[] = {"fwd", "back", "ls", "rs"};
		for (int a = 0; a < 2; ++a)
		{
			for (int i = 0; i < 2; ++i)
			{
				xr_sprintf(buf, "%s_idle_%d", st[a], i);
				if (ka->ID_Cycle_Safe(buf) == m)
					return buf;
				for (int b = 0; b < 2; ++b)
					for (int c = 0; c < 4; ++c)
					{
						xr_sprintf(buf, "%s_%s_%s_%d", st[a], mv[b], dr[c], i);
						if (ka->ID_Cycle_Safe(buf) == m)
							return buf;
					}
			}
		}
		xr_sprintf(buf, "s%u_i%u", (u32)m.slot, (u32)m.idx);
		return buf;
	}

	static bool find_clip(IKinematicsAnimated* ka, LPCSTR name, MotionID& m, const Tab*& t)
	{
		m = ka->ID_Cycle_Safe(name);
		if (!m.valid())
			return false;
		t = tab(name);
		return t != 0;
	}

	static bool clip_name(string128& name, int kind, int base, int side, int f0, int slot)
	{
		const char sc = side > 0 ? 'p' : 'n';
		switch (kind)
		{
		case kEntry: xr_sprintf(name, "ps_lg_%s_e_%c_%02d_%d", s_base_tag[base], sc, f0, slot); return true;
		case kRev: xr_sprintf(name, "ps_lg_r_%c_%d", sc, slot); return true;
		case kCrouch: xr_sprintf(name, "ps_lg_c_%c_%d", sc, slot); return true;
		case kGait: xr_sprintf(name, "ps_lg_g_%s_%c_%d", s_base_tag[base], sc, slot); return true;
		}
		return false;
	}

	static int weapon_slot(CAI_Stalker& npc)
	{
		CWeapon* w = smart_cast<CWeapon*>(npc.inventory().ActiveItem());
		return w ? (int)w->animation_slot() : -1;
	}

	// free sideways? AI graph straight line, restrictors (anomalies are out-restrictors), static geometry rays
	static bool free_side(CAI_Stalker& npc, int side, float dist)
	{
		Fvector dir = npc.XFORM().i;
		dir.y = 0.f;
		if (dir.square_magnitude() < EPS_L)
			return false;
		dir.normalize().mul((float)side);
		const Fvector& p0 = npc.Position();
		Fvector p1;
		p1.mad(p0, dir, dist);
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
			s.y += i ? 1.1f : 0.4f;
			collide::rq_result R;
			if (Level().ObjectSpace.RayPick(s, dir, dist + 0.3f, collide::rqtStatic, R, &npc))
				return false;
		}
		return true;
	}

	static void begin(State& st, CAI_Stalker& npc, int kind, int side, const MotionID& m, const Tab* t)
	{
		st.kind = kind;
		st.side = side;
		st.motion = m;
		st.t = t;
		st.started = false;
		st.ending = false;
		st.more = false;
		st.k = 0.f;
		st.applied.set(0.f, 0.f);
		st.ax = npc.XFORM().i;
		st.ax.y = 0.f;
		st.ax.normalize_safe();
		st.ay = npc.XFORM().k;
		st.ay.y = 0.f;
		st.ay.normalize_safe();
		st.t0 = Device.dwTimeGlobal;
		st.resume = kind == kGait ? t->resume : -1;
		if (g_enable > 1)
			Msg("# [ps_dodge] %u kind=%d side=%d slot=%d frames=%d move=%.2f,%.2f", npc.ID(), kind, side, st.slot, t->frames,
			    t->cx.back(), t->cy.back());
	}

	bool active(u16 id)
	{
		xr_map<u16, State>::iterator it = s_st.find(id);
		return it != s_st.end() && !(*it).second.ending;
	}

	LPCSTR request(u16 id, int side, int pref)
	{
		if (!g_enable)
			return "off";
		xr_map<u16, State>::iterator it = s_st.find(id);
		if (it != s_st.end())
		{
			State& st = (*it).second;
			if (st.ending || st.kind == kCrouch || st.kind == kGait)
				return "busy";
			st.more = true;
			++s_more;
			return "more";
		}
		CAI_Stalker* npc = smart_cast<CAI_Stalker*>(Level().Objects.net_Find(id));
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
		const int base = gait_of(ka, am.legs().animation());
		if (base < 0)
		{
			if (am.legs().animation().valid())
				++s_not_gait[shared_str(legs_name(ka, am.legs().animation()))];
			return "not_gait";
		}
		CBlend* B = am.legs().blend();
		if (!B || B->timeTotal <= EPS_L)
			return "no_blend";
		const int slot = weapon_slot(*npc);
		if (slot < 0)
			return "no_weapon";
		const float ph = fmod(B->timeCurrent, B->timeTotal) / B->timeTotal;
		const int f0 = base == 2 ? 0 : iFloor(ph * s_base_n[base]) % s_base_n[base];
		int sd = side > 0 ? 1 : side < 0 ? -1 : (Random.randI(2) ? 1 : -1);
		if (!free_side(*npc, sd, 0.8f))
		{
			sd = -sd;
			if (!free_side(*npc, sd, 0.8f))
			{
				++s_blocked;
				return "blocked";
			}
		}
		string128 name;
		clip_name(name, kEntry, base, sd, f0, slot);
		MotionID m;
		const Tab* t;
		if (!find_clip(ka, name, m, t))
		{
			++s_rejected;
			return "no_clip";
		}
		State& st = s_st[id];
		st.base = base;
		st.slot = slot;
		st.pref = pref;
		st.revs = 0;
		begin(st, *npc, kEntry, sd, m, t);
		++s_started;
		return sd > 0 ? "start_p" : "start_n";
	}

	LPCSTR stats()
	{
		static string1024 buf;
		xr_sprintf(buf, "active=%u started=%u more=%u rev=%u crouch=%u gait=%u ended=%u blocked=%u rejected=%u timeout=%u | not_gait:",
		           (u32)s_st.size(), s_started, s_more, s_rev, s_crouch, s_gait, s_ended, s_blocked, s_rejected, s_timeout);
		for (xr_map<shared_str, u32>::const_iterator i = s_not_gait.begin(); i != s_not_gait.end(); ++i)
		{
			string128 one;
			xr_sprintf(one, " %s=%u", *(*i).first, (*i).second);
			if (xr_strlen(buf) + xr_strlen(one) < sizeof(buf) - 1)
				xr_strcat(buf, one);
		}
		return buf;
	}

	// what comes after a low pose (entry or reverse finished)
	static void next_after_low(State& st, CAI_Stalker& npc, IKinematicsAnimated* ka)
	{
		string128 name;
		MotionID m;
		const Tab* t;
		if (st.more && st.revs < MAX_REV && free_side(npc, -st.side, 0.9f))
		{
			clip_name(name, kRev, st.base, -st.side, 0, st.slot);
			if (find_clip(ka, name, m, t))
			{
				++st.revs;
				++s_rev;
				begin(st, npc, kRev, -st.side, m, t);
				return;
			}
		}
		// auto: from a run keep running, from a walk or a stand go down to the crouch
		const bool gait = st.pref == 2 || (st.pref == 0 && st.base == 0);
		if (gait)
		{
			clip_name(name, kGait, st.base, st.side, 0, st.slot);
			if (find_clip(ka, name, m, t))
			{
				++s_gait;
				begin(st, npc, kGait, st.side, m, t);
				return;
			}
		}
		clip_name(name, kCrouch, st.base, st.side, 0, st.slot);
		if (find_clip(ka, name, m, t))
		{
			++s_crouch;
			begin(st, npc, kCrouch, st.side, m, t);
			return;
		}
		st.ending = true; // nothing to play: hand back to the game as is
	}

	bool global_override(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& global, MotionID& out)
	{
		xr_map<u16, State>::iterator it = s_st.find(npc.ID());
		if (it == s_st.end())
			return false;
		State& st = (*it).second;
		if (!npc.g_Alive())
		{
			s_st.erase(it);
			return false;
		}
		if (!st.ending && Device.dwTimeGlobal - st.t0 > 3000)
		{
			++s_timeout; // counted once (before 14.12 it was counted every frame while ending)
			st.ending = true;
		}
		if (st.ending)
		{
			// the normal animation path never came back for it (e.g. it went into a loophole): drop the state
			if (Device.dwTimeGlobal - st.t0 > 6000)
				s_st.erase(it);
			return false;
		}
		bool done = false;
		if (st.started && global.animation() == st.motion && global.blend())
		{
			// the blend runs with stop_at_end: time freezes at timeTotal - END_EPS = (frames - 1) / 30 - EPS
			const float k = global.blend()->timeCurrent * FPS;
			if (k + 0.5f < st.k)
				done = true; // wrapped (should not happen with stop_at_end): never show frame 0 again
			else
				st.k = k;
		}
		if (done || st.k >= (float)(st.t->frames - 1) - 0.05f)
		{
			if (st.kind == kEntry || st.kind == kRev)
				next_after_low(st, npc, ka);
			else
				st.ending = true;
			if (st.ending)
				return false;
		}
		out = st.motion;
		return true;
	}

	void after_global_play(CAI_Stalker& npc, CStalkerAnimationPair& global)
	{
		xr_map<u16, State>::iterator it = s_st.find(npc.ID());
		if (it == s_st.end())
			return;
		State& st = (*it).second;
		if (!st.started && !st.ending && global.animation() == st.motion && global.blend())
		{
			global.blend()->timeCurrent = 0.f;
			global.blend()->stop_at_end = TRUE;
			st.started = true;
		}
	}

	void after_normal(CAI_Stalker& npc, IKinematicsAnimated* ka, CStalkerAnimationPair& torso, CStalkerAnimationPair& legs)
	{
		xr_map<u16, State>::iterator it = s_st.find(npc.ID());
		if (it == s_st.end() || !(*it).second.ending)
			return;
		State& st = (*it).second;
		// back on the game animations: the gait resumes on the frame the clip ended on, fast hand-over everywhere
		if (st.kind == kGait && st.resume >= 0 && legs.blend() && gait_of(ka, legs.animation()) == st.base)
			legs.blend()->timeCurrent = float(st.resume % s_base_n[st.base]) / float(s_base_n[st.base]) * legs.blend()->timeTotal;
		if (legs.blend())
			legs.blend()->blendAccrue = FAST;
		if (torso.blend())
			torso.blend()->blendAccrue = FAST;
		for (u16 part = 0; part < MAX_PARTS; ++part)
		{
			const u32 cnt = ka->LL_PartBlendsCount(part);
			for (u32 i = 0; i < cnt; ++i)
			{
				CBlend* O = ka->LL_PartBlend(part, i);
				if (O && O->motionID == st.motion)
					O->blendFalloff = FAST;
			}
		}
		if (st.kind == kCrouch)
			npc.movement().set_body_state(MonsterSpace::eBodyStateCrouch);
		npc.movement().detail().make_inactual();
		if (g_enable > 1)
			Msg("# [ps_dodge] %u end kind=%d revs=%d moved=%.2f,%.2f", npc.ID(), st.kind, st.revs, st.applied.x, st.applied.y);
		++s_ended;
		s_st.erase(it);
	}

	bool move(u16 id, Fvector& dest_position)
	{
		xr_map<u16, State>::iterator it = s_st.find(id);
		if (it == s_st.end())
			return false;
		State& st = (*it).second;
		if (st.ending)
			return false;
		if (!st.started)
			return true; // frozen for the frame before the clip starts
		const float k = clampr(st.k, 0.f, (float)st.t->frames);
		const int i = clampr(iFloor(k), 0, st.t->frames - 1);
		const float f = k - (float)i;
		const float tx = st.t->cx[i] + f * (st.t->cx[i + 1] - st.t->cx[i]);
		const float ty = st.t->cy[i] + f * (st.t->cy[i + 1] - st.t->cy[i]);
		Fvector p = dest_position;
		p.mad(st.ax, tx - st.applied.x);
		p.mad(st.ay, ty - st.applied.y);
		CLevelGraph& g = ai().level_graph();
		if (g.valid_vertex_position(p))
		{
			p.y = dest_position.y;
			dest_position = p;
		}
		st.applied.set(tx, ty);
		return true;
	}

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
}
