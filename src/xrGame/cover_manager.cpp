////////////////////////////////////////////////////////////////////////////
//	Module 		: cover_manager.cpp
//	Created 	: 24.03.2004
//  Modified 	: 24.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Cover manager class
////////////////////////////////////////////////////////////////////////////

#include "stdafx.h"
#include "level_graph.h"
#include "cover_manager.h"
#include "ai_space.h"
#include "cover_point.h"
#include "object_broker.h"
#include "smart_cover.h"
#include "smart_cover_loophole.h"
#include "smart_cover_storage.h"
#include "smart_cover_object.h"

int g_ps_cover_source = 2;

#define MIN_COVER_VALUE 16

CCoverManager::CCoverManager()
{
	m_covers = 0;
	m_smart_covers_storage = 0;
	m_smart_covers_actual = false;
}

CCoverManager::~CCoverManager()
{
	clear();
	xr_delete(m_covers);
	xr_delete(m_smart_covers_storage);
}

IC bool CCoverManager::edge_vertex(u32 index) const
{
	CLevelGraph::CVertex* v = ai().level_graph().vertex(index);
	return (
		(!ai().level_graph().valid_vertex_id(v->link(0)) && (v->high_cover(0) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(1)) && (v->high_cover(1) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(2)) && (v->high_cover(2) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(3)) && (v->high_cover(3) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(0)) && (v->low_cover(0) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(1)) && (v->low_cover(1) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(2)) && (v->low_cover(2) < MIN_COVER_VALUE)) ||
		(!ai().level_graph().valid_vertex_id(v->link(3)) && (v->low_cover(3) < MIN_COVER_VALUE))
	);
}

IC bool CCoverManager::cover(CLevelGraph::CVertex* v, u32 index0, u32 index1) const
{
	return (
		ai().level_graph().valid_vertex_id(v->link(index0)) &&
		ai().level_graph().valid_vertex_id(ai().level_graph().vertex(v->link(index0))->link(index1)) &&
		m_temp[ai().level_graph().vertex(v->link(index0))->link(index1)]
	);
}

IC bool CCoverManager::critical_point(CLevelGraph::CVertex* v, u32 index, u32 index0, u32 index1) const
{
	return (
		!ai().level_graph().valid_vertex_id(v->link(index)) &&
		(
			!ai().level_graph().valid_vertex_id(v->link(index0)) ||
			!ai().level_graph().valid_vertex_id(v->link(index1)) ||
			cover(v, index0, index) ||
			cover(v, index1, index)
		)
	);
}

IC bool CCoverManager::critical_cover(u32 index) const
{
	CLevelGraph::CVertex* v = ai().level_graph().vertex(index);
	return (
		critical_point(v, 0, 1, 3) ||
		critical_point(v, 2, 1, 3) ||
		critical_point(v, 1, 0, 2) ||
		critical_point(v, 3, 0, 2)
	);
}

void CCoverManager::compute_static_cover()
{
	PROF_EVENT(PROF_CAT(Navigation));
	clear();
	xr_delete(m_covers);
	m_covers = xr_new<CPointQuadTree>(ai().level_graph().header().box(), ai().level_graph().header().cell_size() * .5f, 8 * 65536, 4 * 65536);
	m_temp.resize(ai().level_graph().header().vertex_count());

	const CLevelGraph& Graph = ai().level_graph();
	const u32 LevelVertexCount = ai().level_graph().header().vertex_count();

	xr_parallel_for(0u, LevelVertexCount, [&](u32 range)
	{
		const CLevelGraph::CVertex& vertex = *Graph.vertex(range);
		if (vertex.high_cover(0) + vertex.high_cover(1) + vertex.high_cover(2) + vertex.high_cover(3))
		{
			m_temp[range] = edge_vertex(range);
			return;
		}

		if (vertex.low_cover(0) + vertex.low_cover(1) + vertex.low_cover(2) + vertex.low_cover(3))
		{
			m_temp[range] = edge_vertex(range);
			return;
		}

		m_temp[range] = false;
	});

	for (u32 i = 0; i < LevelVertexCount; ++i)
		if (m_temp[i] && critical_cover(i))
			m_covers->insert(xr_new<CCoverPoint>(ai().level_graph().vertex_position(ai().level_graph().vertex(i)),i));

	VERIFY					(!m_smart_covers_storage);
	m_smart_covers_storage	= xr_new<smart_cover::storage>();
}

void CCoverManager::clear_covers(PointVector& covers)
{
	PointVector::iterator I = covers.begin();
	PointVector::iterator E = covers.end();
	for (; I != E; ++I)
	{
		if (!(*I)->m_is_smart_cover)
		{
			xr_delete(*I);
			continue;
		}

		smart_cover::cover* cover = (smart_cover::cover*)*I;
		xr_delete(cover);
	}

	covers.clear();
}

void CCoverManager::ps_clear_private()
{
	for (Cover* cover : m_ps_private)
	{
		SmartCovers::iterator found = std::find(m_smart_covers.begin(), m_smart_covers.end(), cover);
		if (found != m_smart_covers.end())
			m_smart_covers.erase(found);
		xr_delete(cover);
	}
	m_ps_private.clear();
}

void CCoverManager::clear()
{
	ps_clear_private();
	if (!get_covers())
		return;

	covers().all(m_nearest);
	clear_covers(m_nearest);
	m_covers->clear();
	m_ps_points.clear(); // external points were deleted together with the quadtree contents above
	m_ps_created.clear();
	m_ps_virtual = 0; // virtual smart covers were deleted together with the quadtree contents above
	xr_delete(m_smart_covers_storage);
	m_smart_covers.clear();
}

namespace smart_cover
{
	struct predicate
	{
		object const* m_object;

		IC predicate(object const& object) :
			m_object(&object)
		{
		}

		IC bool operator()(CCoverPoint* const & cover) const
		{
			if (cover->m_is_smart_cover)
				return (true);

			return (!m_object->inside(cover->position()));
		}
	};
} // namespace smart_cover

void CCoverManager::remove_nearby_covers(smart_cover::cover const& cover, smart_cover::object const& object) const
{
	m_nearest.clear();
	typedef smart_cover::description::Loopholes::const_iterator const_iterator;
	const_iterator I = cover.loopholes().begin();
	const_iterator E = cover.loopholes().end();
	for (; I != E; ++I)
	{
		Fvector position = cover.fov_position(**I);
		m_covers->nearest(position, object.Radius() + 1.f, m_nearest);

		m_nearest.erase(
			std::remove_if(
				m_nearest.begin(),
				m_nearest.end(),
				smart_cover::predicate(object)
			),
			m_nearest.end()
		);

		typedef PointVector::const_iterator const_iterator;
		const_iterator i = m_nearest.begin();
		const_iterator e = m_nearest.end();
		for (; i != e; ++i)
		{
			m_covers->remove(*i);
			PointVector::iterator ps = std::lower_bound(m_ps_points.begin(), m_ps_points.end(), *i);
			if (ps != m_ps_points.end() && *ps == *i)
				m_ps_points.erase(ps);
			PointVector::iterator pc = std::find(m_ps_created.begin(), m_ps_created.end(), *i);
			if (pc != m_ps_created.end())
				m_ps_created.erase(pc);
		}

		clear_covers(m_nearest);
	}
}

CCoverManager::Cover const* CCoverManager::add_smart_cover(LPCSTR table_name, smart_cover::object const& object,
                                                           bool const& is_combat_cover, bool const& can_fire,
                                                           ::luabind::object const& loopholes) const
{
	Cover* smart_cover =
		xr_new<Cover>(
			object,
			m_smart_covers_storage->description(table_name),
			is_combat_cover,
			can_fire,
			loopholes
		);

	remove_nearby_covers(*smart_cover, object);
	m_covers->insert(smart_cover);

	m_smart_covers.push_back(smart_cover);
	m_smart_covers_actual = false;

	return (smart_cover);
}

class id_predicate_less
{
private:
	typedef smart_cover::cover Cover;

public:
	IC bool operator ()(Cover* lhs, Cover* rhs)
	{
		VERIFY(lhs);
		VERIFY(rhs);
		return (lhs->id()._get() < rhs->id()._get());
	}

	IC bool operator ()(Cover* cover, shared_str const& id)
	{
		VERIFY(cover);
		return (cover->id()._get() < id._get());
	}
};

void CCoverManager::actualize_smart_covers() const
{
	std::sort(
		m_smart_covers.begin(),
		m_smart_covers.end(),
		id_predicate_less()
	);

	m_smart_covers_actual = true;
}

CCoverManager::Cover* CCoverManager::smart_cover(shared_str const& cover_id) const
{
	if (!m_smart_covers_actual)
		actualize_smart_covers();

	SmartCovers::iterator found = std::lower_bound(
		m_smart_covers.begin(),
		m_smart_covers.end(),
		cover_id,
		id_predicate_less()
	);

	VERIFY2(
		((found != m_smart_covers.end()) && ((*found)->id()._get() == cover_id._get())),
		make_string (
			"smart_cover [%s] not found",
			cover_id.c_str()
		)
	);

	return (*found);
}

// PS hook H1 ---------------------------------------------------------------------------------------------------------
bool CCoverManager::ps_add_cover(Fvector const& position, float max_snap) const
{
	if (!m_covers)
		return (false);
	u32 vertex_id = ai().level_graph().vertex_id(position);
	if (!ai().level_graph().valid_vertex_id(vertex_id))
		return (false);
	Fvector snapped = ai().level_graph().vertex_position(vertex_id);
	if (snapped.distance_to(position) > max_snap)
		return (false);
	PointVector found;
	m_covers->nearest(snapped, 0.3f, found);
	for (PointVector::const_iterator I = found.begin(), E = found.end(); I != E; ++I)
		if (!(*I)->m_is_smart_cover && (*I)->level_vertex_id() == vertex_id)
		{
			// an engine point is already on this vertex: just mark it external, so mode 1 can use it too
			if (!ps_is_external(*I))
				m_ps_points.insert(std::lower_bound(m_ps_points.begin(), m_ps_points.end(), *I), *I);
			return (true);
		}
	CCoverPoint* point = xr_new<CCoverPoint>(snapped, vertex_id);
	m_covers->insert(point);
	m_ps_points.insert(std::lower_bound(m_ps_points.begin(), m_ps_points.end(), point), point);
	m_ps_created.push_back(point);
	return (true);
}

void CCoverManager::ps_clear_covers() const
{
	if (!m_covers)
		return;
	for (PointVector::iterator I = m_ps_created.begin(), E = m_ps_created.end(); I != E; ++I)
	{
		m_covers->remove(*I);
		xr_delete(*I);
	}
	m_ps_created.clear();
	m_ps_points.clear();
}

bool CCoverManager::ps_allowed(const CCoverPoint* point) const
{
	if (point->m_is_smart_cover || g_ps_cover_source == 2)
		return (true);
	if (m_ps_points.empty())
		return (g_ps_cover_source != 1);
	bool external = ps_is_external(point);
	return (g_ps_cover_source == 1) ? external : !external;
}


// PS: virtual smart covers ---------------------------------------------------------------------------------------------
CCoverManager::Cover* CCoverManager::ps_find_smart_cover(shared_str const& cover_id) const
{
	if (!m_smart_covers_actual)
		actualize_smart_covers();

	SmartCovers::iterator found = std::lower_bound(m_smart_covers.begin(), m_smart_covers.end(), cover_id,
	                                               id_predicate_less());
	if (found == m_smart_covers.end() || (*found)->id()._get() != cover_id._get())
		return (nullptr);
	return (*found);
}

int CCoverManager::ps_add_virtual_cover(LPCSTR id, Fvector const& position, float yaw, LPCSTR description,
                                        float enter_min_enemy_distance, float exit_min_enemy_distance) const
{
	if (!m_covers || !m_smart_covers_storage)
		return (3);

	shared_str const cover_id = id;
	if (ps_find_smart_cover(cover_id))
		return (1);

	if (!m_smart_covers_storage->ps_has_description(description))
		return (2);

	u32 const vertex_id = ai().level_graph().vertex_id(position);
	if (!ai().level_graph().valid_vertex_id(vertex_id))
		return (3);

	Fmatrix xform;
	xform.setXYZ(0.f, yaw, 0.f); // same as CGameObject::net_Spawn: XFORM().setXYZ(o_Angle)
	xform.c = ai().level_graph().vertex_position(vertex_id);

	Cover* cover = xr_new<Cover>(cover_id, xform, vertex_id, m_smart_covers_storage->description(description),
	                             enter_min_enemy_distance, exit_min_enemy_distance);
	if (!cover->ps_vertices_valid())
	{
		xr_delete(cover);
		return (4);
	}

	m_covers->insert(cover);
	m_smart_covers.push_back(cover);
	m_smart_covers_actual = false;
	++m_ps_virtual;
	return (0);
}

int CCoverManager::ps_private_cover(LPCSTR id, Fvector const& position, float yaw, LPCSTR description) const
{
	if (!m_covers || !m_smart_covers_storage)
		return (3);

	u32 const vertex_id = ai().level_graph().vertex_id(position);
	if (!ai().level_graph().valid_vertex_id(vertex_id))
		return (3);

	Fmatrix xform;
	xform.setXYZ(0.f, yaw, 0.f);
	xform.c = ai().level_graph().vertex_position(vertex_id);

	shared_str const cover_id = id;
	if (Cover* existing = ps_find_smart_cover(cover_id))
	{
		if (std::find(m_ps_private.begin(), m_ps_private.end(), existing) == m_ps_private.end())
			return (5);
		return (existing->ps_relocate(xform, vertex_id) ? 1 : 4);
	}

	if (!m_smart_covers_storage->ps_has_description(description))
		return (2);

	Cover* cover = xr_new<Cover>(cover_id, xform, vertex_id, m_smart_covers_storage->description(description), 5.f, 3.f);
	if (!cover->ps_vertices_valid())
	{
		xr_delete(cover);
		return (4);
	}
	m_ps_private.push_back(cover);   // NOT inserted into m_covers: invisible to the cover search
	m_smart_covers.push_back(cover);
	m_smart_covers_actual = false;
	return (0);
}
