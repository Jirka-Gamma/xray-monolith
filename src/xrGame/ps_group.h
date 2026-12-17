// PS: delayed group knowledge (no "telepathy"). Vanilla: every memory object any combat member knows is OR-ed to the
// whole combat mask on every agent update (agent_memory_manager.cpp reset_memory_masks), and every combat member gets
// every group enemy as "seen somewhen" (assign_enemy_masks). With ps_group_share 1 a member learns an object from the
// group only after the call-out could reach him: base + per_m * (distance to the nearest member who knows it), and
// not at all beyond the range (then only his own eyes/ears/hits).
#pragma once
#include "memory_space.h"

class CAgentManager;

namespace ps_group
{
extern int g_mode;          // 0 = vanilla, 1 = delayed
extern float g_base_ms;     // reaction + call-out
extern float g_per_m_ms;    // per metre to the nearest knower
extern float g_range;       // beyond this nobody hears the call-out
// members (bits of `candidates`) allowed to learn object `id` now from the members in `known`
MemorySpace::squad_mask_type allowed(CAgentManager& agent, u16 id, MemorySpace::squad_mask_type known,
                                     MemorySpace::squad_mask_type candidates);
LPCSTR stats();
}
