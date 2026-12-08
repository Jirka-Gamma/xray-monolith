////////////////////////////////////////////////////////////////////////////
//	Module 		: cover_manager.h
//	Created 	: 24.03.2004
//  Modified 	: 24.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Cover manager class
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "profiler.h"
#include "quadtree.h"

class CCoverPoint;

namespace LevelGraph
{
	class CVertex;
};

namespace smart_cover
{
	class cover;
	class storage;
	class object;
};

namespace luabind
{
	class object;
} // namespace luabind

class CCoverManager
{
public:
	typedef CQuadTree<CCoverPoint> CPointQuadTree;
	typedef xr_vector<CCoverPoint*> PointVector;
	typedef smart_cover::storage Storage;
	typedef smart_cover::cover Cover;
	typedef xr_vector<Cover*> SmartCovers;

protected:
	CPointQuadTree* m_covers;
	xr_vector<bool> m_temp;
	mutable PointVector m_nearest;

private:
	Storage* m_smart_covers_storage;
	mutable SmartCovers m_smart_covers;
	mutable bool m_smart_covers_actual;
	mutable SmartCovers m_ps_removed_smart_covers; // PS fix A28: covers of destroyed smart_cover objects, kept alive until clear()


protected:
	IC bool edge_vertex(u32 index) const;
	IC bool cover(LevelGraph::CVertex* v, u32 index0, u32 index1) const;
	IC bool critical_point(LevelGraph::CVertex* v, u32 index, u32 index0, u32 index1) const;
	IC bool critical_cover(u32 index) const;

private:
	template <typename _evaluator_type, typename _restrictor_type>
	IC bool inertia(Fvector const& position, float radius, _evaluator_type& evaluator,
	                const _restrictor_type& restrictor) const;

	static void clear_covers(PointVector& covers);
	void remove_nearby_covers(smart_cover::cover const& cover, smart_cover::object const& object) const;
	void actualize_smart_covers() const;

public:
	CCoverManager();
	virtual ~CCoverManager();
	void compute_static_cover();
	IC CPointQuadTree& covers() const;
	IC CPointQuadTree* get_covers();
	IC Storage* smart_covers_storage() const;
	void clear();
	template <typename _evaluator_type, typename _restrictor_type>
	IC const CCoverPoint* best_cover(const Fvector& position, float radius, _evaluator_type& evaluator,
	                                 const _restrictor_type& restrictor) const;
	template <typename _evaluator_type>
	IC const CCoverPoint* best_cover(const Fvector& position, float radius, _evaluator_type& evaluator) const;
	IC bool operator()(const CCoverPoint*) const;
	IC float weight(const CCoverPoint*) const;
	IC void finalize(const CCoverPoint*) const;
	void remove_smart_cover(Cover const* cover) const; // PS fix A28
	Cover const* add_smart_cover(LPCSTR table_name, smart_cover::object const& object, bool const& is_combat_cover,
	                             bool const& can_fire, ::luabind::object const& loopholes) const;
	Cover* smart_cover(shared_str const& cover_id) const;

	// PS hook H1: external cover points (added from Lua) + runtime source switch g_ps_cover_source
	// 0 = engine points only, 1 = external points only, 2 = both. Smart covers are always allowed.
private:
	mutable PointVector m_ps_points; // sorted by pointer: every point that counts as external
	mutable PointVector m_ps_created; // points allocated by ps_add_cover (owned, deleted by ps_clear_covers)
public:
	bool ps_add_cover(Fvector const& position, float max_snap) const;
	void ps_clear_covers() const;
	IC u32 ps_cover_count() const { return u32(m_ps_points.size()); }
	IC bool ps_is_external(const CCoverPoint* point) const
	{
		return std::binary_search(m_ps_points.begin(), m_ps_points.end(), const_cast<CCoverPoint*>(point));
	}
	bool ps_allowed(const CCoverPoint* point) const;
};

extern int g_ps_cover_source;

#include "cover_manager_inline.h"
