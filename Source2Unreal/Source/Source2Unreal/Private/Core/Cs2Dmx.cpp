// Copyright (c) 2026 .keano. MIT License.
#include "Cs2Dmx.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sstream>

namespace cs2
{
	namespace DmxPrivate
	{
		const std::string EmptyString;

		size_t SizeOf(EDmxType Type)
		{
			switch (Type)
			{
			case EDmxType::Bool:
			case EDmxType::Byte: return 1;
			case EDmxType::Vector2:
			case EDmxType::UInt64: return 8;
			case EDmxType::Vector3:
			case EDmxType::QAngle: return 12;
			case EDmxType::Vector4:
			case EDmxType::Quaternion: return 16;
			case EDmxType::Matrix: return 64;
			default: return 4;
			}
		}

		/** Bounds-checked cursor. Once a read fails everything after it fails too. */
		struct Cursor
		{
			const std::vector<uint8_t>& Bytes;
			size_t Pos = 0;
			bool bOk = true;

			explicit Cursor(const std::vector<uint8_t>& InBytes) : Bytes(InBytes) {}

			size_t Left() const { return Bytes.size() - Pos; }

			bool Skip(size_t Num)
			{
				if (!bOk || Num > Left()) { bOk = false; return false; }
				Pos += Num;
				return true;
			}

			int32_t Int()
			{
				int32_t Value = 0;
				if (!bOk || Left() < 4) { bOk = false; return 0; }
				std::memcpy(&Value, Bytes.data() + Pos, 4);
				Pos += 4;
				return Value;
			}

			uint8_t Byte()
			{
				if (!bOk || Left() < 1) { bOk = false; return 0; }
				return Bytes[Pos++];
			}

			bool CString(std::string* Out)
			{
				if (!bOk) { return false; }
				const void* End = Left() ? std::memchr(Bytes.data() + Pos, 0, Left()) : nullptr;
				if (!End) { bOk = false; return false; }
				const size_t Length = static_cast<const uint8_t*>(End) - (Bytes.data() + Pos);
				if (Out) { Out->assign(reinterpret_cast<const char*>(Bytes.data() + Pos), Length); }
				Pos += Length + 1;
				return true;
			}
		};

		/** Reads the type byte and steps over the value. */
		bool ReadAttribute(Cursor& In, bool bInlineString, DmxAttribute& Out)
		{
			const int32_t NumTypes = static_cast<int32_t>(EDmxType::Count);
			const int32_t Id = static_cast<int32_t>(In.Byte()) - 1;
			if (!In.bOk || Id < 0 || Id >= NumTypes * 3) { In.bOk = false; return false; }

			Out.Type = static_cast<EDmxType>(Id % NumTypes);
			Out.bArray = Id >= NumTypes;
			Out.Count = Out.bArray ? In.Int() : 1;
			Out.Offset = In.Pos;
			if (!In.bOk || Out.Count < 0) { In.bOk = false; return false; }

			if (Out.Type == EDmxType::String)
			{
				if (!Out.bArray && !bInlineString) { return In.Skip(4); }
				for (int32_t Index = 0; Index < Out.Count && In.bOk; ++Index) { In.CString(nullptr); }
				return In.bOk;
			}
			if (Out.Type == EDmxType::Binary)
			{
				for (int32_t Index = 0; Index < Out.Count && In.bOk; ++Index)
				{
					const int32_t Length = In.Int();
					if (Length < 0) { In.bOk = false; }
					else { In.Skip(static_cast<size_t>(Length)); }
				}
				return In.bOk;
			}
			if (Out.Type == EDmxType::Element)
			{
				// -2 is a reference to an element outside of the file, followed by its id as text.
				for (int32_t Index = 0; Index < Out.Count && In.bOk; ++Index)
				{
					if (In.Int() == -2) { In.CString(nullptr); }
				}
				return In.bOk;
			}
			return In.Skip(SizeOf(Out.Type) * static_cast<size_t>(Out.Count));
		}
	}

	bool EqualsNoCase(const std::string& A, const std::string& B)
	{
		if (A.size() != B.size()) { return false; }
		for (size_t Index = 0; Index < A.size(); ++Index)
		{
			const char L = A[Index], R = B[Index];
			const char LL = (L >= 'A' && L <= 'Z') ? static_cast<char>(L + 32) : L;
			const char RL = (R >= 'A' && R <= 'Z') ? static_cast<char>(R + 32) : R;
			if (LL != RL) { return false; }
		}
		return true;
	}

	std::string ToLower(std::string Text)
	{
		for (char& C : Text) { if (C >= 'A' && C <= 'Z') { C = static_cast<char>(C + 32); } }
		return Text;
	}

	bool Contains(const std::string& Text, const char* Part) { return Text.find(Part) != std::string::npos; }
	bool StartsWith(const std::string& Text, const char* Part) { return Text.compare(0, std::strlen(Part), Part) == 0; }

	std::string NormalizePath(std::string Path)
	{
		Path = ToLower(std::move(Path));
		for (char& C : Path) { if (C == '\\') { C = '/'; } }
		size_t Start = 0;
		while (Start < Path.size() && (Path[Start] == '/' || Path[Start] == ' ')) { ++Start; }
		size_t End = Path.size();
		while (End > Start && Path[End - 1] == ' ') { --End; }
		return Path.substr(Start, End - Start);
	}

	int ParseFloats(const std::string& Text, float Out[4])
	{
		int Num = 0;
		const char* At = Text.c_str();
		while (*At && Num < 4)
		{
			const bool bNumber = (*At >= '0' && *At <= '9') || *At == '-' || *At == '+' || *At == '.';
			if (!bNumber) { ++At; continue; }
			char* End = nullptr;
			const float Value = std::strtof(At, &End);
			if (End == At) { ++At; continue; }
			Out[Num++] = std::isfinite(Value) ? Value : 0.0f;
			At = End;
		}
		return Num;
	}

	bool DmxDocument::Load(std::vector<uint8_t>&& InData, std::string& OutError)
	{
		using namespace DmxPrivate;

		Data = std::move(InData);
		Strings.clear();
		Elements.clear();
		Attributes.clear();

		std::string Header(reinterpret_cast<const char*>(Data.data()), Data.size() < 160 ? Data.size() : 160);
		Header = Header.substr(0, Header.find('\n'));
		// <!-- dmx encoding binary 9 format vmap 40 -->
		std::istringstream Words(Header);
		std::string Open, Dmx, EncodingWord, Encoding, FormatWord, FormatText;
		int32_t EncodingVersion = 0, FormatNumber = 0;
		Words >> Open >> Dmx >> EncodingWord >> Encoding >> EncodingVersion >> FormatWord >> FormatText >> FormatNumber;
		if (Words.fail() || Open != "<!--" || Dmx != "dmx")
		{
			OutError = "This is not a DMX file. Compiled maps (.vmap_c, .vpk) have to be decompiled with Source 2 Viewer first.";
			return false;
		}
		if (Encoding != "binary" || EncodingVersion != 9)
		{
			OutError = "Unsupported DMX encoding '" + Encoding + " " + std::to_string(EncodingVersion) + "'. Open the file in Hammer and save it again.";
			return false;
		}
		FormatName = FormatText;
		Version = FormatNumber;

		Cursor In(Data);
		In.CString(nullptr);

		// Prefix elements: thumbnail and asset references, not needed here.
		const int32_t NumPrefix = In.Int();
		for (int32_t Index = 0; Index < NumPrefix && In.bOk; ++Index)
		{
			const int32_t NumAttr = In.Int();
			for (int32_t A = 0; A < NumAttr && In.bOk; ++A)
			{
				DmxAttribute Unused;
				In.CString(nullptr);
				ReadAttribute(In, true, Unused);
			}
		}

		const int32_t NumStrings = In.Int();
		if (In.bOk && NumStrings >= 0 && static_cast<size_t>(NumStrings) <= In.Left())
		{
			Strings.resize(static_cast<size_t>(NumStrings));
			for (std::string& Text : Strings) { if (!In.CString(&Text)) { break; } }
		}
		else { In.bOk = false; }

		const int32_t NumElements = In.Int();
		if (In.bOk && NumElements >= 0 && static_cast<size_t>(NumElements) <= In.Left() / 24)
		{
			Elements.resize(static_cast<size_t>(NumElements));
			for (DmxElement& Element : Elements)
			{
				Element.Type = In.Int();
				Element.Name = In.Int();
				In.Skip(16);
			}
			for (DmxElement& Element : Elements)
			{
				Element.FirstAttribute = Attributes.size();
				const int32_t NumAttr = In.Int();
				for (int32_t A = 0; A < NumAttr && In.bOk; ++A)
				{
					DmxAttribute Attribute;
					Attribute.Name = In.Int();
					if (ReadAttribute(In, false, Attribute)) { Attributes.push_back(Attribute); }
				}
				Element.NumAttributes = static_cast<int32_t>(Attributes.size() - Element.FirstAttribute);
				if (!In.bOk) { break; }
			}
		}
		else { In.bOk = false; }

		if (!In.bOk || Elements.empty())
		{
			OutError = "The file is damaged or truncated.";
			Elements.clear();
			return false;
		}
		return true;
	}

	template <typename T> T DmxDocument::ReadAt(size_t Offset) const
	{
		// Offsets were validated while loading.
		T Value;
		std::memcpy(&Value, Data.data() + Offset, sizeof(T));
		return Value;
	}

	const std::string& DmxDocument::TypeOf(int32_t Element) const
	{
		if (!IsValid(Element)) { return DmxPrivate::EmptyString; }
		const int32_t Id = Elements[Element].Type;
		return Id >= 0 && Id < static_cast<int32_t>(Strings.size()) ? Strings[Id] : DmxPrivate::EmptyString;
	}

	const std::string& DmxDocument::NameOf(int32_t Element) const
	{
		if (!IsValid(Element)) { return DmxPrivate::EmptyString; }
		const int32_t Id = Elements[Element].Name;
		return Id >= 0 && Id < static_cast<int32_t>(Strings.size()) ? Strings[Id] : DmxPrivate::EmptyString;
	}

	const DmxAttribute* DmxDocument::Find(int32_t Element, const char* Name) const
	{
		if (!IsValid(Element)) { return nullptr; }
		const DmxElement& Item = Elements[Element];
		for (int32_t Index = 0; Index < Item.NumAttributes; ++Index)
		{
			const DmxAttribute& Attribute = Attributes[Item.FirstAttribute + Index];
			if (Attribute.Name >= 0 && Attribute.Name < static_cast<int32_t>(Strings.size()) && Strings[Attribute.Name] == Name)
			{
				return &Attribute;
			}
		}
		return nullptr;
	}

	int32_t DmxDocument::NumAttributes(int32_t Element) const { return IsValid(Element) ? Elements[Element].NumAttributes : 0; }

	std::string DmxDocument::ValueToString(const DmxAttribute& Attribute) const
	{
		if (Attribute.bArray) { return std::string(); }
		char Buffer[96] = {};
		switch (Attribute.Type)
		{
		case EDmxType::String:
		{
			const int32_t Id = ReadAt<int32_t>(Attribute.Offset);
			return Id >= 0 && Id < static_cast<int32_t>(Strings.size()) ? Strings[Id] : std::string();
		}
		case EDmxType::Int: std::snprintf(Buffer, sizeof(Buffer), "%d", ReadAt<int32_t>(Attribute.Offset)); break;
		case EDmxType::Float: std::snprintf(Buffer, sizeof(Buffer), "%g", static_cast<double>(ReadAt<float>(Attribute.Offset))); break;
		case EDmxType::Bool: return Data[Attribute.Offset] ? "1" : "0";
		case EDmxType::Vector3:
		case EDmxType::QAngle:
			std::snprintf(Buffer, sizeof(Buffer), "%g %g %g", static_cast<double>(ReadAt<float>(Attribute.Offset)),
				static_cast<double>(ReadAt<float>(Attribute.Offset + 4)), static_cast<double>(ReadAt<float>(Attribute.Offset + 8)));
			break;
		case EDmxType::Color:
			std::snprintf(Buffer, sizeof(Buffer), "%d %d %d %d", Data[Attribute.Offset], Data[Attribute.Offset + 1], Data[Attribute.Offset + 2], Data[Attribute.Offset + 3]);
			break;
		default: break;
		}
		return Buffer;
	}

	void DmxDocument::GetAttribute(int32_t Element, int32_t Index, std::string& OutName, std::string& OutValue) const
	{
		OutName.clear();
		OutValue.clear();
		if (Index < 0 || Index >= NumAttributes(Element)) { return; }
		const DmxAttribute& Attribute = Attributes[Elements[Element].FirstAttribute + Index];
		if (Attribute.Name >= 0 && Attribute.Name < static_cast<int32_t>(Strings.size())) { OutName = Strings[Attribute.Name]; }
		OutValue = ValueToString(Attribute);
	}

	int32_t DmxDocument::GetElement(int32_t Element, const char* Name) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || Attribute->bArray || Attribute->Type != EDmxType::Element) { return -1; }
		const int32_t Id = ReadAt<int32_t>(Attribute->Offset);
		return IsValid(Id) ? Id : -1;
	}

	int32_t DmxDocument::GetInt(int32_t Element, const char* Name, int32_t Default) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		return Attribute && !Attribute->bArray && Attribute->Type == EDmxType::Int ? ReadAt<int32_t>(Attribute->Offset) : Default;
	}

	float DmxDocument::GetFloat(int32_t Element, const char* Name, float Default) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		return Attribute && !Attribute->bArray && Attribute->Type == EDmxType::Float ? ReadAt<float>(Attribute->Offset) : Default;
	}

	bool DmxDocument::GetBool(int32_t Element, const char* Name, bool bDefault) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		return Attribute && !Attribute->bArray && Attribute->Type == EDmxType::Bool ? Data[Attribute->Offset] != 0 : bDefault;
	}

	std::string DmxDocument::GetString(int32_t Element, const char* Name, const char* Default) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		return Attribute && !Attribute->bArray ? ValueToString(*Attribute) : std::string(Default);
	}

	Vec3 DmxDocument::GetVec3(int32_t Element, const char* Name, const Vec3& Default) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || Attribute->bArray || (Attribute->Type != EDmxType::Vector3 && Attribute->Type != EDmxType::QAngle)) { return Default; }
		return Vec3(ReadAt<float>(Attribute->Offset), ReadAt<float>(Attribute->Offset + 4), ReadAt<float>(Attribute->Offset + 8));
	}

	Vec4 DmxDocument::GetVec4(int32_t Element, const char* Name, const Vec4& Default) const
	{
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || Attribute->bArray || (Attribute->Type != EDmxType::Vector4 && Attribute->Type != EDmxType::Quaternion)) { return Default; }
		return ReadAt<Vec4>(Attribute->Offset);
	}

	Vec4 DmxDocument::GetColor(int32_t Element, const char* Name) const
	{
		Vec4 Color{ 1, 1, 1, 1 };
		const DmxAttribute* Attribute = Find(Element, Name);
		if (Attribute && !Attribute->bArray && Attribute->Type == EDmxType::Color)
		{
			const uint8_t* At = Data.data() + Attribute->Offset;
			Color = Vec4{ At[0] / 255.0f, At[1] / 255.0f, At[2] / 255.0f, At[3] / 255.0f };
		}
		return Color;
	}

	std::vector<int32_t> DmxDocument::GetInts(int32_t Element, const char* Name) const
	{
		std::vector<int32_t> Out;
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || !Attribute->bArray || Attribute->Count == 0) { return Out; }
		if (Attribute->Type == EDmxType::Int || Attribute->Type == EDmxType::Time)
		{
			Out.resize(static_cast<size_t>(Attribute->Count));
			std::memcpy(Out.data(), Data.data() + Attribute->Offset, Out.size() * 4);
		}
		else if (Attribute->Type == EDmxType::UInt64)
		{
			for (int32_t Index = 0; Index < Attribute->Count; ++Index)
			{
				uint64_t Wide = 0;
				std::memcpy(&Wide, Data.data() + Attribute->Offset + static_cast<size_t>(Index) * 8, 8);
				Out.push_back(static_cast<int32_t>(Wide));
			}
		}
		else if (Attribute->Type == EDmxType::Element)
		{
			DmxPrivate::Cursor In(Data);
			In.Pos = Attribute->Offset;
			for (int32_t Index = 0; Index < Attribute->Count; ++Index)
			{
				const int32_t Id = In.Int();
				if (Id == -2) { In.CString(nullptr); }
				Out.push_back(IsValid(Id) ? Id : -1);
			}
		}
		return Out;
	}

	std::vector<std::string> DmxDocument::GetStrings(int32_t Element, const char* Name) const
	{
		std::vector<std::string> Out;
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || !Attribute->bArray || Attribute->Type != EDmxType::String) { return Out; }
		DmxPrivate::Cursor In(Data);
		In.Pos = Attribute->Offset;
		for (int32_t Index = 0; Index < Attribute->Count; ++Index)
		{
			std::string Text;
			In.CString(&Text);
			Out.push_back(std::move(Text));
		}
		return Out;
	}

	std::vector<float> DmxDocument::GetFloats(int32_t Element, const char* Name, int32_t& OutWidth) const
	{
		std::vector<float> Out;
		OutWidth = 0;
		const DmxAttribute* Attribute = Find(Element, Name);
		if (!Attribute || !Attribute->bArray) { return Out; }
		switch (Attribute->Type)
		{
		case EDmxType::Float: OutWidth = 1; break;
		case EDmxType::Vector2: OutWidth = 2; break;
		case EDmxType::Vector3: OutWidth = 3; break;
		case EDmxType::Vector4:
		case EDmxType::Quaternion: OutWidth = 4; break;
		default: return Out;
		}
		Out.resize(static_cast<size_t>(Attribute->Count) * static_cast<size_t>(OutWidth));
		if (!Out.empty()) { std::memcpy(Out.data(), Data.data() + Attribute->Offset, Out.size() * 4); }
		return Out;
	}
}
