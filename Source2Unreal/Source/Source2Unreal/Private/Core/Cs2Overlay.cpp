// Copyright (c) 2026 .keano. MIT License.
#include "Cs2Overlay.h"

#include <algorithm>

namespace cs2
{
	namespace OverlayPrivate
	{
		struct Triangle
		{
			Vec3 A, AB, AC, N;
			/** Vertex normals, for lighting on curved surfaces. */
			Vec3 Normals[3];
			/** Corners seen along the projection. */
			double X[3], Y[3];
			double MinX, MaxX, MinY, MaxY;
		};

		struct Point { double X, Y; };

		/** Keeps the part of a convex polygon to the left of the line A-B. */
		void Clip(std::vector<Point>& Polygon, const Point& A, const Point& B)
		{
			std::vector<Point> Kept;
			const auto Side = [&](const Point& P) { return (B.X - A.X) * (P.Y - A.Y) - (B.Y - A.Y) * (P.X - A.X); };
			for (size_t Index = 0; Index < Polygon.size(); ++Index)
			{
				const Point& P = Polygon[Index];
				const Point& Q = Polygon[(Index + 1) % Polygon.size()];
				const double SP = Side(P), SQ = Side(Q);
				if (SP >= 0) { Kept.push_back(P); }
				if ((SP > 0 && SQ < 0) || (SP < 0 && SQ > 0))
				{
					const double T = SP / (SP - SQ);
					Kept.push_back(Point{ P.X + (Q.X - P.X) * T, P.Y + (Q.Y - P.Y) * T });
				}
			}
			Polygon = std::move(Kept);
		}

		double Area(const std::vector<Point>& Polygon)
		{
			double Sum = 0;
			for (size_t Index = 0; Index < Polygon.size(); ++Index)
			{
				const Point& P = Polygon[Index];
				const Point& Q = Polygon[(Index + 1) % Polygon.size()];
				Sum += P.X * Q.Y - Q.X * P.Y;
			}
			return Sum * 0.5;
		}

		/** Weights of a point in a triangle. */
		bool Barycentric(const double* X, const double* Y, const Point& P, double Out[3])
		{
			const double Det = (X[1] - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (Y[1] - Y[0]);
			if (std::fabs(Det) < 1e-12) { return false; }
			Out[1] = ((P.X - X[0]) * (Y[2] - Y[0]) - (X[2] - X[0]) * (P.Y - Y[0])) / Det;
			Out[2] = ((X[1] - X[0]) * (P.Y - Y[0]) - (P.X - X[0]) * (Y[1] - Y[0])) / Det;
			Out[0] = 1 - Out[1] - Out[2];
			return true;
		}

		/** Distance along the ray, or a negative number. */
		double Intersect(const Vec3& Origin, const Vec3& Direction, const Triangle& T)
		{
			const Vec3 P = Cross(Direction, T.AC);
			const double Det = Dot(T.AB, P);
			if (std::fabs(Det) < 1e-12) { return -1; }
			const Vec3 S = Origin - T.A;
			const double U = Dot(S, P) / Det;
			if (U < -1e-6 || U > 1 + 1e-6) { return -1; }
			const Vec3 Q = Cross(S, T.AB);
			const double V = Dot(Direction, Q) / Det;
			if (V < -1e-6 || U + V > 1 + 1e-6) { return -1; }
			return Dot(T.AC, Q) / Det;
		}

		void Grow(Vec3& Min, Vec3& Max, const Vec3& P)
		{
			Min = Vec3(std::min(Min.X, P.X), std::min(Min.Y, P.Y), std::min(Min.Z, P.Z));
			Max = Vec3(std::max(Max.X, P.X), std::max(Max.Y, P.Y), std::max(Max.Z, P.Z));
		}

		bool Overlap(const Vec3& AMin, const Vec3& AMax, const Vec3& BMin, const Vec3& BMax)
		{
			return AMin.X <= BMax.X && AMax.X >= BMin.X && AMin.Y <= BMax.Y && AMax.Y >= BMin.Y && AMin.Z <= BMax.Z && AMax.Z >= BMin.Z;
		}
	}

	void WorldPiece::ComputeBounds()
	{
		Min = Vec3(1e30, 1e30, 1e30);
		Max = Vec3(-1e30, -1e30, -1e30);
		for (const Vec3& P : Mesh.Positions) { OverlayPrivate::Grow(Min, Max, P); }
	}

	bool ProjectOverlay(TriMesh& Overlay, const std::vector<WorldPiece>& World, double MaxDistance, double SurfaceOffset)
	{
		using namespace OverlayPrivate;
		if (Overlay.TriMaterial.empty()) { return false; }

		Vec3 Up;
		for (int32_t Tri = 0; Tri < Overlay.NumTriangles(); ++Tri)
		{
			const Vec3& A = Overlay.Positions[Overlay.Corners[Tri * 3].Vertex];
			Up = Up + Cross(Overlay.Positions[Overlay.Corners[Tri * 3 + 1].Vertex] - A, Overlay.Positions[Overlay.Corners[Tri * 3 + 2].Vertex] - A);
		}
		Up = Normalize(Up);
		if (Dot(Up, Up) < 0.5) { return false; }

		const Vec3 AxisX = Normalize(Cross(std::fabs(Up.Z) < 0.9 ? Vec3(0, 0, 1) : Vec3(1, 0, 0), Up));
		const Vec3 AxisY = Cross(Up, AxisX);

		// Start a little in front, overlays are often placed exactly on the surface.
		const double Lift = 2.0;
		Vec3 Min(1e30, 1e30, 1e30), Max(-1e30, -1e30, -1e30);
		for (const Vec3& P : Overlay.Positions)
		{
			Grow(Min, Max, P + Up * Lift);
			Grow(Min, Max, P - Up * MaxDistance);
		}
		std::vector<Triangle> Candidates;
		for (const WorldPiece& Piece : World)
		{
			if (!Overlap(Min, Max, Piece.Min, Piece.Max)) { continue; }
			for (int32_t Tri = 0; Tri < Piece.Mesh.NumTriangles(); ++Tri)
			{
				const Vec3& A = Piece.Mesh.Positions[Piece.Mesh.Corners[Tri * 3].Vertex];
				const Vec3& B = Piece.Mesh.Positions[Piece.Mesh.Corners[Tri * 3 + 1].Vertex];
				const Vec3& C = Piece.Mesh.Positions[Piece.Mesh.Corners[Tri * 3 + 2].Vertex];
				Vec3 TriMin = A, TriMax = A;
				Grow(TriMin, TriMax, B);
				Grow(TriMin, TriMax, C);
				if (!Overlap(Min, Max, TriMin, TriMax)) { continue; }
				Triangle Item;
				Item.A = A;
				Item.AB = B - A;
				Item.AC = C - A;
				Item.N = Normalize(Cross(Item.AB, Item.AC));
				if (Dot(Item.N, Up) <= 0.1) { continue; }
				const Vec3 Corners[3] = { A, B, C };
				for (int32_t K = 0; K < 3; ++K)
				{
					Item.Normals[K] = Piece.Mesh.Corners[Tri * 3 + K].Normal;
					Item.X[K] = Dot(Corners[K], AxisX);
					Item.Y[K] = Dot(Corners[K], AxisY);
				}
				Item.MinX = std::min({ Item.X[0], Item.X[1], Item.X[2] });
				Item.MaxX = std::max({ Item.X[0], Item.X[1], Item.X[2] });
				Item.MinY = std::min({ Item.Y[0], Item.Y[1], Item.Y[2] });
				Item.MaxY = std::max({ Item.Y[0], Item.Y[1], Item.Y[2] });
				Candidates.push_back(Item);
			}
		}
		if (Candidates.empty()) { return false; }

		// Cut the overlay along the edges of the surface, so that every piece lies exactly on one of its triangles.
		TriMesh Draped;
		Draped.Materials = Overlay.Materials;
		double Covered = 0, Wanted = 0;
		const Triangle* Plane = nullptr;
		bool bFlat = true;

		struct Cell { MeshCorner C[3]; Point P[3]; double H[3]; int32_t Material; int32_t Depth; };
		struct Cut { const Triangle* Item; std::vector<Point> Polygon; };
		std::vector<Cell> Open;
		for (int32_t Tri = 0; Tri < Overlay.NumTriangles(); ++Tri)
		{
			Cell New;
			New.Material = Overlay.TriMaterial[Tri];
			New.Depth = 0;
			for (int32_t K = 0; K < 3; ++K)
			{
				New.C[K] = Overlay.Corners[Tri * 3 + K];
				const Vec3& P = Overlay.Positions[New.C[K].Vertex];
				New.P[K] = Point{ Dot(P, AxisX), Dot(P, AxisY) };
				New.H[K] = Dot(P, Up);
			}
			Open.push_back(New);
		}
		while (!Open.empty() && Draped.NumTriangles() < 100000)
		{
			const Cell Now = Open.back();
			Open.pop_back();
			const double X[3] = { Now.P[0].X, Now.P[1].X, Now.P[2].X }, Y[3] = { Now.P[0].Y, Now.P[1].Y, Now.P[2].Y };
			const double CellArea = Area({ Now.P[0], Now.P[1], Now.P[2] });
			if (CellArea <= 1e-9) { continue; }
			const double MinX = std::min({ X[0], X[1], X[2] }), MaxX = std::max({ X[0], X[1], X[2] });
			const double MinY = std::min({ Y[0], Y[1], Y[2] }), MaxY = std::max({ Y[0], Y[1], Y[2] });
			std::vector<const Triangle*> Near;
			for (const Triangle& Item : Candidates)
			{
				if (Item.MinX <= MaxX && Item.MaxX >= MinX && Item.MinY <= MaxY && Item.MaxY >= MinY) { Near.push_back(&Item); }
			}

			const auto FirstBehind = [&](const Point& P) -> const Triangle*
			{
				double Weights[3];
				if (!Barycentric(X, Y, P, Weights)) { return nullptr; }
				const Vec3 Origin = AxisX * P.X + AxisY * P.Y + Up * (Now.H[0] * Weights[0] + Now.H[1] * Weights[1] + Now.H[2] * Weights[2] + Lift);
				const Triangle* First = nullptr;
				double Nearest = MaxDistance + Lift;
				for (const Triangle* Other : Near)
				{
					// The first one wins where two brushes share a surface.
					const double Distance = Intersect(Origin, Up * -1.0, *Other);
					if (Distance >= 0 && Distance < Nearest - (First ? 0.01 : 0.0)) { Nearest = Distance; First = Other; }
				}
				return First;
			};

			std::vector<Cut> Cuts;
			// Dense surfaces are handled in small portions, everything is compared with everything below.
			const bool bCrowded = Near.size() > 64;
			bool bMixed = bCrowded;
			for (const Triangle* Item : Near)
			{
				if (bCrowded && Now.Depth < 8 && std::max(MaxX - MinX, MaxY - MinY) > 8.0) { break; }
				std::vector<Point> Polygon{ Now.P[0], Now.P[1], Now.P[2] };
				for (int32_t K = 0; K < 3 && Polygon.size() >= 3; ++K)
				{
					Clip(Polygon, Point{ Item->X[K], Item->Y[K] }, Point{ Item->X[(K + 1) % 3], Item->Y[(K + 1) % 3] });
				}
				if (Polygon.size() < 3 || Area(Polygon) <= 1e-7) { continue; }
				Point Middle{ 0, 0 };
				for (const Point& P : Polygon) { Middle.X += P.X / static_cast<double>(Polygon.size()); Middle.Y += P.Y / static_cast<double>(Polygon.size()); }
				const bool bVisible = FirstBehind(Middle) == Item;
				for (const Point& P : Polygon)
				{
					bMixed = bMixed || (FirstBehind(Point{ P.X + (Middle.X - P.X) * 0.02, P.Y + (Middle.Y - P.Y) * 0.02 }) == Item) != bVisible;
				}
				if (bVisible) { Cuts.push_back(Cut{ Item, std::move(Polygon) }); }
			}

			if (bMixed && Now.Depth < 8 && std::max(MaxX - MinX, MaxY - MinY) > 8.0)
			{
				// Something in front hides a part: look closer.
				MeshCorner M[3];
				Point Q[3];
				double R[3];
				for (int32_t K = 0; K < 3; ++K)
				{
					const int32_t L = (K + 1) % 3;
					M[K] = Now.C[K];
					M[K].UV = Vec2{ (Now.C[K].UV.X + Now.C[L].UV.X) * 0.5f, (Now.C[K].UV.Y + Now.C[L].UV.Y) * 0.5f };
					M[K].Blend = (Now.C[K].Blend + Now.C[L].Blend) * 0.5f;
					for (int32_t Channel = 0; Channel < 3; ++Channel) { M[K].Tint[Channel] = (Now.C[K].Tint[Channel] + Now.C[L].Tint[Channel]) * 0.5f; }
					Q[K] = Point{ (X[K] + X[L]) * 0.5, (Y[K] + Y[L]) * 0.5 };
					R[K] = (Now.H[K] + Now.H[L]) * 0.5;
				}
				const int32_t Next = Now.Depth + 1;
				Open.push_back(Cell{ { Now.C[0], M[0], M[2] }, { Now.P[0], Q[0], Q[2] }, { Now.H[0], R[0], R[2] }, Now.Material, Next });
				Open.push_back(Cell{ { M[0], Now.C[1], M[1] }, { Q[0], Now.P[1], Q[1] }, { R[0], Now.H[1], R[1] }, Now.Material, Next });
				Open.push_back(Cell{ { M[2], M[1], Now.C[2] }, { Q[2], Q[1], Now.P[2] }, { R[2], R[1], Now.H[2] }, Now.Material, Next });
				Open.push_back(Cell{ { M[0], M[1], M[2] }, { Q[0], Q[1], Q[2] }, { R[0], R[1], R[2] }, Now.Material, Next });
				continue;
			}

			Wanted += CellArea;
			for (const Cut& Part : Cuts)
			{
				const Triangle& Item = *Part.Item;
				Covered += Area(Part.Polygon);
				if (!Plane) { Plane = &Item; }
				bFlat = bFlat && Dot(Plane->N, Item.N) > 0.99999 && std::fabs(Dot(Plane->N, Item.A - Plane->A)) < 0.02;

				std::vector<MeshCorner> Ring;
				for (const Point& P : Part.Polygon)
				{
					double Weights[3], Surface[3];
					if (!Barycentric(X, Y, P, Weights) || !Barycentric(Item.X, Item.Y, P, Surface)) { break; }
					MeshCorner Corner = Now.C[0];
					Corner.UV = Vec2{ 0, 0 };
					Corner.Blend = 0;
					for (int32_t Channel = 0; Channel < 3; ++Channel) { Corner.Tint[Channel] = 0; }
					for (int32_t K = 0; K < 3; ++K)
					{
						const float W = static_cast<float>(Weights[K]);
						Corner.UV.X += Now.C[K].UV.X * W;
						Corner.UV.Y += Now.C[K].UV.Y * W;
						Corner.Blend += Now.C[K].Blend * W;
						for (int32_t Channel = 0; Channel < 3; ++Channel) { Corner.Tint[Channel] += Now.C[K].Tint[Channel] * W; }
					}
					const Vec3 Smooth = Normalize(Item.Normals[0] * Surface[0] + Item.Normals[1] * Surface[1] + Item.Normals[2] * Surface[2]);
					Corner.Normal = Dot(Smooth, Item.N) > 0.2 ? Smooth : Item.N;
					Corner.Vertex = static_cast<int32_t>(Draped.Positions.size());
					Draped.Positions.push_back(Item.A + Item.AB * Surface[1] + Item.AC * Surface[2] + Item.N * SurfaceOffset);
					Ring.push_back(Corner);
				}
				for (size_t Index = 2; Index < Ring.size(); ++Index) { Draped.AddTriangle(Ring[0], Ring[Index - 1], Ring[Index], Now.Material); }
			}
		}
		if (Draped.TriMaterial.empty()) { return false; }

		if (bFlat && Covered > Wanted * 0.999)
		{
			// One flat wall behind all of it: the overlay as it was drawn, moved onto that wall.
			for (Vec3& P : Overlay.Positions)
			{
				P = P - Up * (Dot(P - Plane->A, Plane->N) / Dot(Up, Plane->N)) + Plane->N * SurfaceOffset;
			}
			for (MeshCorner& Corner : Overlay.Corners) { Corner.Normal = Plane->N; }
			return true;
		}
		Overlay = Draped.Filtered(std::vector<bool>(Draped.Materials.size(), true));
		return true;
	}
}
