// Copyright (c) 2026 .keano. MIT License.
#include "Cs2SmartProp.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>

namespace cs2
{
	namespace SmartPropPrivate
	{
		constexpr int32_t Unset = INT32_MIN;

		/** A number, a text or a vector. Booleans are numbers. */
		struct Value
		{
			enum class EKind { None, Number, Text, Vector };
			EKind Kind = EKind::None;
			double Number = 0;
			std::string Text;
			double Vector[3] = { 0, 0, 0 };

			static Value FromNumber(double N) { Value V; V.Kind = EKind::Number; V.Number = N; return V; }
			static Value FromText(const std::string& T) { Value V; V.Kind = EKind::Text; V.Text = T; return V; }
			double AsNumber(double Default = 0) const { return Kind == EKind::Number ? Number : Default; }
		};

		/** The generator Source has used since 1998 (ran1 from Numerical Recipes). */
		struct RandomStream
		{
			int32_t Seed = 0, Last = 0, Table[32] = {};

			explicit RandomStream(int32_t InSeed) : Seed(InSeed < 0 ? InSeed : -InSeed) {}

			int32_t Next()
			{
				const auto Step = [this]()
				{
					const int32_t K = Seed / 127773;
					Seed = 16807 * (Seed - K * 127773) - 2836 * K;
					if (Seed < 0) { Seed += 2147483647; }
				};
				if (Seed <= 0 || Last == 0)
				{
					Seed = -static_cast<int64_t>(Seed) < 1 ? 1 : static_cast<int32_t>(std::min<int64_t>(2147483646, -static_cast<int64_t>(Seed)));
					for (int32_t Index = 39; Index >= 0; --Index)
					{
						Step();
						if (Index < 32) { Table[Index] = Seed; }
					}
					Last = Table[0];
				}
				Step();
				const int32_t Slot = Last / (1 + 2147483646 / 32);
				Last = Table[Slot & 31];
				Table[Slot & 31] = Seed;
				return Last;
			}

			double Range(double Low, double High) { return Low + std::min(Next() / 2147483647.0, 1.0 - 1.2e-7) * (High - Low); }
		};

		/** What the functions of an expression can ask for. */
		struct Surroundings
		{
			double LinearScale = 1;
			int32_t InstanceIndex = 0;
			int32_t InstanceCount = 0;
			int32_t EvaluationDepth = 1;
			RandomStream* Random = nullptr;
		};

		using Variables = std::map<std::string, Value>;

		struct Expression
		{
			const std::string& Text;
			const Variables& Vars;
			const Surroundings& Around;
			size_t Pos = 0;
			bool bOk = true;
			int32_t Depth = 0;

			void Space() { while (Pos < Text.size() && std::isspace(static_cast<unsigned char>(Text[Pos]))) { ++Pos; } }
			bool Take(const char* Token)
			{
				Space();
				if (Text.compare(Pos, std::strlen(Token), Token) != 0) { return false; }
				Pos += std::strlen(Token);
				return true;
			}

			double Run()
			{
				Space();
				if (Pos >= Text.size()) { return 0; }
				const double Result = Ternary();
				Space();
				bOk = bOk && Pos >= Text.size();
				return Result;
			}

			double Ternary()
			{
				const double Test = Or();
				if (!Take("?")) { return Test; }
				const double A = Ternary();
				if (!Take(":")) { bOk = false; return 0; }
				const double B = Ternary();
				return Test != 0 ? A : B;
			}
			double Or() { double A = And(); while (Take("||")) { const double B = And(); A = (A != 0 || B != 0) ? 1 : 0; } return A; }
			double And() { double A = Compare(); while (Take("&&")) { const double B = Compare(); A = (A != 0 && B != 0) ? 1 : 0; } return A; }
			double Compare()
			{
				double A = Sum();
				for (;;)
				{
					if (Take("==")) { A = std::fabs(A - Sum()) < 1e-6 ? 1 : 0; }
					else if (Take("!=")) { A = std::fabs(A - Sum()) < 1e-6 ? 0 : 1; }
					else if (Take("<=")) { A = A <= Sum() ? 1 : 0; }
					else if (Take(">=")) { A = A >= Sum() ? 1 : 0; }
					else if (Take("<")) { A = A < Sum() ? 1 : 0; }
					else if (Take(">")) { A = A > Sum() ? 1 : 0; }
					else { return A; }
				}
			}
			double Sum()
			{
				double A = Product();
				for (;;)
				{
					if (Take("+")) { A += Product(); }
					else if (Take("-")) { A -= Product(); }
					else { return A; }
				}
			}
			double Product()
			{
				double A = Unary();
				for (;;)
				{
					if (Take("*")) { A *= Unary(); }
					else if (Take("/")) { const double B = Unary(); A = B != 0 ? A / B : 0; }
					else if (Take("%")) { const double B = Unary(); A = B != 0 ? std::fmod(A, B) : 0; }
					else { return A; }
				}
			}
			double Unary()
			{
				if (++Depth > 200) { bOk = false; Pos = Text.size(); return 0; }
				double Result = 0;
				if (Take("-")) { Result = -Unary(); }
				else if (Take("+")) { Result = Unary(); }
				else if (Take("!")) { Result = Unary() == 0 ? 1 : 0; }
				else { Result = Atom(); }
				--Depth;
				return Result;
			}
			double Atom()
			{
				if (Take("("))
				{
					const double Inner = Ternary();
					bOk = Take(")") && bOk;
					return Inner;
				}
				Space();
				if (Pos < Text.size() && (std::isdigit(static_cast<unsigned char>(Text[Pos])) || Text[Pos] == '.'))
				{
					char* End = nullptr;
					const double Number = std::strtod(Text.c_str() + Pos, &End);
					const size_t Next = static_cast<size_t>(End - Text.c_str());
					if (Next <= Pos) { bOk = false; Pos = Text.size(); return 0; }
					Pos = Next;
					return Number;
				}
				const size_t Start = Pos;
				while (Pos < Text.size() && (std::isalnum(static_cast<unsigned char>(Text[Pos])) || Text[Pos] == '_')) { ++Pos; }
				if (Pos == Start) { bOk = false; Pos = Text.size(); return 0; }
				const std::string Name = ToLower(Text.substr(Start, Pos - Start));
				if (Take("(")) { return Call(Name); }
				if (Name == "true") { return 1; }
				if (Name == "false") { return 0; }
				const auto Found = Vars.find(Name);
				return Found != Vars.end() ? Found->second.AsNumber() : 0;
			}
			double Call(const std::string& Name)
			{
				double Args[8] = {};
				int32_t Num = 0;
				if (!Take(")"))
				{
					do { const double Arg = Ternary(); if (Num < 8) { Args[Num++] = Arg; } } while (bOk && Take(","));
					bOk = Take(")") && bOk;
				}
				if (Name == "linearscale") { return Around.LinearScale; }
				if (Name == "instanceindex") { return Around.InstanceIndex; }
				if (Name == "instancecount") { return Around.InstanceCount; }
				if (Name == "evaluationdepth") { return Around.EvaluationDepth; }
				if (Name == "randomfloat" || Name == "randomint")
				{
					const double Pick = Around.Random ? Around.Random->Range(Args[0], Name == "randomint" ? Args[1] + 1 : Args[1]) : Args[0];
					return Name == "randomint" ? std::floor(Pick) : Pick;
				}
				if (Name == "abs") { return std::fabs(Args[0]); }
				if (Name == "min") { return std::min(Args[0], Args[1]); }
				if (Name == "max") { return std::max(Args[0], Args[1]); }
				if (Name == "clamp") { return std::max(Args[1], std::min(Args[2], Args[0])); }
				if (Name == "floor") { return std::floor(Args[0]); }
				if (Name == "ceil") { return std::ceil(Args[0]); }
				if (Name == "round") { return std::floor(Args[0] + 0.5); }
				if (Name == "sqrt") { return std::sqrt(std::max(0.0, Args[0])); }
				if (Name == "mod" || Name == "fmod") { return Args[1] != 0 ? std::fmod(Args[0], Args[1]) : 0; }
				bOk = false;
				return 0;
			}
		};

		/** Settings made in Hammer for one element, found by its path. */
		struct Handle
		{
			std::string Name;
			Vec3 DeltaMin, DeltaMax;
			double DeltaValue = 0;
		};
		struct Setting
		{
			int32_t Seed = Unset;
			int32_t Choice = Unset;
			std::vector<Handle> Handles;
		};
		using ElementPath = std::vector<int32_t>;

		struct State
		{
			Affine Transform;
			Vec4 Tint{ 1, 1, 1, 1 };
			std::vector<std::pair<std::string, std::string>> Materials;
		};
		struct SavedState
		{
			State Saved;
			Variables Vars;
		};
		/** One evaluation of a .vsmart file. */
		struct Scope
		{
			Variables Vars;
			std::map<std::string, SavedState> Saved;
			State Object;
		};

		/** Numbers from a file can be anything, and casting one that does not fit is undefined. */
		int32_t ToCount(double Number, int32_t Most) { return Number > 0 ? static_cast<int32_t>(std::min(Number, static_cast<double>(Most))) : 0; }

		bool IsClass(const Kv3Value& Node, const char* Name) { return Node.GetText("_class") == Name; }

		struct Evaluator
		{
			const SceneNode& Source;
			const FindSmartPropFunction& FindSmartProp;
			std::vector<SceneEntity>& Out;
			SmartPropNotes& Notes;
			std::map<ElementPath, Setting> Settings;
			uint32_t BaseSeed = 0;
			int32_t Budget = 100000;
			int32_t NumModels = 0;

			// Values

			Value Resolve(const Kv3Value* Node, const Scope& In, const Surroundings& Around, double Empty = 0)
			{
				Value Result;
				if (!Node || Node->Kind == Kv3Value::EKind::Null) { return Result; }
				if (Node->Kind == Kv3Value::EKind::Text)
				{
					if (Node->Text == "true") { return Value::FromNumber(1); }
					if (Node->Text == "false") { return Value::FromNumber(0); }
					char* End = nullptr;
					const double Number = std::strtod(Node->Text.c_str(), &End);
					return !Node->Text.empty() && *End == 0 ? Value::FromNumber(Number) : Value::FromText(Node->Text);
				}
				if (Node->Kind == Kv3Value::EKind::Object)
				{
					if (const Kv3Value* Text = Node->Find("m_Expression"))
					{
						Expression Parser{ Text->Text, In.Vars, Around };
						const double Number = Parser.Run();
						if (!Parser.bOk) { ++Notes.Simplified["expressions that could not be read"]; }
						return Value::FromNumber(Number);
					}
					if (const Kv3Value* Name = Node->Find("m_SourceName"))
					{
						const auto Found = In.Vars.find(ToLower(Name->Text));
						return Found != In.Vars.end() ? Found->second : Result;
					}
					if (const Kv3Value* Components = Node->Find("m_Components")) { return Resolve(Components, In, Around, Empty); }
					return Result;
				}
				Result.Kind = Value::EKind::Vector;
				for (size_t Index = 0; Index < 3; ++Index)
				{
					Result.Vector[Index] = Index < Node->Items.size() ? Resolve(&Node->Items[Index], In, Around).AsNumber(Empty) : Empty;
				}
				return Result;
			}

			double ReadNumber(const Kv3Value& Node, const char* Key, double Default, const Scope& In, const Surroundings& Around) { return Resolve(Node.Find(Key), In, Around).AsNumber(Default); }
			std::string ReadText(const Kv3Value& Node, const char* Key, const char* Default, const Scope& In, const Surroundings& Around)
			{
				const Value Found = Resolve(Node.Find(Key), In, Around);
				return Found.Kind == Value::EKind::Text ? Found.Text : std::string(Default);
			}
			Vec3 ReadVector(const Kv3Value& Node, const char* Key, const Vec3& Default, const Scope& In, const Surroundings& Around, double Empty = 0)
			{
				const Value Found = Resolve(Node.Find(Key), In, Around, Empty);
				if (Found.Kind == Value::EKind::Number) { return Vec3(Found.Number, Found.Number, Found.Number); }
				return Found.Kind == Value::EKind::Vector ? Vec3(Found.Vector[0], Found.Vector[1], Found.Vector[2]) : Default;
			}
			bool Enabled(const Kv3Value& Node, const Scope& In, const Surroundings& Around) { return ReadNumber(Node, "m_bEnabled", 1, In, Around) != 0; }

			// Settings

			const Setting* FindSetting(const ElementPath& Path) const { const auto Found = Settings.find(Path); return Found != Settings.end() ? &Found->second : nullptr; }

			/** The child that Hammer placed as a given piece of a line, or -1. */
			int32_t RecordedChild(ElementPath Path, int32_t Index) const
			{
				Path.push_back(Index);
				const auto Found = Settings.lower_bound(Path);
				if (Found == Settings.end() || Found->first.size() <= Path.size() || !std::equal(Path.begin(), Path.end(), Found->first.begin())) { return -1; }
				return Found->first[Path.size()];
			}

			int32_t SeedFor(const ElementPath& Path) const
			{
				const Setting* Found = FindSetting(Path);
				if (Found && Found->Seed != Unset) { return Found->Seed; }
				uint32_t Hash = BaseSeed ^ 2166136261u;
				for (const int32_t Part : Path) { Hash = (Hash ^ static_cast<uint32_t>(Part)) * 16777619u; }
				return static_cast<int32_t>((Hash ^ (Hash >> 15)) & 0x7FFFFFFF);
			}

			// Modifiers

			bool PassesFilter(const Kv3Value& Filter, const Scope& In, const Surroundings& Around)
			{
				if (!Enabled(Filter, In, Around)) { return true; }
				if (IsClass(Filter, "CSmartPropFilter_VariableValue"))
				{
					const Kv3Value* Test = Filter.Find("m_VariableComparison");
					if (!Test) { return true; }
					const auto Found = In.Vars.find(ToLower(Test->GetText("m_Name")));
					const Value Left = Found != In.Vars.end() ? Found->second : Value();
					const Value Right = Resolve(Test->Find("m_Value"), In, Around);
					const std::string Comparison = Test->GetText("m_Comparison");
					if (Left.Kind == Value::EKind::Text || Right.Kind == Value::EKind::Text)
					{
						const bool bEqual = EqualsNoCase(Left.Text, Right.Text);
						return Comparison == "NOT_EQUAL" ? !bEqual : bEqual;
					}
					const double A = Left.AsNumber(), B = Right.AsNumber();
					const bool bEqual = std::fabs(A - B) < 1e-6;
					if (Comparison == "NOT_EQUAL") { return !bEqual; }
					if (Comparison == "LESS") { return A < B && !bEqual; }
					if (Comparison == "LESS_OR_EQUAL") { return A < B || bEqual; }
					if (Comparison == "GREATER") { return A > B && !bEqual; }
					if (Comparison == "GREATER_OR_EQUAL") { return A > B || bEqual; }
					return bEqual;
				}
				if (IsClass(Filter, "CSmartPropFilter_Expression"))
				{
					const Kv3Value* Test = Filter.Find("m_Expression");
					Kv3Value Wrapped;
					if (Test && Test->Kind == Kv3Value::EKind::Text)
					{
						Wrapped.Kind = Kv3Value::EKind::Object;
						Wrapped.Keys.push_back("m_Expression");
						Wrapped.Items.push_back(*Test);
						Test = &Wrapped;
					}
					return Resolve(Test, In, Around).AsNumber(1) != 0;
				}
				if (IsClass(Filter, "CSmartPropFilter_Probability"))
				{
					return !Around.Random || Around.Random->Range(0, 1) < ReadNumber(Filter, "m_flProbability", 1, In, Around);
				}
				++Notes.Simplified[Filter.GetText("_class")];
				return true;
			}

			static void Rotate(State& Current, const Vec3& Angles) { Current.Transform = Current.Transform * Affine::FromSource(Vec3(), Angles, Vec3(1, 1, 1)); }

			static double Snap(double Amount, double Increment) { return Increment > 0 ? std::floor(Amount / Increment + 0.5) * Increment : Amount; }

			Vec3 RandomVector(const Kv3Value& Node, const char* MinKey, const char* MaxKey, const Scope& In, const Surroundings& Around)
			{
				const Vec3 Low = ReadVector(Node, MinKey, Vec3(), In, Around), High = ReadVector(Node, MaxKey, Vec3(), In, Around), Step = ReadVector(Node, "m_vSnapIncrement", Vec3(), In, Around);
				RandomStream& Random = *Around.Random;
				const double X = Random.Range(Low.X, High.X), Y = Random.Range(Low.Y, High.Y), Z = Random.Range(Low.Z, High.Z);
				return Vec3(Snap(X, Step.X), Snap(Y, Step.Y), Snap(Z, Step.Z));
			}

			void SetTint(const Kv3Value& Node, State& Current, const Scope& In, const Surroundings& Around)
			{
				const Kv3Value* Choices = Node.Find("m_ColorChoices");
				if (!Choices || Choices->Items.empty()) { return; }
				size_t Pick = 0;
				const std::string Selection = ReadText(Node, "m_SelectionMode", "RANDOM", In, Around);
				if (Selection == "SPECIFIC") { Pick = static_cast<size_t>(ToCount(ReadNumber(Node, "m_ColorSelection", 0, In, Around), 100000)); }
				else if (Selection == "RANDOM" && Choices->Items.size() > 1)
				{
					std::vector<double> Weights;
					for (const Kv3Value& Choice : Choices->Items) { Weights.push_back(ReadNumber(Choice, "m_flWeight", 1, In, Around)); }
					Pick = Weighted(Weights, *Around.Random);
				}
				const Vec3 Color = ReadVector(Choices->Items[std::min(Pick, Choices->Items.size() - 1)], "m_Color", Vec3(255, 255, 255), In, Around) * (1.0 / 255.0);
				const std::string Mode = ReadText(Node, "m_Mode", "MULTIPLY_OBJECT", In, Around);
				const Vec4 Base = Mode == "REPLACE" ? Vec4{ 1, 1, 1, 1 } : Mode == "MULTIPLY_CURRENT" ? Current.Tint : In.Object.Tint;
				Current.Tint = Vec4{ Base.X * static_cast<float>(Color.X), Base.Y * static_cast<float>(Color.Y), Base.Z * static_cast<float>(Color.Z), Base.W };
			}

			static size_t Weighted(const std::vector<double>& Weights, RandomStream& Random)
			{
				double Total = 0;
				for (const double Weight : Weights) { Total += std::max(0.0, Weight); }
				double Left = Random.Range(0, Total);
				size_t LastUsable = 0;
				for (size_t Index = 0; Index < Weights.size(); ++Index)
				{
					if (Weights[Index] <= 0) { continue; }
					LastUsable = Index;
					Left -= Weights[Index];
					if (Left < 0) { return Index; }
				}
				return LastUsable;
			}

			/** The handle settings are stored in the order of the operations that made them, with the name of the handle. */
			static Handle TakeHandle(const Setting* Stored, const std::string& Name, std::vector<bool>& Used)
			{
				if (!Stored) { return Handle(); }
				Used.resize(Stored->Handles.size(), false);
				for (size_t Index = 0; Index < Stored->Handles.size(); ++Index)
				{
					if (!Used[Index] && EqualsNoCase(Stored->Handles[Index].Name, Name)) { Used[Index] = true; return Stored->Handles[Index]; }
				}
				return Handle();
			}

			/** Runs the operations and filters of an element. Returns false when the element must be left out. */
			bool Modify(const Kv3Value& Element, State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				const Kv3Value* Modifiers = Element.Find("m_Modifiers");
				if (!Modifiers) { return true; }
				const Setting* Stored = FindSetting(Path);
				std::vector<bool> UsedHandles;
				Variables SetHere;
				for (const Kv3Value& Node : Modifiers->Items)
				{
					const std::string Class = Node.GetText("_class");
					if (StartsWith(Class, "CSmartPropFilter_"))
					{
						if (!PassesFilter(Node, In, Around)) { return false; }
						continue;
					}
					if (!Enabled(Node, In, Around)) { continue; }
					const auto Assign = [&](const std::string& Name, const Value& NewValue)
					{
						if (Name.empty()) { return; }
						In.Vars[ToLower(Name)] = NewValue;
						SetHere[ToLower(Name)] = NewValue;
					};
					const std::string Space = Node.GetText("m_CoordinateSpace");

					if (Class == "CSmartPropOperation_Translate")
					{
						const Vec3 Move = ReadVector(Node, "m_vPosition", Vec3(), In, Around);
						Current.Transform.Origin = Current.Transform.Origin
							+ (Space == "WORLD" ? Move : Space == "OBJECT" ? In.Object.Transform.TransformVector(Move) : Current.Transform.TransformVector(Move));
					}
					else if (Class == "CSmartPropOperation_SetPosition")
					{
						const Vec3 Position = ReadVector(Node, "m_vPosition", Vec3(), In, Around);
						Current.Transform.Origin = Space == "WORLD" ? Position : In.Object.Transform.TransformPoint(Position);
					}
					else if (Class == "CSmartPropOperation_Rotate") { Rotate(Current, ReadVector(Node, "m_vRotation", Vec3(), In, Around)); }
					else if (Class == "CSmartPropOperation_Scale") { Current.Transform = Current.Transform * Affine::FromScale(ReadNumber(Node, "m_flScale", 1, In, Around)); }
					else if (Class == "CSmartPropOperation_RandomOffset")
					{
						Current.Transform.Origin = Current.Transform.TransformPoint(RandomVector(Node, "m_vRandomPositionMin", "m_vRandomPositionMax", In, Around));
					}
					else if (Class == "CSmartPropOperation_RandomRotation") { Rotate(Current, RandomVector(Node, "m_vRandomRotationMin", "m_vRandomRotationMax", In, Around)); }
					else if (Class == "CSmartPropOperation_RandomScale")
					{
						const double Low = ReadNumber(Node, "m_flRandomScaleMin", 1, In, Around), High = ReadNumber(Node, "m_flRandomScaleMax", 1, In, Around);
						Current.Transform = Current.Transform * Affine::FromScale(Around.Random->Range(Low, High));
					}
					else if (Class == "CSmartPropOperation_SetTintColor") { SetTint(Node, Current, In, Around); }
					else if (Class == "CSmartPropOperation_SetVariable")
					{
						if (const Kv3Value* Assignment = Node.Find("m_VariableValue"))
						{
							Value NewValue = Resolve(Assignment->Find("m_Value"), In, Around);
							// An empty value means zero, "no" or an empty text.
							if (NewValue.Kind == Value::EKind::None) { NewValue = Assignment->GetText("m_DataType") == "STRING" ? Value::FromText("") : Value::FromNumber(0); }
							Assign(Assignment->GetText("m_TargetName"), NewValue);
						}
					}
					else if (Class == "CSmartPropOperation_SetVariableBool" || Class == "CSmartPropOperation_SetVariableInt" || Class == "CSmartPropOperation_SetVariableFloat")
					{
						Assign(Node.GetText("m_VariableName"), Resolve(Node.Find("m_VariableValue"), In, Around));
					}
					else if (Class == "CSmartPropOperation_CreateSizer")
					{
						const Handle Moved = TakeHandle(Stored, Node.GetText("m_Name"), UsedHandles);
						const auto Side = [&](const char* Initial, const char* Output, double Delta) { Assign(Node.GetText(Output), Value::FromNumber(ReadNumber(Node, Initial, 0, In, Around) + Delta)); };
						Side("m_flInitialMinX", "m_OutputVariableMinX", Moved.DeltaMin.X);
						Side("m_flInitialMinY", "m_OutputVariableMinY", Moved.DeltaMin.Y);
						Side("m_flInitialMinZ", "m_OutputVariableMinZ", Moved.DeltaMin.Z);
						Side("m_flInitialMaxX", "m_OutputVariableMaxX", Moved.DeltaMax.X);
						Side("m_flInitialMaxY", "m_OutputVariableMaxY", Moved.DeltaMax.Y);
						Side("m_flInitialMaxZ", "m_OutputVariableMaxZ", Moved.DeltaMax.Z);
					}
					else if (Class == "CSmartPropOperation_CreateRotator")
					{
						double Angle = ReadNumber(Node, "m_flInitialAngle", 0, In, Around) + TakeHandle(Stored, Node.GetText("m_Name"), UsedHandles).DeltaValue;
						if (ReadNumber(Node, "m_bEnforceLimits", 0, In, Around) != 0)
						{
							Angle = std::max(ReadNumber(Node, "m_flMinAngle", Angle, In, Around), std::min(ReadNumber(Node, "m_flMaxAngle", Angle, In, Around), Angle));
						}
						Assign(Node.GetText("m_OutputVariable"), Value::FromNumber(Angle));
						if (ReadNumber(Node, "m_bApplyToCurrentTransform", 1, In, Around) != 0 && Angle != 0)
						{
							const Vec3 Axis = Normalize(ReadVector(Node, "m_vRotationAxis", Vec3(0, 0, 1), In, Around));
							const double Half = Angle * 3.14159265358979323846 / 360.0;
							const Vec4 Turn{ static_cast<float>(Axis.X * std::sin(Half)), static_cast<float>(Axis.Y * std::sin(Half)), static_cast<float>(Axis.Z * std::sin(Half)), static_cast<float>(std::cos(Half)) };
							Current.Transform = Current.Transform * Affine::FromQuaternion(Vec3(), Turn);
						}
					}
					else if (Class == "CSmartPropOperation_CreateLocator") { TakeHandle(Stored, Node.GetText("m_LocatorName"), UsedHandles); }
					else if (Class == "CSmartPropOperation_SaveState") { In.Saved[ToLower(Node.GetText("m_StateName"))] = SavedState{ Current, In.Vars }; }
					else if (Class == "CSmartPropOperation_RestoreState")
					{
						const auto Found = In.Saved.find(ToLower(Node.GetText("m_StateName")));
						if (Found == In.Saved.end())
						{
							// The missing "n" is Valve's.
							if (ReadNumber(Node, "m_bDiscardIfUknown", ReadNumber(Node, "m_bDiscardIfUnknown", 0, In, Around), In, Around) != 0) { return false; }
							continue;
						}
						const SavedState Restored = Found->second;
						Current = Restored.Saved;
						In.Vars = Restored.Vars;
						for (const auto& Item : SetHere) { In.Vars[Item.first] = Item.second; }
					}
					else if (Class == "CSmartPropOperation_MaterialOverride")
					{
						if (const Kv3Value* List = Node.Find("m_MaterialReplacements"))
						{
							for (const Kv3Value& Item : List->Items)
							{
								const std::string From = NormalizePath(ReadText(Item, "m_OriginalMaterial", "", In, Around)), To = NormalizePath(ReadText(Item, "m_ReplacementMaterial", "", In, Around));
								if (!From.empty() && !To.empty() && From != To) { Current.Materials.push_back({ From, To }); }
							}
						}
					}
					else if (Class == "CSmartPropOperation_TraceInDirection") { ++Notes.Simplified["pieces that Hammer drops onto the surface below them; they were left at their own height"]; }
					else if (Class != "CSmartPropOperation_RigidDeformation") { ++Notes.Simplified[Class]; }
				}
				return true;
			}

			// Elements

			static int32_t IdOf(const Kv3Value& Element) { return std::atoi(Element.GetText("m_nElementID").c_str()); }
			static ElementPath Append(const ElementPath& Path, int32_t Part) { ElementPath Longer = Path; Longer.push_back(Part); return Longer; }

			void RunChildren(const Kv3Value& Element, State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				if (const Kv3Value* List = Element.Find("m_Children"))
				{
					for (const Kv3Value& Child : List->Items) { Visit(Child, Current, In, Path, Around); }
				}
			}

			/** Whether a list or a line may pick this child. Filters do not count: a filtered choice is still chosen, and then leaves nothing. */
			bool IsCandidate(const Kv3Value& Child, const Scope& In, const Surroundings& Around)
			{
				if (!Enabled(Child, In, Around)) { return false; }
				if (const Kv3Value* Rules = Child.Find("m_SelectionCriteria"))
				{
					for (const Kv3Value& Rule : Rules->Items)
					{
						if (!IsClass(Rule, "CSmartPropSelectionCriteria_IsValid") || !Enabled(Rule, In, Around)) { continue; }
						const Kv3Value* Test = Rule.Find("m_Expression");
						if (!Test) { continue; }
						if (Test->Kind == Kv3Value::EKind::Text)
						{
							Expression Parser{ Test->Text, In.Vars, Around };
							if (Parser.Run() == 0) { return false; }
						}
						else if (Resolve(Test, In, Around).AsNumber(1) == 0) { return false; }
					}
				}
				return true;
			}

			double WeightOf(const Kv3Value& Child, const Scope& In, const Surroundings& Around)
			{
				if (const Kv3Value* Rules = Child.Find("m_SelectionCriteria"))
				{
					for (const Kv3Value& Rule : Rules->Items)
					{
						if (IsClass(Rule, "CSmartPropSelectionCriteria_ChoiceWeight") && Enabled(Rule, In, Around)) { return ReadNumber(Rule, "m_flWeight", 1, In, Around); }
					}
				}
				return 1;
			}

			void PickOne(const Kv3Value& Element, State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				const Kv3Value* List = Element.Find("m_Children");
				if (!List || List->Items.empty()) { return; }
				const Setting* Stored = FindSetting(Path);
				const std::string Mode = ReadText(Element, "m_SelectionMode", "RANDOM", In, Around);
				std::vector<size_t> Candidates;
				std::vector<double> Weights;
				int32_t Pick = -1;
				for (size_t Index = 0; Index < List->Items.size(); ++Index)
				{
					const Kv3Value& Child = List->Items[Index];
					if (!IsCandidate(Child, In, Around)) { continue; }
					Candidates.push_back(Index);
					Weights.push_back(WeightOf(Child, In, Around));
					if (Stored && Stored->Choice != Unset && IdOf(Child) == Stored->Choice) { Pick = static_cast<int32_t>(Index); }
				}
				if (Candidates.empty()) { return; }
				if (Pick < 0 && Mode == "SPECIFIC")
				{
					const int32_t Wanted = ToCount(ReadNumber(Element, "m_SpecificChildIndex", 0, In, Around), 100000);
					if (std::find(Candidates.begin(), Candidates.end(), static_cast<size_t>(Wanted)) == Candidates.end()) { return; }
					Pick = Wanted;
				}
				if (Pick < 0) { Pick = static_cast<int32_t>(Mode == "RANDOM" ? Candidates[Weighted(Weights, *Around.Random)] : Candidates[0]); }
				const std::string Output = Element.GetText("m_OutputChoiceVariableName");
				if (!Output.empty()) { In.Vars[ToLower(Output)] = Value::FromNumber(Pick); }
				Visit(List->Items[Pick], Current, In, Path, Around);
			}

			struct LinePiece
			{
				const Kv3Value* Child = nullptr;
				double Length = 0, Min = 0, Max = 0;
				bool bScale = false;
				bool bStartCap = false, bEndCap = false;
				double Weight = 1;
				double Placed = 0;
			};

			void FitOnLine(const Kv3Value& Element, const State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				const Kv3Value* List = Element.Find("m_Children");
				const Vec3 Start = ReadVector(Element, "m_vStart", Vec3(), In, Around);
				const Vec3 Line = ReadVector(Element, "m_vEnd", Vec3(), In, Around) - Start;
				const double Total = Length(Line);
				if (!List || Total < 0.01) { return; }
				const std::string ScaleMode = ReadText(Element, "m_nScaleMode", "NONE", In, Around);
				const bool bRandom = ReadText(Element, "m_nPickMode", "LARGEST_FIRST", In, Around) == "RANDOM";

				std::vector<LinePiece> Middle, StartCaps, EndCaps;
				for (const Kv3Value& Child : List->Items)
				{
					LinePiece Piece;
					Piece.Child = &Child;
					if (const Kv3Value* Rules = Child.Find("m_SelectionCriteria"))
					{
						for (const Kv3Value& Rule : Rules->Items)
						{
							if (!Enabled(Rule, In, Around)) { continue; }
							if (IsClass(Rule, "CSmartPropSelectionCriteria_LinearLength"))
							{
								Piece.Length = ReadNumber(Rule, "m_flLength", 0, In, Around);
								Piece.bScale = ReadNumber(Rule, "m_bAllowScale", 0, In, Around) != 0;
								Piece.Min = Piece.bScale ? ReadNumber(Rule, "m_flMinLength", 0, In, Around) : Piece.Length;
								Piece.Max = Piece.bScale ? ReadNumber(Rule, "m_flMaxLength", 0, In, Around) : Piece.Length;
								if (Piece.Max <= 0) { Piece.Max = Piece.Length; }
							}
							else if (IsClass(Rule, "CSmartPropSelectionCriteria_EndCap"))
							{
								Piece.bStartCap = ReadNumber(Rule, "m_bStart", 1, In, Around) != 0;
								Piece.bEndCap = ReadNumber(Rule, "m_bEnd", 1, In, Around) != 0;
							}
						}
					}
					Piece.Weight = WeightOf(Child, In, Around);
					if (Piece.Length <= 0.01) { continue; }
					// Rules about the position along the line are checked again for every piece.
					Surroundings First = Around;
					First.InstanceIndex = First.InstanceCount = 0;
					if (!IsCandidate(Child, In, First)) { First.InstanceIndex = First.InstanceCount = 1; if (!IsCandidate(Child, In, First)) { continue; } }
					Piece.Placed = Piece.Length;
					if (Piece.bStartCap) { StartCaps.push_back(Piece); }
					if (Piece.bEndCap) { EndCaps.push_back(Piece); }
					if (!Piece.bStartCap && !Piece.bEndCap) { Middle.push_back(Piece); }
				}
				if (!bRandom) { std::stable_sort(Middle.begin(), Middle.end(), [](const LinePiece& A, const LinePiece& B) { return A.Length > B.Length; }); }

				const auto Recorded = [&](const std::vector<LinePiece>& From, int32_t Index) -> const LinePiece*
				{
					const int32_t Id = RecordedChild(Path, Index);
					for (const LinePiece& Piece : From) { if (Id >= 0 && IdOf(*Piece.Child) == Id) { return &Piece; } }
					return nullptr;
				};
				const auto Cap = [&](const std::vector<LinePiece>& Caps, int32_t Index) -> const LinePiece*
				{
					if (Caps.empty()) { return nullptr; }
					const LinePiece* Found = Recorded(Caps, Index);
					return Found ? Found : &Caps[0];
				};
				const LinePiece* First = Cap(StartCaps, 0);
				const LinePiece* Last = Cap(EndCaps, -1);
				std::vector<LinePiece> Pieces;
				if (First) { Pieces.push_back(*First); }
				double Left = Total - (First ? First->Length : 0) - (Last ? Last->Length : 0);
				const double Room = Left;
				const double Tolerance = 0.05;
				const size_t FirstMiddle = Pieces.size();
				constexpr size_t MaxPieces = 4096;

				const auto Choose = [&](double Space) -> const LinePiece*
				{
					std::vector<const LinePiece*> Fitting;
					std::vector<double> Weights;
					for (const LinePiece& Piece : Middle)
					{
						if (Piece.Length > Space + Tolerance) { continue; }
						Fitting.push_back(&Piece);
						Weights.push_back(Piece.Weight);
					}
					if (Fitting.empty()) { return nullptr; }
					return bRandom ? Fitting[Weighted(Weights, *Around.Random)] : Fitting[0];
				};

				if (ScaleMode == "SCALE_MAXIMIZE")
				{
					while (Left > Tolerance && Pieces.size() < MaxPieces)
					{
						// As few pieces as possible, stretched as far as they may be.
						const LinePiece* Best = bRandom ? Recorded(Middle, static_cast<int32_t>(Pieces.size())) : nullptr;
						for (const LinePiece& Piece : Middle) { if (!Best && Piece.Min <= Left + Tolerance) { Best = &Piece; } }
						if (!Best) { break; }
						LinePiece Piece = *Best;
						const double Share = Left / std::max(1.0, std::ceil(Left / Piece.Max - 1e-4));
						Piece.Placed = Piece.bScale ? std::max(Piece.Min, Share) : Piece.Length;
						Piece.Placed = std::max(0.01, Piece.Placed);
						Left -= Piece.Placed;
						Pieces.push_back(Piece);
					}
				}
				else
				{
					while (Left > Tolerance && Pieces.size() < MaxPieces)
					{
						const LinePiece* Piece = bRandom ? Recorded(Middle, static_cast<int32_t>(Pieces.size())) : nullptr;
						if (Piece && Piece->Length > Left + Tolerance && ScaleMode != "SCALE_EQUALLY") { Piece = nullptr; }
						if (Piece && Left < Piece->Length * 0.1) { Piece = nullptr; }
						if (!Piece) { Piece = Choose(Left); }
						if (!Piece) { break; }
						Pieces.push_back(*Piece);
						Left -= Piece->Length;
					}
					if (ScaleMode == "SCALE_END_TO_FIT" && Left > Tolerance)
					{
						const LinePiece* Filler = nullptr;
						for (const LinePiece& Piece : Middle)
						{
							if (Piece.bScale && Left >= Piece.Min - Tolerance && Left <= Piece.Max + Tolerance && (!Filler || Piece.Length < Filler->Length)) { Filler = &Piece; }
						}
						if (Filler) { Pieces.push_back(*Filler); Pieces.back().Placed = Left; }
						else if (Pieces.size() > FirstMiddle && Pieces.back().bScale && Pieces.back().Length + Left <= Pieces.back().Max + Tolerance) { Pieces.back().Placed += Left; }
					}
					else if (ScaleMode == "SCALE_EQUALLY")
					{
						const LinePiece* Smallest = nullptr;
						for (const LinePiece& Piece : Middle) { if (Piece.bScale && (!Smallest || Piece.Length < Smallest->Length)) { Smallest = &Piece; } }
						if (Smallest && (Left > Smallest->Length * 0.5 || (Pieces.size() == FirstMiddle && Left > Tolerance))) { Pieces.push_back(*Smallest); }
						double Elastic = 0, Fixed = 0;
						for (size_t Index = FirstMiddle; Index < Pieces.size(); ++Index) { (Pieces[Index].bScale ? Elastic : Fixed) += Pieces[Index].Length; }
						if (Elastic > 0 && Room - Fixed > 0)
						{
							for (size_t Index = FirstMiddle; Index < Pieces.size(); ++Index) { if (Pieces[Index].bScale) { Pieces[Index].Placed *= (Room - Fixed) / Elastic; } }
						}
					}
				}

				const Vec3 Direction = Line * (1.0 / Total);
				double At = 0;
				if (Last) { Pieces.push_back(*Last); }
				for (size_t Index = 0; Index < Pieces.size(); ++Index)
				{
					const LinePiece& Piece = Pieces[Index];
					const bool bLastCap = Last && Index + 1 == Pieces.size();
					if (bLastCap) { At = std::max(0.0, Total - Piece.Length); }
					State Placed = Current;
					Placed.Transform.Origin = Current.Transform.TransformPoint(Start + Direction * At);
					Surroundings Here = Around;
					Here.LinearScale = Piece.Placed / Piece.Length;
					Here.InstanceIndex = Here.InstanceCount = static_cast<int32_t>(Index);
					Visit(*Piece.Child, Placed, In, Append(Path, bLastCap ? -1 : static_cast<int32_t>(Index)), Here);
					At += Piece.Placed;
				}
			}

			void PlaceMultiple(const Kv3Value& Element, const State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				const int32_t Count = ToCount(ReadNumber(Element, "m_nCount", 0, In, Around), 1000);
				for (int32_t Index = 0; Index < Count; ++Index)
				{
					Surroundings Here = Around;
					Here.InstanceIndex = Here.InstanceCount = Index;
					State Placed = Current;
					RunChildren(Element, Placed, In, Append(Path, Index), Here);
				}
			}

			void PlaceInSphere(const Kv3Value& Element, const State& Current, Scope& In, const ElementPath& Path, const Surroundings& Around)
			{
				RandomStream& Random = *Around.Random;
				const double Low = ReadNumber(Element, "m_nCountMin", 1, In, Around), High = std::max(Low, ReadNumber(Element, "m_nCountMax", Low, In, Around));
				const double Inner = ReadNumber(Element, "m_flPositionRadiusInner", 0, In, Around), Outer = ReadNumber(Element, "m_flPositionRadiusOuter", 0, In, Around);
				const bool bCircle = ReadText(Element, "m_PlacementMode", "SPHERE", In, Around) == "CIRCLE";
				const int32_t Count = ToCount(Random.Range(Low, High + 1), 1000);
				for (int32_t Index = 0; Index < Count; ++Index)
				{
					const double Angle = Random.Range(0, 2 * 3.14159265358979323846), Up = bCircle ? 0 : Random.Range(-1, 1), Flat = std::sqrt(1 - Up * Up);
					const double T = Random.Range(0, 1), Radius = Inner + (Outer - Inner) * (bCircle ? std::sqrt(T) : std::cbrt(T));
					State Placed = Current;
					Placed.Transform.Origin = Current.Transform.TransformPoint(Vec3(std::cos(Angle) * Flat, std::sin(Angle) * Flat, Up) * Radius);
					Surroundings Here = Around;
					Here.InstanceIndex = Here.InstanceCount = Index;
					RunChildren(Element, Placed, In, Append(Path, Index), Here);
				}
			}

			void PlaceModel(const Kv3Value& Element, const State& Current, const Scope& In, const Surroundings& Around)
			{
				const std::string Path = NormalizePath(ReadText(Element, "m_sModelName", "", In, Around));
				if (Path.empty()) { return; }
				const Vec3 Scale = ReadVector(Element, "m_vModelScale", Vec3(1, 1, 1), In, Around, 1);
				if (std::fabs(Scale.X * Scale.Y * Scale.Z) < 1e-9) { return; }
				SceneEntity Entity;
				static_cast<SceneNode&>(Entity) = Source;
				Entity.ClassName = "smart_prop";
				Entity.World = Current.Transform;
				Entity.World.AxisX = Entity.World.AxisX * Scale.X;
				Entity.World.AxisY = Entity.World.AxisY * Scale.Y;
				Entity.World.AxisZ = Entity.World.AxisZ * Scale.Z;
				Entity.Tint = Current.Tint;
				Entity.Keys["model"] = Path;
				Entity.Keys["skin"] = ReadText(Element, "m_MaterialGroupName", "", In, Around);
				Entity.Materials = Current.Materials;
				Out.push_back(std::move(Entity));
				++NumModels;
			}

			void Visit(const Kv3Value& Element, State& Parent, Scope& In, const ElementPath& ParentPath, const Surroundings& Outer)
			{
				if (--Budget < 0 || ParentPath.size() > 128) { return; }
				if (!Enabled(Element, In, Outer)) { return; }
				const ElementPath Path = Append(ParentPath, IdOf(Element));
				RandomStream Random(SeedFor(Path));
				Surroundings Around = Outer;
				Around.Random = &Random;
				const std::string Class = Element.GetText("_class");

				State Current = Parent;
				if (!Modify(Element, Current, In, Path, Around)) { return; }

				if (Class == "CSmartPropElement_ModifyState")
				{
					// Changes what the elements after it start from.
					Parent = Current;
					RunChildren(Element, Current, In, Path, Around);
				}
				else if (Class == "CSmartPropElement_Model") { PlaceModel(Element, Current, In, Around); RunChildren(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_Group") { RunChildren(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_PickOne") { PickOne(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_FitOnLine") { FitOnLine(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_PlaceMultiple") { PlaceMultiple(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_PlaceInSphere") { PlaceInSphere(Element, Current, In, Path, Around); }
				else if (Class == "CSmartPropElement_SmartProp") { Surroundings Deeper = Around; ++Deeper.EvaluationDepth; RunFile(NormalizePath(ReadText(Element, "m_sSmartProp", "", In, Around)), Current, &In.Vars, Path, Deeper); }
				else if (Class == "CSmartPropElement_BendDeformer")
				{
					if (std::fabs(ReadNumber(Element, "m_flBendAngle", 0, In, Around)) > 0.5) { ++Notes.Simplified["bent pieces, placed straight"]; }
					RunChildren(Element, Current, In, Path, Around);
				}
				else if (Class == "CSmartPropElement_PlaceOnPath") { ++Notes.Simplified["pieces that follow a path, left out"]; }
				else { ++Notes.Simplified[Class]; }
			}

			void RunFile(const std::string& FilePath, State& Start, const Variables* Given, const ElementPath& Path, const Surroundings& Outer)
			{
				const Kv3Value* Root = FilePath.empty() ? nullptr : FindSmartProp(FilePath);
				if (!Root)
				{
					if (!FilePath.empty()) { Notes.MissingFiles.insert(FilePath); }
					return;
				}
				if (Outer.EvaluationDepth > 24) { return; }

				Scope Inside;
				Inside.Object = Start;
				Surroundings Around = Outer;
				RandomStream Random(SeedFor(Path));
				Around.Random = &Random;
				if (const Kv3Value* List = Root->Find("m_Variables"))
				{
					for (const Kv3Value& Variable : List->Items)
					{
						// A nested smart prop takes over the variables of its parent that have the same name.
						const std::string Name = ToLower(Variable.GetText("m_VariableName"));
						Value& Slot = Inside.Vars[Name];
						Slot = Resolve(Variable.Find("m_DefaultValue"), Inside, Around);
						if (!Given) { continue; }
						for (const std::string& Alias : { Name, ToLower(Variable.GetText("m_ParameterName")) })
						{
							const auto Found = Given->find(Alias);
							if (!Alias.empty() && Found != Given->end() && Found->second.Kind != Value::EKind::None) { Slot = Found->second; break; }
						}
					}
				}
				State Current = Start;
				RunChildren(*Root, Current, Inside, Path, Around);
			}

			// Map side

			static Vec3 ReadList(const DmxDocument& Doc, int32_t Element, const char* Name)
			{
				const DmxAttribute* Attribute = Doc.Find(Element, Name);
				if (!Attribute) { return Vec3(); }
				if (!Attribute->bArray) { return Doc.GetVec3(Element, Name); }
				double Numbers[3] = {};
				if (Attribute->Type == EDmxType::Int || Attribute->Type == EDmxType::UInt64)
				{
					const std::vector<int32_t> Values = Doc.GetInts(Element, Name);
					for (size_t Index = 0; Index < 3 && Index < Values.size(); ++Index) { Numbers[Index] = Values[Index]; }
				}
				else
				{
					int32_t Width = 0;
					const std::vector<float> Values = Doc.GetFloats(Element, Name, Width);
					for (size_t Index = 0; Index < 3 && Index < Values.size(); ++Index) { Numbers[Index] = Values[Index]; }
				}
				return Vec3(Numbers[0], Numbers[1], Numbers[2]);
			}

			static Value FromAttribute(const DmxDocument& Doc, int32_t Element, const char* Name)
			{
				Value Result;
				const DmxAttribute* Attribute = Doc.Find(Element, Name);
				if (!Attribute) { return Result; }
				if (Attribute->bArray)
				{
					// Colours and offsets are plain lists of numbers.
					const Vec3 List = ReadList(Doc, Element, Name);
					Result.Kind = Value::EKind::Vector;
					Result.Vector[0] = List.X; Result.Vector[1] = List.Y; Result.Vector[2] = List.Z;
					return Result;
				}
				switch (Attribute->Type)
				{
				case EDmxType::Element: return FromAttribute(Doc, Doc.GetElement(Element, Name), "value");
				case EDmxType::Int:
				case EDmxType::Byte: return Value::FromNumber(Doc.GetInt(Element, Name));
				case EDmxType::Float: return Value::FromNumber(Doc.GetFloat(Element, Name));
				case EDmxType::Bool: return Value::FromNumber(Doc.GetBool(Element, Name) ? 1 : 0);
				case EDmxType::String: return Value::FromText(Doc.GetString(Element, Name));
				case EDmxType::Color:
				{
					const Vec4 Color = Doc.GetColor(Element, Name);
					Result.Kind = Value::EKind::Vector;
					Result.Vector[0] = Color.X * 255.0; Result.Vector[1] = Color.Y * 255.0; Result.Vector[2] = Color.Z * 255.0;
					return Result;
				}
				case EDmxType::Vector3:
				{
					const Vec3 Vector = Doc.GetVec3(Element, Name);
					Result.Kind = Value::EKind::Vector;
					Result.Vector[0] = Vector.X; Result.Vector[1] = Vector.Y; Result.Vector[2] = Vector.Z;
					return Result;
				}
				default: return Result;
				}
			}

			Variables ReadMapSide()
			{
				const DmxDocument& Doc = *Source.Doc;
				Variables Parameters;
				const int32_t Data = Doc.GetElement(Source.Element, "nodeData");
				const int32_t List = Doc.GetElement(Data, "parameters");
				for (const int32_t Entry : Doc.GetInts(List, "values"))
				{
					const int32_t Item = Doc.GetElement(Entry, "value");
					Parameters[ToLower(Doc.GetString(Item, "parameterName"))] = FromAttribute(Doc, Item, "value");
				}
				for (const int32_t Entry : Doc.GetInts(Data, "configuration"))
				{
					const int32_t Item = Doc.GetElement(Entry, "value");
					Setting Stored;
					Stored.Seed = Doc.GetInt(Item, "randomSeed", Unset);
					Stored.Choice = Doc.GetInt(Item, "choiceValue", Unset);
					for (const int32_t HandleEntry : Doc.GetInts(Item, "m_LocatorConfig"))
					{
						const int32_t Element = Doc.GetElement(HandleEntry, "value");
						Handle Moved;
						Moved.Name = Doc.GetString(Element, "m_LocatorName");
						Moved.DeltaMin = ReadList(Doc, Element, "m_vDeltaMin");
						Moved.DeltaMax = ReadList(Doc, Element, "m_vDeltaMax");
						Moved.DeltaValue = Doc.GetFloat(Element, "m_flDeltaValue");
						Stored.Handles.push_back(Moved);
					}
					Settings[Doc.GetInts(Item, "elementPath")] = Stored;
				}
				BaseSeed = static_cast<uint32_t>(Doc.GetInt(Source.Element, "randomSeed"));
				return Parameters;
			}
		};
	}

	int32_t BuildSmartProp(const SceneNode& Node, const FindSmartPropFunction& FindSmartProp, std::vector<SceneEntity>& Out, SmartPropNotes& Notes)
	{
		using namespace SmartPropPrivate;
		Evaluator Run{ Node, FindSmartProp, Out, Notes, {} };
		const Variables Parameters = Run.ReadMapSide();
		State Start;
		Start.Transform = Node.World;
		Start.Tint = Node.Tint;
		Run.RunFile(NormalizePath(Node.Doc->GetString(Node.Element, "smartPropFilename")), Start, &Parameters, ElementPath(), Surroundings());
		return Run.NumModels;
	}

	void CollectSmartPropReferences(const Kv3Value& Root, std::set<std::string>& Out)
	{
		const std::string Path = NormalizePath(Root.GetText("m_sSmartProp"));
		if (!Path.empty()) { Out.insert(Path); }
		for (const Kv3Value& Item : Root.Items) { CollectSmartPropReferences(Item, Out); }
	}

	double EvaluateSmartPropExpression(const std::string& Text, const std::map<std::string, double>& InVariables, bool& bOk)
	{
		using namespace SmartPropPrivate;
		Variables Vars;
		for (const auto& Item : InVariables) { Vars[ToLower(Item.first)] = Value::FromNumber(Item.second); }
		RandomStream Random(1);
		Surroundings Around;
		Around.Random = &Random;
		Expression Parser{ Text, Vars, Around };
		const double Result = Parser.Run();
		bOk = Parser.bOk;
		return Result;
	}
}
