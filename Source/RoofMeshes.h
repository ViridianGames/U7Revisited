///////////////////////////////////////////////////////////////////////////
//
// Name:     RoofMeshes.h
// Purpose:  Real 3D roofs built from the flat roof tiles.
//
//           The original roof art is painted as hip roofs seen from the
//           game's oblique view: a point h lifts up is drawn 4h pixels up
//           and to the left. Every painted roof is a hip roof at the same
//           pitch (2/3 lift per tile): its height at a point is that pitch
//           times the point's L-infinity distance to the edge of the roof,
//           and some roofs are flat on top above a certain height.
//
//           Connected roof tiles at one lift become one roof. Its flat top
//           height (if any) is found by trying each height and keeping the
//           one whose facets best match the shading of the art. Rows of
//           houses often share one run of roof tiles, so straight walls that
//           reach the roof are tried as lines where two roofs meet; a line is
//           kept when it makes the roof match its art clearly better (walls
//           between houses do, room walls inside one house do not). A row
//           of buildings is also tried as one step, with or without a ridge
//           down the middle joining them, since the art often draws rows of
//           shops that way and any one line alone can fit worse. The mesh is
//           textured with the roof's art as the original view sees it, so
//           seen from that angle it looks exactly like the old flat roof,
//           and the painted ridges and hips land on the real ones.
//
//           A roof is split into parts by building (view group), so roof
//           popping still hides only the building the Avatar is in.
//
///////////////////////////////////////////////////////////////////////////

#ifndef _RoofMeshes_H_
#define _RoofMeshes_H_

#include <vector>

class U7Object;

namespace RoofMeshes
{
	// Builds every roof from the world's roof tiles. Needs the GL context and
	// the view groups (PathfindingSystem::BuildViewGroups). Builds once.
	void Build();
	void Unload();
	bool IsEnabled();

	// True when this roof tile is drawn as part of a roof mesh, not as a flat.
	bool OwnsTile(const U7Object* object);

	// Draws the roof parts that have a tile in this list. Tiles hidden by roof
	// popping are not in the draw list, so their parts are skipped.
	void Draw(const std::vector<U7Object*>& visibleRoofTiles);
}

#endif
