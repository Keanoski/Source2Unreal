// Copyright (c) 2026 .keano. MIT License.
// Engine-independent maths for Source 2 space: right handed, X forward, Y left, Z up, inches.
#pragma once

#include <cmath>

namespace cs2
{
	struct Vec2 { float X = 0, Y = 0; };

	struct Vec3
	{
		double X = 0, Y = 0, Z = 0;
		Vec3() = default;
		Vec3(double InX, double InY, double InZ) : X(InX), Y(InY), Z(InZ) {}
		Vec3 operator+(const Vec3& O) const { return Vec3(X + O.X, Y + O.Y, Z + O.Z); }
		Vec3 operator-(const Vec3& O) const { return Vec3(X - O.X, Y - O.Y, Z - O.Z); }
		Vec3 operator*(double S) const { return Vec3(X * S, Y * S, Z * S); }
	};

	inline double Dot(const Vec3& A, const Vec3& B) { return A.X * B.X + A.Y * B.Y + A.Z * B.Z; }
	inline Vec3 Cross(const Vec3& A, const Vec3& B) { return Vec3(A.Y * B.Z - A.Z * B.Y, A.Z * B.X - A.X * B.Z, A.X * B.Y - A.Y * B.X); }
	inline double Length(const Vec3& A) { return std::sqrt(Dot(A, A)); }
	inline Vec3 Normalize(const Vec3& A) { const double L = Length(A); return L > 1e-12 ? A * (1.0 / L) : Vec3(); }
	inline Vec3 Lerp(const Vec3& A, const Vec3& B, double T) { return A + (B - A) * T; }

	struct Vec4 { float X = 0, Y = 0, Z = 0, W = 0; };

	/** Affine transform. AxisX/Y/Z are the images of the unit axes (scale included), Origin is the translation. */
	struct Affine
	{
		Vec3 AxisX = Vec3(1, 0, 0);
		Vec3 AxisY = Vec3(0, 1, 0);
		Vec3 AxisZ = Vec3(0, 0, 1);
		Vec3 Origin;

		Vec3 TransformVector(const Vec3& V) const { return AxisX * V.X + AxisY * V.Y + AxisZ * V.Z; }
		Vec3 TransformPoint(const Vec3& P) const { return TransformVector(P) + Origin; }

		/** (*this * O)(p) == (*this)(O(p)) */
		Affine operator*(const Affine& O) const
		{
			Affine R;
			R.AxisX = TransformVector(O.AxisX);
			R.AxisY = TransformVector(O.AxisY);
			R.AxisZ = TransformVector(O.AxisZ);
			R.Origin = TransformPoint(O.Origin);
			return R;
		}

		double Determinant() const { return Dot(AxisX, Cross(AxisY, AxisZ)); }

		Affine Inverse() const
		{
			Affine R;
			const double Det = Determinant();
			if (std::fabs(Det) < 1e-12)
			{
				return R;
			}
			const double Inv = 1.0 / Det;
			const Vec3 Row0 = Cross(AxisY, AxisZ) * Inv;
			const Vec3 Row1 = Cross(AxisZ, AxisX) * Inv;
			const Vec3 Row2 = Cross(AxisX, AxisY) * Inv;
			R.AxisX = Vec3(Row0.X, Row1.X, Row2.X);
			R.AxisY = Vec3(Row0.Y, Row1.Y, Row2.Y);
			R.AxisZ = Vec3(Row0.Z, Row1.Z, Row2.Z);
			R.Origin = R.TransformVector(Origin) * -1.0;
			return R;
		}

		/** Angles are a Source QAngle in degrees: pitch, yaw, roll. */
		static Affine FromSource(const Vec3& InOrigin, const Vec3& Angles, const Vec3& Scale)
		{
			const double ToRad = 3.14159265358979323846 / 180.0;
			const double SP = std::sin(Angles.X * ToRad), CP = std::cos(Angles.X * ToRad);
			const double SY = std::sin(Angles.Y * ToRad), CY = std::cos(Angles.Y * ToRad);
			const double SR = std::sin(Angles.Z * ToRad), CR = std::cos(Angles.Z * ToRad);
			Affine R;
			R.AxisX = Vec3(CP * CY, CP * SY, -SP) * Scale.X;
			R.AxisY = Vec3(SR * SP * CY - CR * SY, SR * SP * SY + CR * CY, SR * CP) * Scale.Y;
			R.AxisZ = Vec3(CR * SP * CY + SR * SY, CR * SP * SY - SR * CY, CR * CP) * Scale.Z;
			R.Origin = InOrigin;
			return R;
		}

		static Affine FromQuaternion(const Vec3& InOrigin, const Vec4& Q)
		{
			const double X = Q.X, Y = Q.Y, Z = Q.Z, W = Q.W;
			Affine R;
			R.AxisX = Vec3(1 - 2 * (Y * Y + Z * Z), 2 * (X * Y + Z * W), 2 * (X * Z - Y * W));
			R.AxisY = Vec3(2 * (X * Y - Z * W), 1 - 2 * (X * X + Z * Z), 2 * (Y * Z + X * W));
			R.AxisZ = Vec3(2 * (X * Z + Y * W), 2 * (Y * Z - X * W), 1 - 2 * (X * X + Y * Y));
			R.Origin = InOrigin;
			return R;
		}

		static Affine FromTranslation(const Vec3& T) { Affine R; R.Origin = T; return R; }
		static Affine FromScale(double S) { Affine R; R.AxisX.X = S; R.AxisY.Y = S; R.AxisZ.Z = S; return R; }
	};
}
