// Copyright (c) 2026 .keano. MIT License.
// Turns Hammer half-edge meshes and decompiled model meshes into plain triangle lists.
#pragma once

#include "Cs2Dmx.h"

namespace cs2
{
	struct MeshCorner
	{
		int32_t Vertex = 0;
		Vec3 Normal;
		Vec2 UV;
		/** Painted tint, gamma space. */
		float Tint[3] = { 1, 1, 1 };
		/** Weight of the second material layer. */
		float Blend = 0;
	};

	/** Up to four joints that move a vertex. */
	struct VertexInfluence
	{
		int32_t Joint[4] = { 0, 0, 0, 0 };
		float Weight[4] = { 0, 0, 0, 0 };
	};

	struct TriMesh
	{
		std::vector<Vec3> Positions;
		/** Parallel to Positions, only for meshes read together with their skeleton. */
		std::vector<VertexInfluence> Influences;
		/** Three per triangle, counter clockwise seen from the front (Source convention). */
		std::vector<MeshCorner> Corners;
		std::vector<int32_t> TriMaterial;
		std::vector<std::string> Materials;

		int32_t NumTriangles() const { return static_cast<int32_t>(TriMaterial.size()); }
		int32_t FindOrAddMaterial(const std::string& Path);
		void AddTriangle(const MeshCorner& A, const MeshCorner& B, const MeshCorner& C, int32_t Material);
		/** Appends another mesh, transformed. */
		void Append(const TriMesh& Other, const Affine& Transform, const Vec4& Tint);
		/** Drops triangles for which Keep[material] is false, plus vertices nothing uses any more. */
		TriMesh Filtered(const std::vector<bool>& Keep) const;
	};

	/** What a tools texture means for the import. */
	enum class EMaterialUse { Visible, Discard, Collision, PlayerCollision, Trigger };
	EMaterialUse ClassifyMaterial(const std::string& MaterialPath);
	/** Materials outside materials/tools that are not drawn either. Replaces the list of the previous import. */
	void SetNoDrawMaterials(std::vector<std::string> Paths);

	/** Reads the "meshData" of a CMapMesh or CMapStaticOverlay, in the local space of that node. */
	bool ReadHammerMesh(const DmxDocument& Doc, int32_t Node, TriMesh& Out);

	/** Which parts of a model file to use, see "import_filter" in ModelDoc. */
	struct ModelFilter
	{
		bool bExcludeByDefault = false;
		std::vector<std::string> Exceptions;
	};

	struct Joint
	{
		std::string Name;
		/** Always smaller than the joint's own index, -1 for a root. */
		int32_t Parent = -1;
		/** Bind pose, relative to the parent. */
		Vec3 Position;
		Vec4 Rotation{ 0, 0, 0, 1 };
	};

	struct Skeleton
	{
		std::vector<Joint> Joints;
		int32_t Find(const std::string& Name) const;
	};

	/** Appends a DmeModel file. With a skeleton, adds the joints it does not have yet and reads the vertex weights as well. */
	bool ReadModelMesh(const DmxDocument& Doc, const ModelFilter& Filter, const Affine& Transform, TriMesh& Out, Skeleton* Joints = nullptr);

	struct AnimationTrack
	{
		std::string Joint;
		/** One value per frame, relative to the parent joint. Empty when the file does not animate it. */
		std::vector<Vec3> Positions;
		std::vector<Vec4> Rotations;
		std::vector<float> Scales;
	};

	struct AnimationClip
	{
		double FrameRate = 30;
		int32_t NumFrames = 0;
		std::vector<AnimationTrack> Tracks;
	};

	/** Reads the DmeAnimationList of an animation file, sampled at its frame rate. */
	bool ReadAnimation(const DmxDocument& Doc, AnimationClip& Out);

	/** Sweeps a tube along a cable path. Local space of the cable node's file. */
	bool ReadCable(const DmxDocument& Doc, int32_t Node, TriMesh& Out);
}
