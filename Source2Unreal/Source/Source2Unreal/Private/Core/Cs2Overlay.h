// Copyright (c) 2026 .keano. MIT License.
// Hammer overlays float in front of the surface and are projected when the map compiles. This does the projection.
#pragma once

#include "Cs2Mesh.h"

namespace cs2
{
	struct WorldPiece
	{
		/** World space, visible triangles only. */
		TriMesh Mesh;
		Vec3 Min, Max;
		void ComputeBounds();
	};

	/**
	 * Lays a world space overlay mesh onto the surfaces behind it, cut along their edges, SurfaceOffset in front of them.
	 * Returns false when nothing was hit (e.g. it lies on a prop); the mesh is left as it was then.
	 */
	bool ProjectOverlay(TriMesh& Overlay, const std::vector<WorldPiece>& World, double MaxDistance, double SurfaceOffset);
}
