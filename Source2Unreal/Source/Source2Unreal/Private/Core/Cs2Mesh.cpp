// Copyright (c) 2026 .keano. MIT License.
#include "Cs2Mesh.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <tuple>
#include <unordered_map>

namespace cs2
{
	int32_t TriMesh::FindOrAddMaterial(const std::string& Path)
	{
		for (size_t Index = 0; Index < Materials.size(); ++Index)
		{
			if (Materials[Index] == Path) { return static_cast<int32_t>(Index); }
		}
		Materials.push_back(Path);
		return static_cast<int32_t>(Materials.size()) - 1;
	}

	void TriMesh::AddTriangle(const MeshCorner& A, const MeshCorner& B, const MeshCorner& C, int32_t Material)
	{
		if (A.Vertex == B.Vertex || B.Vertex == C.Vertex || A.Vertex == C.Vertex) { return; }
		const Vec3 N = Cross(Positions[B.Vertex] - Positions[A.Vertex], Positions[C.Vertex] - Positions[A.Vertex]);
		if (Dot(N, N) < 1e-10) { return; }
		Corners.push_back(A);
		Corners.push_back(B);
		Corners.push_back(C);
		TriMaterial.push_back(Material);
	}

	void TriMesh::Append(const TriMesh& Other, const Affine& Transform, const Vec4& Tint)
	{
		const int32_t Base = static_cast<int32_t>(Positions.size());
		for (const Vec3& P : Other.Positions) { Positions.push_back(Transform.TransformPoint(P)); }
		if (!Other.Influences.empty() || !Influences.empty())
		{
			Influences.resize(static_cast<size_t>(Base));
			Influences.insert(Influences.end(), Other.Influences.begin(), Other.Influences.end());
			Influences.resize(Positions.size());
		}

		std::vector<int32_t> Remap;
		for (const std::string& Material : Other.Materials) { Remap.push_back(FindOrAddMaterial(Material)); }

		// Normals transform by the cofactor matrix, which also stays correct for mirrored and non-uniform scales.
		const bool bMirrored = Transform.Determinant() < 0;
		Affine Cofactor;
		Cofactor.AxisX = Cross(Transform.AxisY, Transform.AxisZ);
		Cofactor.AxisY = Cross(Transform.AxisZ, Transform.AxisX);
		Cofactor.AxisZ = Cross(Transform.AxisX, Transform.AxisY);

		for (int32_t Tri = 0; Tri < Other.NumTriangles(); ++Tri)
		{
			for (int32_t K = 0; K < 3; ++K)
			{
				MeshCorner Corner = Other.Corners[Tri * 3 + (bMirrored ? 2 - K : K)];
				Corner.Vertex += Base;
				Corner.Normal = Normalize(Cofactor.TransformVector(Corner.Normal)) * (bMirrored ? -1.0 : 1.0);
				Corner.Tint[0] *= Tint.X;
				Corner.Tint[1] *= Tint.Y;
				Corner.Tint[2] *= Tint.Z;
				Corners.push_back(Corner);
			}
			TriMaterial.push_back(Remap[Other.TriMaterial[Tri]]);
		}
	}

	TriMesh TriMesh::Filtered(const std::vector<bool>& Keep) const
	{
		TriMesh Out;
		std::vector<int32_t> VertexMap(Positions.size(), -1);
		std::vector<int32_t> MaterialMap(Materials.size(), -1);
		for (int32_t Tri = 0; Tri < NumTriangles(); ++Tri)
		{
			const int32_t Material = TriMaterial[Tri];
			if (!Keep[Material]) { continue; }
			if (MaterialMap[Material] < 0) { MaterialMap[Material] = Out.FindOrAddMaterial(Materials[Material]); }
			for (int32_t K = 0; K < 3; ++K)
			{
				MeshCorner Corner = Corners[Tri * 3 + K];
				int32_t& Mapped = VertexMap[Corner.Vertex];
				if (Mapped < 0)
				{
					Mapped = static_cast<int32_t>(Out.Positions.size());
					Out.Positions.push_back(Positions[Corner.Vertex]);
					if (!Influences.empty()) { Out.Influences.push_back(Influences[Corner.Vertex]); }
				}
				Corner.Vertex = Mapped;
				Out.Corners.push_back(Corner);
			}
			Out.TriMaterial.push_back(MaterialMap[Material]);
		}
		return Out;
	}

	namespace MeshPrivate { std::vector<std::string> NoDrawMaterials; }

	void SetNoDrawMaterials(std::vector<std::string> Paths)
	{
		std::sort(Paths.begin(), Paths.end());
		MeshPrivate::NoDrawMaterials = std::move(Paths);
	}

	EMaterialUse ClassifyMaterial(const std::string& MaterialPath)
	{
		const std::string Path = NormalizePath(MaterialPath);
		// The collision shapes of a decompiled map. The visible geometry has its own collision.
		if (Contains(Path, "/_vrf/physics_")) { return EMaterialUse::Discard; }
		if (!StartsWith(Path, "materials/tools/"))
		{
			const std::vector<std::string>& NoDraw = MeshPrivate::NoDrawMaterials;
			return std::binary_search(NoDraw.begin(), NoDraw.end(), Path) ? EMaterialUse::Discard : EMaterialUse::Visible;
		}
		const std::string Name = Path.substr(std::strlen("materials/tools/"));

		if (Contains(Name, "trigger") || Contains(Name, "soundscape") || Contains(Name, "postprocess")) { return EMaterialUse::Trigger; }
		if (Contains(Name, "playerclip") || Contains(Name, "npcclip") || Contains(Name, "ladder")) { return EMaterialUse::PlayerCollision; }
		if (Contains(Name, "blockbomb") || Contains(Name, "grenadeclip")) { return EMaterialUse::Discard; }
		if (Contains(Name, "clip") || Contains(Name, "toolsinvisible") || Contains(Name, "solidblocklight") || Contains(Name, "blockbullets")) { return EMaterialUse::Collision; }
		if (Contains(Name, "toolsblack") || Contains(Name, "toolswhite") || Contains(Name, "toolsgeneric")) { return EMaterialUse::Visible; }
		return EMaterialUse::Discard;
	}

	namespace MeshPrivate
	{
		struct Stream
		{
			std::vector<float> Values;
			int32_t Width = 0;
			bool Has(int32_t Index, int32_t Needed) const
			{
				return Width >= Needed && Index >= 0 && static_cast<size_t>(Index + 1) * static_cast<size_t>(Width) <= Values.size();
			}
			const float* At(int32_t Index) const { return Values.data() + static_cast<size_t>(Index) * static_cast<size_t>(Width); }
			int32_t Num() const { return Width > 0 ? static_cast<int32_t>(Values.size() / static_cast<size_t>(Width)) : 0; }
		};

		int32_t FindStream(const DmxDocument& Doc, int32_t DataArray, const char* Semantic)
		{
			for (const int32_t Item : Doc.GetInts(DataArray, "streams"))
			{
				if (Doc.GetInt(Item, "semanticIndex") == 0 && EqualsNoCase(Doc.GetString(Item, "semanticName"), Semantic)) { return Item; }
			}
			return -1;
		}

		Stream ReadStream(const DmxDocument& Doc, int32_t DataArray, const char* Semantic)
		{
			Stream Out;
			const int32_t Item = FindStream(Doc, DataArray, Semantic);
			if (Item >= 0) { Out.Values = Doc.GetFloats(Item, "data", Out.Width); }
			return Out;
		}

		int32_t At(const std::vector<int32_t>& Values, int32_t Index)
		{
			return Index >= 0 && Index < static_cast<int32_t>(Values.size()) ? Values[Index] : -1;
		}

		void SetPaint(MeshCorner& Corner, const float* Tint, const float* Blend)
		{
			// Tools that never painted a mesh leave zeros behind, which means "no tint" rather than black.
			if (Tint && (Tint[0] != 0 || Tint[1] != 0 || Tint[2] != 0 || Tint[3] != 0))
			{
				Corner.Tint[0] = Tint[0];
				Corner.Tint[1] = Tint[1];
				Corner.Tint[2] = Tint[2];
			}
			Corner.Blend = Blend ? std::min(1.0f, std::max(0.0f, Blend[0])) : 0.0f;
		}

		MeshCorner LerpCorner(const MeshCorner& A, const MeshCorner& B, float T)
		{
			MeshCorner R;
			R.Normal = Lerp(A.Normal, B.Normal, T);
			R.UV.X = A.UV.X + (B.UV.X - A.UV.X) * T;
			R.UV.Y = A.UV.Y + (B.UV.Y - A.UV.Y) * T;
			for (int32_t K = 0; K < 3; ++K) { R.Tint[K] = A.Tint[K] + (B.Tint[K] - A.Tint[K]) * T; }
			R.Blend = A.Blend + (B.Blend - A.Blend) * T;
			return R;
		}

		Vec3 PolygonNormal(const TriMesh& Mesh, const std::vector<MeshCorner>& Loop)
		{
			Vec3 Normal;
			for (size_t Index = 0; Index < Loop.size(); ++Index)
			{
				const Vec3& A = Mesh.Positions[Loop[Index].Vertex];
				const Vec3& B = Mesh.Positions[Loop[(Index + 1) % Loop.size()].Vertex];
				Normal = Normal + Vec3((A.Y - B.Y) * (A.Z + B.Z), (A.Z - B.Z) * (A.X + B.X), (A.X - B.X) * (A.Y + B.Y));
			}
			return Normalize(Normal);
		}

		/** Ear clipping, so concave Hammer faces come out right. */
		void Triangulate(TriMesh& Mesh, std::vector<MeshCorner> Loop, int32_t Material)
		{
			if (Loop.size() < 3) { return; }
			if (Loop.size() == 3) { Mesh.AddTriangle(Loop[0], Loop[1], Loop[2], Material); return; }

			const Vec3 Normal = PolygonNormal(Mesh, Loop);
			const auto Area = [&Mesh, &Normal](const MeshCorner& A, const MeshCorner& B, const MeshCorner& C)
			{
				return Dot(Normal, Cross(Mesh.Positions[B.Vertex] - Mesh.Positions[A.Vertex], Mesh.Positions[C.Vertex] - Mesh.Positions[A.Vertex]));
			};

			while (Loop.size() > 3)
			{
				const size_t Num = Loop.size();
				size_t Best = Num;
				double BestScore = -1;
				for (size_t Index = 0; Index < Num; ++Index)
				{
					const MeshCorner& Prev = Loop[(Index + Num - 1) % Num];
					const MeshCorner& Self = Loop[Index];
					const MeshCorner& Next = Loop[(Index + 1) % Num];
					const double Ear = Area(Prev, Self, Next);
					if (Ear <= 1e-9) { continue; }

					bool bBlocked = false;
					for (size_t Other = 0; Other < Num && !bBlocked; ++Other)
					{
						const MeshCorner& P = Loop[Other];
						if (P.Vertex == Prev.Vertex || P.Vertex == Self.Vertex || P.Vertex == Next.Vertex) { continue; }
						bBlocked = Area(Prev, Self, P) >= -1e-9 && Area(Self, Next, P) >= -1e-9 && Area(Next, Prev, P) >= -1e-9;
					}
					if (bBlocked) { continue; }

					// Prefer well shaped triangles: area over squared perimeter.
					const Vec3& A = Mesh.Positions[Prev.Vertex];
					const Vec3& B = Mesh.Positions[Self.Vertex];
					const Vec3& C = Mesh.Positions[Next.Vertex];
					const double Perimeter = Length(B - A) + Length(C - B) + Length(A - C);
					const double Score = Ear / std::max(1e-9, Perimeter * Perimeter);
					if (Score > BestScore) { BestScore = Score; Best = Index; }
				}
				if (Best == Num)
				{
					// Only collinear or self-intersecting corners are left.
					double Smallest = 1e300;
					for (size_t Index = 0; Index < Num; ++Index)
					{
						const double Size = std::fabs(Area(Loop[(Index + Num - 1) % Num], Loop[Index], Loop[(Index + 1) % Num]));
						if (Size < Smallest) { Smallest = Size; Best = Index; }
					}
				}
				const size_t Count = Loop.size();
				Mesh.AddTriangle(Loop[(Best + Count - 1) % Count], Loop[Best], Loop[(Best + 1) % Count], Material);
				Loop.erase(Loop.begin() + static_cast<std::ptrdiff_t>(Best));
			}
			Mesh.AddTriangle(Loop[0], Loop[1], Loop[2], Material);
		}

		/** One face corner of a subdivided face: a grid from the corner to the face centre. */
		struct CornerGrid
		{
			int32_t HalfEdge = -1;
			int32_t Face = -1;
			int32_t Material = 0;
			int32_t Size = 2;
			std::vector<Vec3> Positions;
			std::vector<MeshCorner> Samples;
		};

		/** Position of a boundary at T in 0..1. */
		Vec3 SamplePolyline(const std::vector<Vec3>& Line, double T)
		{
			const double Scaled = T * static_cast<double>(Line.size() - 1);
			const size_t Index = std::min(static_cast<size_t>(Scaled), Line.size() - 2);
			return Lerp(Line[Index], Line[Index + 1], Scaled - static_cast<double>(Index));
		}
	}

	bool ReadHammerMesh(const DmxDocument& Doc, int32_t Node, TriMesh& Out)
	{
		using namespace MeshPrivate;

		const int32_t Data = Doc.GetElement(Node, "meshData");
		if (Data < 0) { return false; }

		const std::vector<int32_t> VertexDataIndices = Doc.GetInts(Data, "vertexDataIndices");
		const std::vector<int32_t> EdgeVertex = Doc.GetInts(Data, "edgeVertexIndices");
		const std::vector<int32_t> EdgeNext = Doc.GetInts(Data, "edgeNextIndices");
		const std::vector<int32_t> EdgeOpposite = Doc.GetInts(Data, "edgeOppositeIndices");
		const std::vector<int32_t> EdgeCorner = Doc.GetInts(Data, "edgeVertexDataIndices");
		const std::vector<int32_t> FaceEdge = Doc.GetInts(Data, "faceEdgeIndices");
		const std::vector<int32_t> FaceDataIndices = Doc.GetInts(Data, "faceDataIndices");
		const std::vector<std::string> MaterialNames = Doc.GetStrings(Data, "materials");

		const Stream Positions = ReadStream(Doc, Doc.GetElement(Data, "vertexData"), "position");
		const int32_t CornerData = Doc.GetElement(Data, "faceVertexData");
		const Stream UVs = ReadStream(Doc, CornerData, "texcoord");
		const Stream Normals = ReadStream(Doc, CornerData, "normal");
		const Stream Tints = ReadStream(Doc, CornerData, "VertexPaintTintColor");
		const Stream Blends = ReadStream(Doc, CornerData, "VertexPaintBlendParams");
		const int32_t MaterialStream = FindStream(Doc, Doc.GetElement(Data, "faceData"), "materialindex");
		const std::vector<int32_t> FaceMaterial = MaterialStream >= 0 ? Doc.GetInts(MaterialStream, "data") : std::vector<int32_t>();
		if (Positions.Width != 3 || FaceEdge.empty()) { return false; }

		Out.Positions.resize(VertexDataIndices.size());
		for (size_t Index = 0; Index < VertexDataIndices.size(); ++Index)
		{
			if (Positions.Has(VertexDataIndices[Index], 3))
			{
				const float* P = Positions.At(VertexDataIndices[Index]);
				Out.Positions[Index] = Vec3(P[0], P[1], P[2]);
			}
		}

		// Displacement and painted detail: every half edge owns a grid of (2^(level-1)+1)^2 samples that runs from
		// its corner to the middle of the next edge, the middle of its own edge and the centre of the face.
		const int32_t Subdivision = Doc.GetElement(Data, "subdivisionData");
		const std::vector<int32_t> Levels = Doc.GetInts(Subdivision, "subdivisionLevels");
		const Stream SubUVs = ReadStream(Doc, Subdivision, "texcoord");
		const Stream SubOffsets = ReadStream(Doc, Subdivision, "displacement");
		const Stream SubTints = ReadStream(Doc, Subdivision, "VertexPaintTintColor");
		const Stream SubBlends = ReadStream(Doc, Subdivision, "VertexPaintBlendParams");
		std::vector<int32_t> SubStart(EdgeVertex.size(), -1);
		bool bSubdivided = false;
		if (Levels.size() == EdgeVertex.size())
		{
			int64_t Total = 0;
			bool bLevelsOk = true;
			for (size_t Index = 0; Index < Levels.size(); ++Index)
			{
				if (Levels[Index] <= 0) { continue; }
				if (Levels[Index] > 8) { bLevelsOk = false; break; }
				const int64_t Size = (int64_t(1) << (Levels[Index] - 1)) + 1;
				SubStart[Index] = static_cast<int32_t>(Total);
				Total += Size * Size;
				bSubdivided = true;
			}
			const auto Fits = [Total](const Stream& S) { return S.Width == 0 || S.Num() == Total; };
			bSubdivided = bSubdivided && bLevelsOk && Fits(SubUVs) && Fits(SubOffsets) && Fits(SubTints) && Fits(SubBlends);
		}

		const auto MakeCorner = [&](int32_t HalfEdge)
		{
			MeshCorner Corner;
			Corner.Vertex = At(EdgeVertex, HalfEdge);
			const int32_t Index = At(EdgeCorner, HalfEdge);
			if (UVs.Has(Index, 2)) { Corner.UV = Vec2{ UVs.At(Index)[0], UVs.At(Index)[1] }; }
			if (Normals.Has(Index, 3)) { Corner.Normal = Vec3(Normals.At(Index)[0], Normals.At(Index)[1], Normals.At(Index)[2]); }
			SetPaint(Corner, Tints.Has(Index, 4) ? Tints.At(Index) : nullptr, Blends.Has(Index, 4) ? Blends.At(Index) : nullptr);
			return Corner;
		};

		std::vector<CornerGrid> Grids;
		std::vector<int32_t> HalfEdges;
		std::vector<MeshCorner> Loop;
		for (int32_t Face = 0; Face < static_cast<int32_t>(FaceEdge.size()); ++Face)
		{
			HalfEdges.clear();
			Loop.clear();
			int32_t HalfEdge = FaceEdge[Face];
			bool bValid = true;
			do
			{
				const int32_t Vertex = At(EdgeVertex, HalfEdge);
				if (Vertex < 0 || Vertex >= static_cast<int32_t>(Out.Positions.size()) || HalfEdges.size() > EdgeVertex.size()) { bValid = false; break; }
				HalfEdges.push_back(HalfEdge);
				Loop.push_back(MakeCorner(HalfEdge));
				HalfEdge = At(EdgeNext, HalfEdge);
			}
			while (HalfEdge != FaceEdge[Face]);
			if (!bValid || Loop.size() < 3) { continue; }

			const int32_t MaterialIndex = At(FaceMaterial, At(FaceDataIndices, Face));
			const std::string MaterialName = MaterialIndex >= 0 && MaterialIndex < static_cast<int32_t>(MaterialNames.size())
				? NormalizePath(MaterialNames[MaterialIndex]) : std::string("materials/default.vmat");
			const int32_t Material = Out.FindOrAddMaterial(MaterialName);

			const Vec3 FaceNormal = PolygonNormal(Out, Loop);
			for (MeshCorner& Corner : Loop)
			{
				if (Dot(Corner.Normal, Corner.Normal) < 1e-6) { Corner.Normal = FaceNormal; }
			}

			bool bFaceSubdivided = false;
			for (const int32_t Item : HalfEdges) { bFaceSubdivided = bFaceSubdivided || (bSubdivided && Levels[Item] > 0); }
			if (!bFaceSubdivided)
			{
				Triangulate(Out, Loop, Material);
				continue;
			}

			const size_t Num = Loop.size();
			Vec3 Centre;
			MeshCorner CentreCorner = Loop[0];
			for (size_t Index = 0; Index < Num; ++Index)
			{
				Centre = Centre + Out.Positions[Loop[Index].Vertex] * (1.0 / static_cast<double>(Num));
				if (Index > 0) { CentreCorner = LerpCorner(CentreCorner, Loop[Index], 1.0f / static_cast<float>(Index + 1)); }
			}
			for (size_t Index = 0; Index < Num; ++Index)
			{
				const size_t NextIndex = (Index + 1) % Num;
				const size_t PrevIndex = (Index + Num - 1) % Num;
				const int32_t Level = Levels[HalfEdges[Index]];

				CornerGrid Grid;
				Grid.HalfEdge = HalfEdges[Index];
				Grid.Face = Face;
				Grid.Material = Material;
				Grid.Size = Level > 0 ? (1 << (Level - 1)) + 1 : 2;

				const Vec3 P0 = Out.Positions[Loop[Index].Vertex];
				const Vec3 P1 = Lerp(P0, Out.Positions[Loop[NextIndex].Vertex], 0.5);
				const Vec3 P2 = Lerp(P0, Out.Positions[Loop[PrevIndex].Vertex], 0.5);
				const MeshCorner C1 = LerpCorner(Loop[Index], Loop[NextIndex], 0.5f);
				const MeshCorner C2 = LerpCorner(Loop[Index], Loop[PrevIndex], 0.5f);
				const int32_t Start = Level > 0 ? SubStart[HalfEdges[Index]] : -1;

				for (int32_t J = 0; J < Grid.Size; ++J)
				{
					for (int32_t I = 0; I < Grid.Size; ++I)
					{
						const double U = static_cast<double>(I) / (Grid.Size - 1);
						const double V = static_cast<double>(J) / (Grid.Size - 1);
						Vec3 Position = Lerp(Lerp(P0, P1, U), Lerp(P2, Centre, U), V);
						MeshCorner Corner = LerpCorner(LerpCorner(Loop[Index], C1, static_cast<float>(U)), LerpCorner(C2, CentreCorner, static_cast<float>(U)), static_cast<float>(V));
						if (Start >= 0)
						{
							const int32_t Sample = Start + J * Grid.Size + I;
							if (SubOffsets.Has(Sample, 3)) { const float* D = SubOffsets.At(Sample); Position = Position + Vec3(D[0], D[1], D[2]); }
							if (SubUVs.Has(Sample, 2)) { Corner.UV = Vec2{ SubUVs.At(Sample)[0], SubUVs.At(Sample)[1] }; }
							if (SubTints.Width == 4 || SubBlends.Width == 4)
							{
								const float KeepBlend = Corner.Blend;
								SetPaint(Corner, SubTints.Has(Sample, 4) ? SubTints.At(Sample) : nullptr, SubBlends.Has(Sample, 4) ? SubBlends.At(Sample) : nullptr);
								if (!SubBlends.Has(Sample, 4)) { Corner.Blend = KeepBlend; }
							}
						}
						Grid.Positions.push_back(Position);
						Grid.Samples.push_back(Corner);
					}
				}
				Grids.push_back(std::move(Grid));
			}
		}

		if (Grids.empty()) { return !Out.TriMaterial.empty(); }

		// Neighbouring grids can have different levels. Fine boundaries follow the coarse neighbour so no cracks open.
		// A boundary is identified by where it runs: along an edge next to a vertex, or from an edge to the face centre.
		using BoundaryKey = std::tuple<int32_t, int32_t, int32_t>;
		const auto KeyOf = [&](const CornerGrid& Grid, int32_t Side)
		{
			const int32_t Edge = Side == 0 || Side == 2 ? At(EdgeNext, Grid.HalfEdge) : Grid.HalfEdge;
			if (Side >= 2) { return BoundaryKey(1, Grid.Face, Edge); }
			const int32_t Opposite = At(EdgeOpposite, Edge);
			return BoundaryKey(0, Opposite >= 0 ? std::min(Edge, Opposite) : Edge, At(EdgeVertex, Grid.HalfEdge));
		};
		const auto SampleIndex = [](int32_t Size, int32_t Side, int32_t K)
		{
			switch (Side)
			{
			case 0: return K;                          // corner to the middle of the next edge
			case 1: return K * Size;                   // corner to the middle of its own edge
			case 2: return K * Size + Size - 1;        // middle of the next edge to the centre
			default: return (Size - 1) * Size + K;     // middle of its own edge to the centre
			}
		};
		std::map<BoundaryKey, std::vector<Vec3>> Boundaries;
		for (const CornerGrid& Grid : Grids)
		{
			for (int32_t Side = 0; Side < 4; ++Side)
			{
				std::vector<Vec3>& Line = Boundaries[KeyOf(Grid, Side)];
				if (!Line.empty() && static_cast<int32_t>(Line.size()) <= Grid.Size) { continue; }
				Line.clear();
				for (int32_t K = 0; K < Grid.Size; ++K) { Line.push_back(Grid.Positions[SampleIndex(Grid.Size, Side, K)]); }
			}
		}
		// The ends of the boundaries (vertices, edge middles, face centres) are shared by several of them.
		using JointKey = std::pair<int32_t, int32_t>;
		const auto JointsOf = [&](const CornerGrid& Grid, int32_t Side)
		{
			const auto EdgeId = [&](int32_t Edge) { const int32_t Opposite = At(EdgeOpposite, Edge); return Opposite >= 0 ? std::min(Edge, Opposite) : Edge; };
			const JointKey Vertex(0, At(EdgeVertex, Grid.HalfEdge));
			const JointKey Middle(1, EdgeId(Side == 0 || Side == 2 ? At(EdgeNext, Grid.HalfEdge) : Grid.HalfEdge));
			return Side < 2 ? std::make_pair(Vertex, Middle) : std::make_pair(Middle, JointKey(2, Grid.Face));
		};
		std::map<JointKey, std::pair<Vec3, int32_t>> Joints;
		const auto AddJoint = [&Joints](const JointKey& Key, const Vec3& P)
		{
			std::pair<Vec3, int32_t>& Joint = Joints[Key];
			Joint.first = Joint.first + P;
			++Joint.second;
		};
		for (const CornerGrid& Grid : Grids)
		{
			for (int32_t Side = 0; Side < 4; ++Side)
			{
				const std::vector<Vec3>& Line = Boundaries[KeyOf(Grid, Side)];
				const auto Ends = JointsOf(Grid, Side);
				AddJoint(Ends.first, Line.front());
				AddJoint(Ends.second, Line.back());
			}
		}
		for (const CornerGrid& Grid : Grids)
		{
			for (int32_t Side = 0; Side < 4; ++Side)
			{
				std::vector<Vec3>& Line = Boundaries[KeyOf(Grid, Side)];
				const auto Ends = JointsOf(Grid, Side);
				Line.front() = Joints[Ends.first].first * (1.0 / Joints[Ends.first].second);
				Line.back() = Joints[Ends.second].first * (1.0 / Joints[Ends.second].second);
			}
		}
		for (CornerGrid& Grid : Grids)
		{
			for (int32_t Side = 0; Side < 4; ++Side)
			{
				const std::vector<Vec3>& Line = Boundaries[KeyOf(Grid, Side)];
				for (int32_t K = 0; K < Grid.Size; ++K)
				{
					Grid.Positions[SampleIndex(Grid.Size, Side, K)] = SamplePolyline(Line, static_cast<double>(K) / (Grid.Size - 1));
				}
			}
		}

		// Weld by position so the displaced surface shades smoothly across grids and faces.
		struct CellHash
		{
			size_t operator()(const std::tuple<int64_t, int64_t, int64_t>& C) const
			{
				return static_cast<size_t>(static_cast<uint64_t>(std::get<0>(C)) * 73856093ULL ^ static_cast<uint64_t>(std::get<1>(C)) * 19349663ULL ^ static_cast<uint64_t>(std::get<2>(C)) * 83492791ULL);
			}
		};
		std::unordered_map<std::tuple<int64_t, int64_t, int64_t>, int32_t, CellHash> Welded;
		const auto WeldKey = [](const Vec3& P)
		{
			const auto Cell = [](double Value) { return std::fabs(Value) < 1e12 ? static_cast<int64_t>(std::llround(Value * 32)) : int64_t(0); };
			return std::make_tuple(Cell(P.X), Cell(P.Y), Cell(P.Z));
		};
		for (size_t Index = 0; Index < Out.Positions.size(); ++Index)
		{
			Welded.emplace(WeldKey(Out.Positions[Index]), static_cast<int32_t>(Index));
		}
		const size_t FirstGridCorner = Out.Corners.size();
		for (CornerGrid& Grid : Grids)
		{
			for (size_t Index = 0; Index < Grid.Positions.size(); ++Index)
			{
				const auto Found = Welded.emplace(WeldKey(Grid.Positions[Index]), static_cast<int32_t>(Out.Positions.size()));
				if (Found.second) { Out.Positions.push_back(Grid.Positions[Index]); }
				Grid.Samples[Index].Vertex = Found.first->second;
			}
			for (int32_t J = 0; J + 1 < Grid.Size; ++J)
			{
				for (int32_t I = 0; I + 1 < Grid.Size; ++I)
				{
					// The corner, the next edge and the previous edge follow the winding of the face.
					const MeshCorner& A = Grid.Samples[J * Grid.Size + I];
					const MeshCorner& B = Grid.Samples[J * Grid.Size + I + 1];
					const MeshCorner& C = Grid.Samples[(J + 1) * Grid.Size + I + 1];
					const MeshCorner& D = Grid.Samples[(J + 1) * Grid.Size + I];
					Out.AddTriangle(A, B, C, Grid.Material);
					Out.AddTriangle(A, C, D, Grid.Material);
				}
			}
		}

		// New normals, averaged only between triangles that meet at less than the smoothing angle.
		const double CosSmooth = std::cos(std::max(1.0, static_cast<double>(Doc.GetFloat(Node, "smoothingAngle", 40.0f))) * 3.14159265358979 / 180.0);
		std::vector<std::vector<int32_t>> VertexTris(Out.Positions.size());
		std::vector<Vec3> TriNormals(static_cast<size_t>(Out.NumTriangles()));
		for (int32_t Tri = static_cast<int32_t>(FirstGridCorner / 3); Tri < Out.NumTriangles(); ++Tri)
		{
			const Vec3& A = Out.Positions[Out.Corners[Tri * 3].Vertex];
			TriNormals[Tri] = Cross(Out.Positions[Out.Corners[Tri * 3 + 1].Vertex] - A, Out.Positions[Out.Corners[Tri * 3 + 2].Vertex] - A);
			for (int32_t K = 0; K < 3; ++K) { VertexTris[Out.Corners[Tri * 3 + K].Vertex].push_back(Tri); }
		}
		for (size_t Index = FirstGridCorner; Index < Out.Corners.size(); ++Index)
		{
			const Vec3 Own = Normalize(TriNormals[Index / 3]);
			Vec3 Sum;
			for (const int32_t Tri : VertexTris[Out.Corners[Index].Vertex])
			{
				if (Dot(Own, Normalize(TriNormals[Tri])) >= CosSmooth) { Sum = Sum + TriNormals[Tri]; }
			}
			Out.Corners[Index].Normal = Normalize(Sum);
		}
		return true;
	}

	namespace MeshPrivate
	{
		struct ModelReader
		{
			const DmxDocument& Doc;
			const ModelFilter& Filter;
			TriMesh& Out;
			Skeleton* Joints = nullptr;
			/** Joint numbers of the file to those of the skeleton. */
			std::vector<int32_t> JointMap;
			int32_t Depth = 0;

			void AddJoints(int32_t Element, int32_t Parent, std::map<int32_t, int32_t>& Added)
			{
				if (!Doc.IsValid(Element) || Depth > 256 || Added.count(Element)) { return; }
				++Depth;
				int32_t Own = Parent;
				if (Doc.TypeOf(Element) == "DmeJoint")
				{
					Own = Joints->Find(Doc.NameOf(Element));
					if (Own < 0)
					{
						const int32_t Transform = Doc.GetElement(Element, "transform");
						Joint New;
						New.Name = Doc.NameOf(Element);
						New.Parent = Parent;
						New.Position = Doc.GetVec3(Transform, "position");
						New.Rotation = Doc.GetVec4(Transform, "orientation", Vec4{ 0, 0, 0, 1 });
						Own = static_cast<int32_t>(Joints->Joints.size());
						Joints->Joints.push_back(New);
					}
					Added[Element] = Own;
				}
				for (const int32_t Child : Doc.GetInts(Element, "children")) { AddJoints(Child, Own, Added); }
				--Depth;
			}

			void ReadJoints(int32_t Model)
			{
				std::map<int32_t, int32_t> Added;
				AddJoints(Model, -1, Added);
				for (const int32_t Element : Doc.GetInts(Model, "jointList"))
				{
					const auto Found = Added.find(Element);
					JointMap.push_back(Found != Added.end() ? Found->second : -1);
				}
			}

			void ReadInfluences(int32_t VertexData, TriMesh& Part) const
			{
				const std::vector<int32_t> Indices = Doc.GetInts(VertexData, "blendindices$0");
				int32_t Width = 0;
				const std::vector<float> Weights = Doc.GetFloats(VertexData, "blendweights$0", Width);
				const size_t PerVertex = static_cast<size_t>(std::max(1, Doc.GetInt(VertexData, "jointCount", 4)));
				for (size_t Vertex = 0; Vertex < Part.Positions.size(); ++Vertex)
				{
					std::vector<std::pair<float, int32_t>> All;
					for (size_t K = 0; K < PerVertex; ++K)
					{
						const size_t Slot = Vertex * PerVertex + K;
						if (Slot >= Indices.size() || Indices[Slot] < 0 || static_cast<size_t>(Indices[Slot]) >= JointMap.size() || JointMap[Indices[Slot]] < 0) { continue; }
						const float Weight = Weights.empty() ? (K == 0 ? 1.0f : 0.0f) : Slot < Weights.size() ? Weights[Slot] : 0.0f;
						if (Weight > 0) { All.push_back({ Weight, JointMap[Indices[Slot]] }); }
					}
					std::sort(All.begin(), All.end(), [](const auto& A, const auto& B) { return A.first > B.first; });
					VertexInfluence Influence;
					float Total = 0;
					for (size_t K = 0; K < 4 && K < All.size(); ++K) { Total += All[K].first; }
					if (Total <= 0) { Influence.Weight[0] = 1; }
					else { for (size_t K = 0; K < 4 && K < All.size(); ++K) { Influence.Joint[K] = All[K].second; Influence.Weight[K] = All[K].first / Total; } }
					Part.Influences.push_back(Influence);
				}
			}

			Stream Indexed(int32_t VertexData, const char* Name, std::vector<int32_t>& Indices) const
			{
				Stream S;
				S.Values = Doc.GetFloats(VertexData, Name, S.Width);
				Indices = Doc.GetInts(VertexData, (std::string(Name) + "Indices").c_str());
				return S;
			}

			bool IsWanted(const std::string& DagName, const std::string& ShapeName) const
			{
				bool bListed = false;
				for (const std::string& Item : Filter.Exceptions)
				{
					bListed = bListed || EqualsNoCase(Item, DagName) || EqualsNoCase(Item, ShapeName);
				}
				return Filter.bExcludeByDefault ? bListed : !bListed;
			}

			void Mesh(int32_t Shape, const Affine& Transform)
			{
				int32_t VertexData = Doc.GetElement(Shape, "bindState");
				if (VertexData < 0) { VertexData = Doc.GetElement(Shape, "currentState"); }
				if (VertexData < 0)
				{
					const std::vector<int32_t> States = Doc.GetInts(Shape, "baseStates");
					VertexData = States.empty() ? -1 : States[0];
				}
				if (VertexData < 0) { return; }

				std::vector<int32_t> PositionIndices, NormalIndices, UVIndices, TintIndices, BlendIndices;
				Stream Positions = Indexed(VertexData, "position$0", PositionIndices);
				if (Positions.Width != 3) { Positions = Indexed(VertexData, "positions", PositionIndices); }
				if (Positions.Width != 3) { return; }
				const Stream Normals = Indexed(VertexData, "normal$0", NormalIndices);
				const Stream UVs = Indexed(VertexData, "texcoord$0", UVIndices);
				const Stream Tints = Indexed(VertexData, "VertexPaintTintColor$0", TintIndices);
				const Stream Blends = Indexed(VertexData, "VertexPaintBlendParams$0", BlendIndices);
				const bool bFlipV = Doc.GetBool(VertexData, "flipVCoordinates");

				TriMesh Part;
				for (int32_t Index = 0; Index < Positions.Num(); ++Index)
				{
					const float* P = Positions.At(Index);
					Part.Positions.push_back(Vec3(P[0], P[1], P[2]));
				}
				if (Joints) { ReadInfluences(VertexData, Part); }

				std::vector<MeshCorner> Loop;
				for (const int32_t FaceSet : Doc.GetInts(Shape, "faceSets"))
				{
					const int32_t Material = Part.FindOrAddMaterial(NormalizePath(Doc.GetString(Doc.GetElement(FaceSet, "material"), "mtlName", "materials/default.vmat")));
					Loop.clear();
					bool bValid = true;
					std::vector<int32_t> Faces = Doc.GetInts(FaceSet, "faces");
					Faces.push_back(-1);
					for (const int32_t Item : Faces)
					{
						if (Item >= 0)
						{
							MeshCorner Corner;
							Corner.Vertex = At(PositionIndices, Item);
							if (Corner.Vertex < 0 || Corner.Vertex >= Positions.Num()) { bValid = false; continue; }
							const int32_t N = At(NormalIndices, Item);
							if (Normals.Has(N, 3)) { Corner.Normal = Vec3(Normals.At(N)[0], Normals.At(N)[1], Normals.At(N)[2]); }
							const int32_t T = At(UVIndices, Item);
							if (UVs.Has(T, 2)) { Corner.UV = Vec2{ UVs.At(T)[0], bFlipV ? 1.0f - UVs.At(T)[1] : UVs.At(T)[1] }; }
							const int32_t C = At(TintIndices, Item);
							const int32_t B = At(BlendIndices, Item);
							SetPaint(Corner, Tints.Has(C, 4) ? Tints.At(C) : nullptr, Blends.Has(B, 4) ? Blends.At(B) : nullptr);
							Loop.push_back(Corner);
							continue;
						}
						if (bValid && Loop.size() >= 3)
						{
							const Vec3 FaceNormal = PolygonNormal(Part, Loop);
							for (MeshCorner& Corner : Loop) { if (Dot(Corner.Normal, Corner.Normal) < 1e-6) { Corner.Normal = FaceNormal; } }
							Triangulate(Part, Loop, Material);
						}
						Loop.clear();
						bValid = true;
					}
				}
				Out.Append(Part.Filtered(std::vector<bool>(Part.Materials.size(), true)), Transform, Vec4{ 1, 1, 1, 1 });
			}

			void Dag(int32_t Element, const Affine& Parent)
			{
				if (!Doc.IsValid(Element) || Depth > 64) { return; }
				++Depth;
				const int32_t Transform = Doc.GetElement(Element, "transform");
				const Affine World = Parent * Affine::FromQuaternion(Doc.GetVec3(Transform, "position"), Doc.GetVec4(Transform, "orientation", Vec4{ 0, 0, 0, 1 }));
				const int32_t Shape = Doc.GetElement(Element, "shape");
				if (Shape >= 0 && Doc.TypeOf(Shape) == "DmeMesh" && IsWanted(Doc.NameOf(Element), Doc.NameOf(Shape))) { Mesh(Shape, World); }
				for (const int32_t Child : Doc.GetInts(Element, "children")) { Dag(Child, World); }
				--Depth;
			}
		};
	}

	int32_t Skeleton::Find(const std::string& Name) const
	{
		for (size_t Index = 0; Index < Joints.size(); ++Index) { if (Joints[Index].Name == Name) { return static_cast<int32_t>(Index); } }
		return -1;
	}

	bool ReadModelMesh(const DmxDocument& Doc, const ModelFilter& Filter, const Affine& Transform, TriMesh& Out, Skeleton* Joints)
	{
		int32_t Model = Doc.GetElement(0, "model");
		if (Model < 0) { Model = Doc.GetElement(0, "skeleton"); }
		if (Model < 0) { return false; }
		const int32_t Before = Out.NumTriangles();
		MeshPrivate::ModelReader Reader{ Doc, Filter, Out, Joints, {} };
		if (Joints)
		{
			Reader.ReadJoints(Model);
			if (Joints->Joints.empty()) { return false; }
		}
		Reader.Dag(Model, Transform);
		return Out.NumTriangles() > Before;
	}

	namespace MeshPrivate
	{
		Vec4 Blend(const Vec4& A, const Vec4& B, float T)
		{
			// The short way round, also between keys of opposite sign.
			const float Sign = A.X * B.X + A.Y * B.Y + A.Z * B.Z + A.W * B.W < 0 ? -1.0f : 1.0f;
			Vec4 R{ A.X + (B.X * Sign - A.X) * T, A.Y + (B.Y * Sign - A.Y) * T, A.Z + (B.Z * Sign - A.Z) * T, A.W + (B.W * Sign - A.W) * T };
			const float Size = std::sqrt(R.X * R.X + R.Y * R.Y + R.Z * R.Z + R.W * R.W);
			if (Size < 1e-6f) { return Vec4{ 0, 0, 0, 1 }; }
			return Vec4{ R.X / Size, R.Y / Size, R.Z / Size, R.W / Size };
		}

		/** Key before a time and how far it is to the next one. */
		size_t FindKey(const std::vector<int32_t>& Times, double Time, float& OutBlend)
		{
			OutBlend = 0;
			if (Times.empty() || Time <= Times.front()) { return 0; }
			const size_t After = static_cast<size_t>(std::upper_bound(Times.begin(), Times.end(), Time) - Times.begin());
			if (After >= Times.size()) { return Times.size() - 1; }
			OutBlend = static_cast<float>((Time - Times[After - 1]) / std::max(1, Times[After] - Times[After - 1]));
			return After - 1;
		}
	}

	bool ReadAnimation(const DmxDocument& Doc, AnimationClip& Out)
	{
		using namespace MeshPrivate;
		constexpr double Ticks = 10000.0;
		const std::vector<int32_t> Clips = Doc.GetInts(Doc.GetElement(0, "animationList"), "animations");
		if (Clips.empty()) { return false; }
		const int32_t Clip = Clips[0];
		const double Rate = Doc.GetFloat(Clip, "frameRate", 30.0f);
		Out.FrameRate = Rate > 0.1 && Rate < 1000 ? Rate : 30.0;

		struct Channel { int32_t Target = -1; std::string Attribute; std::vector<int32_t> Times; std::vector<float> Values; int32_t Width = 0; };
		std::vector<Channel> Channels;
		int32_t LastTime = 0;
		for (const int32_t Element : Doc.GetInts(Clip, "channels"))
		{
			Channel New;
			New.Target = Doc.GetElement(Element, "toElement");
			New.Attribute = ToLower(Doc.GetString(Element, "toAttribute"));
			const std::vector<int32_t> Layers = Doc.GetInts(Doc.GetElement(Element, "log"), "layers");
			if (New.Target < 0 || Layers.empty()) { continue; }
			New.Times = Doc.GetInts(Layers[0], "times");
			New.Values = Doc.GetFloats(Layers[0], "values", New.Width);
			if (New.Width <= 0 || New.Times.empty()) { continue; }
			New.Times.resize(std::min(New.Times.size(), New.Values.size() / static_cast<size_t>(New.Width)));
			if (New.Times.empty() || !std::is_sorted(New.Times.begin(), New.Times.end())) { continue; }
			LastTime = std::max(LastTime, New.Times.back());
			Channels.push_back(std::move(New));
		}
		Out.NumFrames = static_cast<int32_t>(std::min(100000.0, std::floor(LastTime / Ticks * Out.FrameRate + 0.5))) + 1;

		// The channels point at the transforms of the joints; the joint itself has the name.
		std::map<int32_t, std::string> Owners;
		for (int32_t Element = 0; Element < Doc.Num(); ++Element)
		{
			if (Doc.TypeOf(Element) == "DmeJoint") { Owners[Doc.GetElement(Element, "transform")] = Doc.NameOf(Element); }
		}
		std::map<int32_t, size_t> TrackOf;
		for (const Channel& Source : Channels)
		{
			const auto Owner = Owners.find(Source.Target);
			const std::string Name = Owner != Owners.end() ? Owner->second : Doc.NameOf(Source.Target);
			if (Name.empty()) { continue; }
			if (!TrackOf.count(Source.Target))
			{
				TrackOf[Source.Target] = Out.Tracks.size();
				Out.Tracks.emplace_back();
				Out.Tracks.back().Joint = Name;
			}
			AnimationTrack& Track = Out.Tracks[TrackOf[Source.Target]];
			for (int32_t Frame = 0; Frame < Out.NumFrames; ++Frame)
			{
				float T = 0;
				const size_t Key = FindKey(Source.Times, Frame / Out.FrameRate * Ticks, T);
				const size_t Next = std::min(Key + 1, Source.Times.size() - 1);
				const float* A = &Source.Values[Key * static_cast<size_t>(Source.Width)];
				const float* B = &Source.Values[Next * static_cast<size_t>(Source.Width)];
				if (Source.Attribute == "position" && Source.Width == 3) { Track.Positions.push_back(Lerp(Vec3(A[0], A[1], A[2]), Vec3(B[0], B[1], B[2]), T)); }
				else if (Source.Attribute == "orientation" && Source.Width == 4) { Track.Rotations.push_back(Blend(Vec4{ A[0], A[1], A[2], A[3] }, Vec4{ B[0], B[1], B[2], B[3] }, T)); }
				else if (Source.Attribute == "scale" && Source.Width == 1) { Track.Scales.push_back(A[0] + (B[0] - A[0]) * T); }
			}
		}
		return !Out.Tracks.empty();
	}

	bool ReadCable(const DmxDocument& Doc, int32_t Node, TriMesh& Out)
	{
		struct Knot { Vec3 Position, In, Out; double Radius; };
		const double Radius = Doc.GetFloat(Node, "radius", 1.0f);
		std::vector<Knot> Knots;
		for (const int32_t Child : Doc.GetInts(Node, "children"))
		{
			if (Doc.TypeOf(Child) != "CMapPathNode") { continue; }
			Knots.push_back(Knot{ Doc.GetVec3(Child, "origin"), Doc.GetVec3(Child, "inTangent"), Doc.GetVec3(Child, "outTangent"),
				Radius * static_cast<double>(Doc.GetFloat(Child, "radiusScale", 1.0f)) });
		}
		if (Knots.size() < 2 || Radius <= 0) { return false; }
		if (Doc.GetBool(Node, "closedLoop")) { Knots.push_back(Knots.front()); }

		// Cubic Bezier through the nodes; the handles are stored relative to them.
		struct Ring { Vec3 Position; double Radius; double Distance; };
		std::vector<Ring> Rings;
		const double Spacing = std::max(1.0, static_cast<double>(Doc.GetFloat(Node, "tessellationSpacing", 16.0f)));
		for (size_t Index = 0; Index + 1 < Knots.size(); ++Index)
		{
			const Knot& A = Knots[Index];
			const Knot& B = Knots[Index + 1];
			const int32_t Steps = std::min(128, std::max(1, static_cast<int32_t>(std::ceil(Length(B.Position - A.Position) / Spacing))));
			for (int32_t Step = Index == 0 ? 0 : 1; Step <= Steps; ++Step)
			{
				const double T = static_cast<double>(Step) / Steps, S = 1 - T;
				const Vec3 P = A.Position * (S * S * S) + (A.Position + A.Out) * (3 * S * S * T) + (B.Position + B.In) * (3 * S * T * T) + B.Position * (T * T * T);
				const double Distance = Rings.empty() ? 0.0 : Rings.back().Distance + Length(P - Rings.back().Position);
				if (!Rings.empty() && Distance - Rings.back().Distance < 1e-4) { continue; }
				Rings.push_back(Ring{ P, A.Radius + (B.Radius - A.Radius) * T, Distance });
			}
		}
		if (Rings.size() < 2) { return false; }

		const int32_t Sides = std::min(32, std::max(3, Doc.GetInt(Node, "numSides", 8)));
		const int32_t Material = Out.FindOrAddMaterial(NormalizePath(Doc.GetString(Node, "materialName", "materials/default.vmat")));
		const double Around = Doc.GetFloat(Node, "textureRepeatsCircumference", 1.0f);
		const double Along = 1.0 / std::max(1.0, static_cast<double>(Doc.GetFloat(Node, "textureScale", 0.25f)) * 512.0);
		const int32_t Base = static_cast<int32_t>(Out.Positions.size());
		std::vector<Vec3> RingNormals;
		Vec3 Side;
		for (size_t Index = 0; Index < Rings.size(); ++Index)
		{
			const Vec3 Forward = Normalize(Rings[std::min(Index + 1, Rings.size() - 1)].Position - Rings[Index > 0 ? Index - 1 : 0].Position);
			if (Index == 0) { Side = std::fabs(Forward.Z) < 0.95 ? Vec3(0, 0, 1) : Vec3(1, 0, 0); }
			Side = Normalize(Side - Forward * Dot(Side, Forward));
			const Vec3 Other = Cross(Forward, Side);
			for (int32_t K = 0; K < Sides; ++K)
			{
				const double Angle = 2 * 3.14159265358979 * K / Sides;
				const Vec3 N = Side * std::cos(Angle) + Other * std::sin(Angle);
				RingNormals.push_back(N);
				Out.Positions.push_back(Rings[Index].Position + N * Rings[Index].Radius);
			}
		}
		const auto Corner = [&](size_t RingIndex, int32_t K)
		{
			MeshCorner C;
			const int32_t Local = static_cast<int32_t>(RingIndex) * Sides + K % Sides;
			C.Vertex = Base + Local;
			C.Normal = RingNormals[Local];
			C.UV = Vec2{ static_cast<float>(Rings[RingIndex].Distance * Along), static_cast<float>(Around * K / Sides) };
			return C;
		};
		for (size_t Index = 0; Index + 1 < Rings.size(); ++Index)
		{
			for (int32_t K = 0; K < Sides; ++K)
			{
				const MeshCorner A = Corner(Index, K), B = Corner(Index, K + 1), C = Corner(Index + 1, K + 1), D = Corner(Index + 1, K);
				Out.AddTriangle(A, B, C, Material);
				Out.AddTriangle(A, C, D, Material);
			}
		}
		return true;
	}
}
