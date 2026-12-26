// Copyright (c) 2026 .keano. MIT License.
// Reader for Valve's binary DMX ("dmx encoding binary 9"), the container behind .vmap and model .dmx files.
// Attribute values stay in the file buffer and are decoded on access, so 250 MB maps load quickly.
#pragma once

#include "Cs2Math.h"

#include <cstdint>
#include <string>
#include <vector>

namespace cs2
{
	enum class EDmxType : uint8_t
	{
		Element, Int, Float, Bool, String, Binary, Time, Color, Vector2, Vector3, Vector4, QAngle, Quaternion, Matrix, UInt64, Byte, Count
	};

	struct DmxAttribute
	{
		int32_t Name = 0;
		EDmxType Type = EDmxType::Int;
		bool bArray = false;
		int32_t Count = 1;
		size_t Offset = 0;
	};

	struct DmxElement
	{
		int32_t Type = 0;
		int32_t Name = 0;
		size_t FirstAttribute = 0;
		int32_t NumAttributes = 0;
	};

	class DmxDocument
	{
	public:
		/** Takes ownership of the bytes. Returns false and fills OutError when the file cannot be read. */
		bool Load(std::vector<uint8_t>&& InData, std::string& OutError);

		int32_t Num() const { return static_cast<int32_t>(Elements.size()); }
		bool IsValid(int32_t Element) const { return Element >= 0 && Element < Num(); }
		const std::string& TypeOf(int32_t Element) const;
		const std::string& NameOf(int32_t Element) const;
		const std::string& Format() const { return FormatName; }
		int32_t FormatVersion() const { return Version; }

		const DmxAttribute* Find(int32_t Element, const char* Name) const;
		int32_t NumAttributes(int32_t Element) const;
		void GetAttribute(int32_t Element, int32_t Index, std::string& OutName, std::string& OutValue) const;

		int32_t GetElement(int32_t Element, const char* Name) const;
		int32_t GetInt(int32_t Element, const char* Name, int32_t Default = 0) const;
		float GetFloat(int32_t Element, const char* Name, float Default = 0) const;
		bool GetBool(int32_t Element, const char* Name, bool bDefault = false) const;
		std::string GetString(int32_t Element, const char* Name, const char* Default = "") const;
		Vec3 GetVec3(int32_t Element, const char* Name, const Vec3& Default = Vec3()) const;
		Vec4 GetVec4(int32_t Element, const char* Name, const Vec4& Default = Vec4()) const;
		/** 0..1 per channel */
		Vec4 GetColor(int32_t Element, const char* Name) const;

		/** Element, int, time (1/10000 s) and 64 bit arrays. */
		std::vector<int32_t> GetInts(int32_t Element, const char* Name) const;
		std::vector<std::string> GetStrings(int32_t Element, const char* Name) const;
		/** Raw floats of a float, vector2, vector3, vector4, quaternion array. OutWidth is the number of floats per item. */
		std::vector<float> GetFloats(int32_t Element, const char* Name, int32_t& OutWidth) const;

	private:
		std::string ValueToString(const DmxAttribute& Attribute) const;
		template <typename T> T ReadAt(size_t Offset) const;

		std::vector<uint8_t> Data;
		std::vector<std::string> Strings;
		std::vector<DmxElement> Elements;
		std::vector<DmxAttribute> Attributes;
		std::string FormatName;
		int32_t Version = 0;
	};

	bool EqualsNoCase(const std::string& A, const std::string& B);
	std::string ToLower(std::string Text);
	bool Contains(const std::string& Text, const char* Part);
	bool StartsWith(const std::string& Text, const char* Part);
	/** Lower case, forward slashes, no leading slash. */
	std::string NormalizePath(std::string Path);
	/** Parses up to four numbers from strings such as "255 128 0" or "[1.0 1.0 1.0 0.0]". Returns how many were found. */
	int ParseFloats(const std::string& Text, float Out[4]);
}
