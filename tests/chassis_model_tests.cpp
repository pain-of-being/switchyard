// Portable tests for Source/MechPrototype/ChassisModel.h and .cpp; no engine or framework needed.
//
// GCC:  g++ -std=c++17 -Wall -Wextra -pedantic -Werror -I Source/MechPrototype
//           Tests/chassis_model_tests.cpp Source/MechPrototype/ChassisModel.cpp -o chassis_model_tests
// MSVC: cl /std:c++17 /W4 /WX /EHsc /I Source/MechPrototype
//           Tests/chassis_model_tests.cpp Source/MechPrototype/ChassisModel.cpp

#include "ChassisModel.h"
#include "TimberWolfArsenal.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <limits>

#define CHECK(Context, Condition) Expect((Condition), #Condition, (Context), __LINE__)

using namespace MechChassis;

namespace
{
	constexpr float NaN = std::numeric_limits<float>::quiet_NaN();
	int Failures = 0;

	void Expect(bool bPassed, const char* Expression, const char* Context, int Line)
	{
		if (!bPassed)
		{
			++Failures;
			std::printf("FAIL line %d [%s]: %s\n", Line, Context, Expression);
		}
	}

	bool Near(float Actual, float Expected, float Tolerance)
	{
		return std::fabs(Actual - Expected) <= Tolerance;
	}

	bool Near(const FVec3& Actual, const FVec3& Expected)
	{
		return Near(Actual.X, Expected.X, 0.01f) && Near(Actual.Y, Expected.Y, 0.01f) && Near(Actual.Z, Expected.Z, 0.01f);
	}

	bool IsFull(const FChassisDamageModel& Model, ERegion Region)
	{
		const FRegionDefinition& Definition = GetRegionDefinition(DefaultChassis, Region);
		const FRegionHealth& Health = Model.GetHealth(Region);
		return Health.Armor == Definition.MaxArmor && Health.Structure == Definition.MaxStructure && !Model.IsDisabled(Region);
	}

	struct FImpactCase
	{
		const char* Name;
		float Yaw;
		FVec3 Start;
		FVec3 End;
		bool bHit;
		ERegion Region;
		float Fraction;
	};

	// A fixed shape with intentionally touching boxes exercises face ties, grazing hits and rotations.
	// Keep these analytic rays independent of changes to the actual Timber Wolf's fit.
	constexpr auto AdjoiningBoxes = [] {
		auto Rig = DefaultChassis;
		Rig.TorsoPivot = {0, 0, 380};
		const FVec3 Centers[] = {{0,0,120}, {60,0,295}, {30,-175,120}, {30,175,120},
			{0,-80,190}, {0,80,190}, {12,-163,285}, {12,163,285}};
		const FVec3 Halves[] = {{110,130,120}, {70,70,55}, {90,45,110}, {90,45,110},
			{60,45,190}, {60,45,190}, {76,55,45}, {76,55,45}};
		for (std::size_t I = 0; I < RegionCount; ++I)
		{
			Rig.Regions[I].Center = Centers[I];
			Rig.Regions[I].HalfExtents = Halves[I];
		}
		return Rig;
	}();

	// Long shots run 2000 cm from X = 1000 to X = -1000, so fraction 0.445 is X = 110.
	const FImpactCase ImpactCases[] = {
		{ "front hull", 0.f, { 1000.f, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, true, ERegion::Hull, 0.445f },
		{ "front cockpit", 0.f, { 1000.f, 0.f, 700.f }, { -1000.f, 0.f, 700.f }, true, ERegion::Cockpit, 0.435f },
		{ "front right arm", 0.f, { 1000.f, 175.f, 500.f }, { -1000.f, 175.f, 500.f }, true, ERegion::RightArm, 0.44f },
		{ "left missile pod", 0.f, {1000.f, -163.f, 675.f}, {-1000.f, -163.f, 675.f}, true, ERegion::LeftTorso, 0.456f },
		{ "right missile pod", 0.f, {1000.f, 163.f, 675.f}, {-1000.f, 163.f, 675.f}, true, ERegion::RightTorso, 0.456f },
		{ "front left leg", 0.f, { 1000.f, -80.f, 100.f }, { -1000.f, -80.f, 100.f }, true, ERegion::LeftLeg, 0.47f },
		{ "right side arm", 0.f, { 0.f, 1000.f, 500.f }, { 0.f, -1000.f, 500.f }, true, ERegion::RightArm, 0.39f },
		{ "top cockpit", 0.f, { 60.f, 0.f, 1000.f }, { 60.f, 0.f, 0.f }, true, ERegion::Cockpit, 0.27f },

		// Inclusive faces, shared edges and near misses.
		{ "graze arm outer face", 0.f, { 1000.f, 220.f, 500.f }, { -1000.f, 220.f, 500.f }, true, ERegion::RightArm, 0.44f },
		{ "miss beside arm", 0.f, { 1000.f, 220.5f, 500.f }, { -1000.f, 220.5f, 500.f }, false, ERegion::Hull, 0.f },
		{ "graze cockpit top edge", 0.f, { 230.f, 0.f, 830.f }, { 130.f, 0.f, 730.f }, true, ERegion::Cockpit, 1.f },
		{ "miss cockpit top edge", 0.f, { 231.f, 0.f, 830.f }, { 131.f, 0.f, 730.f }, false, ERegion::Hull, 0.f },
		{ "hull/cockpit edge tie", 0.f, { -110.f, 0.f, 720.f }, { 90.f, 0.f, 520.f }, true, ERegion::Hull, 0.5f },
		{ "above hull/cockpit edge", 0.f, { -110.f, 0.f, 722.f }, { 90.f, 0.f, 522.f }, true, ERegion::Cockpit, 0.5f },
		{ "start on hull/leg face tie", 0.f, { 0.f, 80.f, 380.f }, { 0.f, 80.f, 0.f }, true, ERegion::Hull, 0.f },
		{ "start just inside leg", 0.f, { 0.f, 80.f, 379.f }, { 0.f, 80.f, 0.f }, true, ERegion::RightLeg, 0.f },
		{ "miss between legs", 0.f, { 1000.f, 0.f, 100.f }, { -1000.f, 0.f, 100.f }, false, ERegion::Hull, 0.f },
		{ "miss over cockpit", 0.f, { 1000.f, 0.f, 731.f }, { -1000.f, 0.f, 731.f }, false, ERegion::Hull, 0.f },
		{ "stops short", 0.f, { 1000.f, 0.f, 500.f }, { 200.f, 0.f, 500.f }, false, ERegion::Hull, 0.f },
		{ "ends on hull face", 0.f, { 1000.f, 0.f, 500.f }, { 110.f, 0.f, 500.f }, true, ERegion::Hull, 1.f },

		// Torso yaw: positive turns right, legs never turn.
		{ "yaw 90 left arm leads", 90.f, { 1000.f, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, true, ERegion::LeftArm, 0.39f },
		{ "yaw -90 right arm leads", -90.f, { 1000.f, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, true, ERegion::RightArm, 0.39f },
		{ "yaw 180 cockpit faces back", 180.f, { 1000.f, 0.f, 700.f }, { -1000.f, 0.f, 700.f }, true, ERegion::Cockpit, 0.495f },
		{ "yaw 45 hull edge leads", 45.f, { 1000.f, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, true, ERegion::Hull, 0.4222183f },
		{ "yaw 90 leg unchanged", 90.f, { 1000.f, 80.f, 100.f }, { -1000.f, 80.f, 100.f }, true, ERegion::RightLeg, 0.47f },
		{ "yaw 90 arm rest spot empty", 90.f, { 30.f, 175.f, 1000.f }, { 30.f, 175.f, 0.f }, false, ERegion::Hull, 0.f },

		// Zero-length segments are point tests; non-finite input misses.
		{ "zero length in hull", 0.f, { 0.f, 0.f, 500.f }, { 0.f, 0.f, 500.f }, true, ERegion::Hull, 0.f },
		{ "zero length in leg gap", 0.f, { 0.f, 0.f, 100.f }, { 0.f, 0.f, 100.f }, false, ERegion::Hull, 0.f },
		{ "zero length yawed arm", 90.f, { -175.f, 30.f, 500.f }, { -175.f, 30.f, 500.f }, true, ERegion::RightArm, 0.f },
		{ "NaN start", 0.f, { NaN, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, false, ERegion::Hull, 0.f },
		{ "NaN yaw", NaN, { 1000.f, 0.f, 500.f }, { -1000.f, 0.f, 500.f }, false, ERegion::Hull, 0.f },
	};

	void TestImpacts()
	{
		for (const FImpactCase& Case : ImpactCases)
		{
			FSegmentHit Hit;
			const bool bHit = IntersectSegment(AdjoiningBoxes, Case.Start, Case.End, Case.Yaw, Hit);
			CHECK(Case.Name, bHit == Case.bHit);
			if (bHit && Case.bHit)
			{
				const FVec3 Expected = {
					Case.Start.X + (Case.End.X - Case.Start.X) * Case.Fraction,
					Case.Start.Y + (Case.End.Y - Case.Start.Y) * Case.Fraction,
					Case.Start.Z + (Case.End.Z - Case.Start.Z) * Case.Fraction,
				};
				CHECK(Case.Name, Hit.Region == Case.Region);
				CHECK(Case.Name, Near(Hit.Fraction, Case.Fraction, 1e-5f));
				CHECK(Case.Name, Near(Hit.Location, Expected));
			}
		}
	}

	void TestDefinitionTable()
	{
		const char* const Names[RegionCount] = { "Hull", "Cockpit", "LeftArm", "RightArm", "LeftLeg", "RightLeg", "LeftTorso", "RightTorso" };
		for (std::size_t Index = 0; Index < RegionCount; ++Index)
		{
			const FRegionDefinition& Definition = DefaultChassis.Regions[Index];
			const float Bottom = Definition.Center.Z - Definition.HalfExtents.Z;
			const float Top = Definition.Center.Z + Definition.HalfExtents.Z;
			const bool bLeg = Definition.Region == ERegion::LeftLeg || Definition.Region == ERegion::RightLeg;
			CHECK(Names[Index], Definition.Region == AllRegions[Index]);
			CHECK(Names[Index], std::strcmp(GetRegionName(Definition.Region), Names[Index]) == 0);
			CHECK(Names[Index], Definition.Frame == (bLeg ? EFrame::Root : EFrame::Torso));
			// The legs reach the native hip. Torso guide centres are relative to the Spine2 joint.
			CHECK(Names[Index], bLeg ? (Bottom == 0.f && Near(Top, 834.69f, .01f)) : Bottom + DefaultChassis.TorsoPivot.Z > 0.f);
		}
	}

	void TestStockProtection()
	{
		struct FStockLocation { ERegion Region; float Front, Rear, Structure; };
		const FStockLocation Stock[] = {
			{ERegion::Hull, 72, 18, 46}, {ERegion::Cockpit, 18, 0, 15},
			{ERegion::LeftArm, 48, 0, 24}, {ERegion::RightArm, 48, 0, 24},
			{ERegion::LeftLeg, 64, 0, 32}, {ERegion::RightLeg, 64, 0, 32},
			{ERegion::LeftTorso, 50, 14, 32}, {ERegion::RightTorso, 50, 14, 32},
		};
		FChassisDamageModel Model;
		float Armor = 0.f, Structure = 0.f;
		for (const auto& Location : Stock)
		{
			const char* Name = GetRegionName(Location.Region);
			const auto& Part = Model.GetHealth(Location.Region);
			CHECK(Name, Part.FrontArmor == Location.Front && Part.RearArmor == Location.Rear);
			CHECK(Name, Part.Armor == Part.FrontArmor + Part.RearArmor && Part.Structure == Location.Structure);
			Armor += Part.Armor;
			Structure += Part.Structure;
		}
		CHECK("Timber Wolf armor and structure", Armor == 460.f && Structure == 237.f);
	}

	void TestStandingBounds()
	{
		struct FBoundsCase
		{
			float Yaw;
			FVec3 Min;
			FVec3 Max;
		};
		const FBoundsCase Cases[] = {
			{ 0.f, { -295.f, -579.f, 0.f }, { 458.f, 579.f, 1437.87f } },
			{ 90.f, { -609.71f, -403.51f, 0.f }, { 548.29f, 488.71f, 1437.87f } },
			{ -90.f, { -609.71f, -488.71f, 0.f }, { 548.29f, 403.51f, 1437.87f } },
		};
		for (const FBoundsCase& Case : Cases)
		{
			const FBounds Bounds = GetChassisBounds(DefaultChassis, Case.Yaw);
			CHECK("bounds", Near(Bounds.Min, Case.Min) && Near(Bounds.Max, Case.Max));
		}
		// Front-on rays exercising all eight shipped region guides at their native heights.
		constexpr FVec3 Points[] = {{30,0,1050}, {356,0,1218}, {0,-495,910}, {0,495,910},
			{-60,-289,417}, {-60,289,417}, {0,-276,1218}, {0,276,1218}};
		for (const auto Region : AllRegions)
		{
			const auto Point = Points[ToIndex(Region)];
			FSegmentHit Hit;
			CHECK(GetRegionName(Region), IntersectSegment(DefaultChassis, {1000, Point.Y, Point.Z}, Point, 0.f, Hit)
				&& Hit.Region == Region);
		}
	}

	void TestArmorThenStructureThenDisabled()
	{
		FChassisDamageModel Model;
		FDamageResult Result = Model.ApplyDamage(ERegion::Hull, 50.f);
		CHECK("armor first", Result.ArmorDamage == 50.f && Result.StructureDamage == 0.f && !Result.bDisabledByThisHit);
		CHECK("armor first", Model.GetHealth(ERegion::Hull).Armor == 40.f && Model.GetHealth(ERegion::Hull).Structure == 46.f);

		Result = Model.ApplyDamage(ERegion::Hull, 60.f);
		CHECK("into structure", Result.ArmorDamage == 40.f && Result.StructureDamage == 20.f && Result.DiscardedDamage == 0.f);
		CHECK("into structure", Model.GetHealth(ERegion::Hull).Armor == 0.f && Model.GetHealth(ERegion::Hull).Structure == 26.f);
		CHECK("into structure", !Model.IsDisabled(ERegion::Hull));

		Result = Model.ApplyDamage(ERegion::Hull, 26.f);
		CHECK("disabled at zero", Result.StructureDamage == 26.f && Result.DiscardedDamage == 0.f && Result.bDisabledByThisHit);
		CHECK("disabled at zero", Model.IsDisabled(ERegion::Hull) && Model.GetHealth(ERegion::Hull).Structure == 0.f);
	}

	void TestOverflowIsDiscardedAndIsolated()
	{
		FChassisDamageModel Model;
		const FDamageResult Result = Model.ApplyDamage(ERegion::Cockpit, 1000.f);
		CHECK("overflow", Result.ArmorDamage == 18.f && Result.StructureDamage == 15.f && Result.DiscardedDamage == 967.f);
		CHECK("overflow", Result.bDisabledByThisHit && Model.IsDisabled(ERegion::Cockpit));
		for (const ERegion Region : AllRegions)
		{
			CHECK(GetRegionName(Region), Region == ERegion::Cockpit || IsFull(Model, Region));
		}

		const FDamageResult Again = Model.ApplyDamage(ERegion::Cockpit, 25.f);
		CHECK("disabled ignores", Again.ArmorDamage == 0.f && Again.StructureDamage == 0.f && Again.DiscardedDamage == 25.f);
		CHECK("disabled ignores", !Again.bDisabledByThisHit && Model.GetHealth(ERegion::Cockpit).Structure == 0.f);

		for (const float Amount : { 0.f, -5.f, NaN, std::numeric_limits<float>::infinity() })
		{
			const FDamageResult Ignored = Model.ApplyDamage(ERegion::LeftArm, Amount);
			CHECK("invalid amount", Ignored.ArmorDamage == 0.f && Ignored.StructureDamage == 0.f && Ignored.DiscardedDamage == 0.f);
			CHECK("invalid amount", IsFull(Model, ERegion::LeftArm));
		}
	}

	void TestImpactFacings()
	{
		struct FFacingCase
		{
			const char* Name;
			float Yaw;
			FVec3 Start, End;
			ERegion Region;
			EArmorFacing Facing;
		};
		const FFacingCase Cases[] = {
			{ "front at rest", 0, {1000, 0, 500}, {0, 0, 500}, ERegion::Hull, EArmorFacing::Front },
			{ "rear at rest", 0, {-1000, 0, 500}, {0, 0, 500}, ERegion::Hull, EArmorFacing::Rear },
			{ "front after right twist", 90, {0, 1000, 500}, {0, 0, 500}, ERegion::Hull, EArmorFacing::Front },
			{ "rear after left twist", -90, {0, 1000, 500}, {0, 0, 500}, ERegion::Hull, EArmorFacing::Rear },
			{ "broadside tie", 0, {12, 1000, 675}, {12, 163, 675}, ERegion::RightTorso, EArmorFacing::Front },
			{ "rotated broadside tie", 90, {-1000, 12, 675}, {-163, 12, 675}, ERegion::RightTorso, EArmorFacing::Front },
			{ "front graze", 0, {13, -1000, 675}, {12, -163, 675}, ERegion::LeftTorso, EArmorFacing::Front },
			{ "rear graze", 0, {11, -1000, 675}, {12, -163, 675}, ERegion::LeftTorso, EArmorFacing::Rear },
			{ "vertical tie", 0, {-90, 0, 1000}, {-90, 0, 500}, ERegion::Hull, EArmorFacing::Front },
			{ "stationary tie", 0, {0, 0, 500}, {0, 0, 500}, ERegion::Hull, EArmorFacing::Front },
		};
		for (const auto& Case : Cases)
		{
			FSegmentHit Hit;
			const bool bHit = IntersectSegment(AdjoiningBoxes, Case.Start, Case.End, Case.Yaw, Hit);
			CHECK(Case.Name, bHit && Hit.Region == Case.Region);
			if (!bHit) continue;
			const FVec3 Travel = {Case.End.X - Case.Start.X, Case.End.Y - Case.Start.Y, Case.End.Z - Case.Start.Z};
			const EArmorFacing Facing = GetImpactFacing(Travel, Case.Yaw);
			CHECK(Case.Name, Facing == Case.Facing);
			FChassisDamageModel Model;
			Model.ApplyDamage(Hit.Region, 4.f, Facing);
			const bool bRear = Case.Facing == EArmorFacing::Rear;
			CHECK(Case.Name, Model.GetArmorFraction(Hit.Region, bRear) < 1.f && Model.GetArmorFraction(Hit.Region, !bRear) == 1.f);
			constexpr float Loss = 4.f;
			CHECK(Case.Name, Near(Model.GetHealth(Hit.Region).Armor, GetRegionDefinition(DefaultChassis, Hit.Region).MaxArmor - Loss, 1.e-5f));
		}
	}

	void TestTorsoPlates()
	{
		for (const ERegion Region : {ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso})
		{
			FChassisDamageModel Model;
			const auto& Health = Model.GetHealth(Region);
			const char* Name = GetRegionName(Region);
			const float Front = Region == ERegion::Hull ? 72.f : 50.f;
			const float Rear = Region == ERegion::Hull ? 18.f : 14.f;
			const float Structure = Health.Structure;
			CHECK(Name, Health.FrontArmor == Front && Health.RearArmor == Rear && Health.Armor == Front + Rear);
			Model.ApplyDamage(Region, Front * .5f, EArmorFacing::Front);
			CHECK(Name, Model.GetArmorFraction(Region, false) == .5f && Model.GetArmorFraction(Region, true) == 1.f);
			auto Result = Model.ApplyDamage(Region, Rear + 3.f, EArmorFacing::Rear);
			CHECK(Name, Result.ArmorDamage == Rear && Result.StructureDamage == 3.f && Result.DiscardedDamage == 0.f);
			CHECK(Name, Health.Armor == Front * .5f && Health.Structure == Structure - 3.f);
			CHECK(Name, Model.GetArmorFraction(Region, false) == .5f && Model.GetArmorFraction(Region, true) == 0.f);
			Result = Model.ApplyDamage(Region, Health.Structure + 10.f, EArmorFacing::Rear);
			const float Transferred = Region == ERegion::Hull ? 0.f : 4.f;
			CHECK(Name, Result.ArmorDamage == Transferred && Result.StructureDamage == Structure - 3.f && Result.DiscardedDamage == 10.f - Transferred);
			CHECK(Name, Result.bDisabledByThisHit && Model.IsDisabled(Region) && Health.Armor == Front * .5f);
			Result = Model.ApplyDamage(Region, 5.f);
			CHECK(Name, Result.DiscardedDamage == 5.f && !Result.bDisabledByThisHit && Health.FrontArmor == Front * .5f);
			Model.Reset();
			CHECK(Name, Health.FrontArmor == Front && Health.RearArmor == Rear && IsFull(Model, Region));
			CHECK(Name, Model.GetArmorFraction(Region, false) == 1.f && Model.GetArmorFraction(Region, true) == 1.f);
			Result = Model.ApplyDamage(Region, Front + 2.f, EArmorFacing::Front);
			CHECK(Name, Result.StructureDamage == 2.f && Health.RearArmor == Rear && Health.Armor == Rear);
			CHECK(Name, Model.ApplyInternalDamage(Region, 1.f) == 1.f && Health.Armor == Rear && Health.Structure == Structure - 3.f);
		}
	}

	void TestArmorAndStructureReadouts()
	{
		auto Chassis = DefaultChassis;
		Chassis.Regions[ToIndex(ERegion::Hull)].MaxStructure = 20.f;
		FChassisDamageModel Model(Chassis);
		Model.ApplyDamage(ERegion::Hull, 16.f, EArmorFacing::Rear);
		CHECK("rear wear leaves the section fill full", Model.GetStructureFraction(ERegion::Hull) == 1.f &&
			Near(Model.GetArmorFraction(ERegion::Hull, true), 2.f / 18.f, .00001f));
		Model.ApplyDamage(ERegion::Hull, 2.f, EArmorFacing::Rear);
		CHECK("exact depletion empties only the rear outline", Model.GetArmorFraction(ERegion::Hull, true) == 0.f &&
			Model.GetArmorFraction(ERegion::Hull, false) == 1.f && Model.GetStructureFraction(ERegion::Hull) == 1.f);

		Model.Reset();
		Model.ApplyDamage(ERegion::Hull, 16.f, EArmorFacing::Rear);
		const auto Hit = Model.ApplyDamage(ERegion::Hull, 6.f, EArmorFacing::Rear);
		CHECK("the fill reflects penetration relative to this chassis's structure", Hit.ArmorDamage == 2.f &&
			Hit.StructureDamage == 4.f && Model.GetStructureFraction(ERegion::Hull) == .8f);
		CHECK("the opposite outline still shows full armor", Model.GetArmorFraction(ERegion::Hull, false) == 1.f);
	}

	void TestSharedAndUndirectedArmor()
	{
		FChassisDamageModel Model;
		for (const ERegion Region : {ERegion::Cockpit, ERegion::LeftArm, ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg})
		{
			const char* Name = GetRegionName(Region);
			const float Max = GetRegionDefinition(DefaultChassis, Region).MaxArmor;
			Model.ApplyDamage(Region, Max * .25f, EArmorFacing::Rear);
			Model.ApplyDamage(Region, Max * .25f, EArmorFacing::Front);
			CHECK(Name, Model.GetArmorFraction(Region, false) == .5f && Model.GetArmorFraction(Region, true) == .5f);
			CHECK(Name, Model.GetHealth(Region).Armor == Max * .5f && Model.GetHealth(Region).RearArmor == 0.f);
		}
		Model.ApplyDamage(ERegion::Hull, 8.f, EArmorFacing::Rear);
		const auto Legacy = Model.ApplyDamage(ERegion::Hull, 75.f);
		const auto& Hull = Model.GetHealth(ERegion::Hull);
		CHECK("undirected hit spends both plates", Legacy.ArmorDamage == 75.f && Legacy.StructureDamage == 0.f);
		CHECK("mixed hits retain aggregate", Hull.FrontArmor == 0.f && Hull.RearArmor == 7.f && Hull.Armor == 7.f);

		auto Chassis = DefaultChassis;
		Chassis.Regions[ToIndex(ERegion::Hull)].RearArmor = 0.f;
		FChassisDamageModel BareRear(Chassis);
		const auto Hit = BareRear.ApplyDamage(ERegion::Hull, 8.f, EArmorFacing::Rear);
		CHECK("unarmored rear face", Hit.StructureDamage == 8.f && BareRear.GetArmorFraction(ERegion::Hull, false) == 1.f);
		CHECK("zero-capacity fraction", BareRear.GetArmorFraction(ERegion::Hull, true) == 0.f);
	}

	void TestChassisDestruction()
	{
		FChassisDamageModel Model;
		for (const ERegion Vital : {ERegion::Hull, ERegion::Cockpit})
		{
			const auto& Part = Model.GetHealth(Vital);
			Model.ApplyInternalDamage(Vital, Part.Structure - .25f);
			CHECK("internal damage bypasses both plates", IsFull(Model, ERegion::LeftTorso) && Part.Armor == GetRegionDefinition(DefaultChassis, Vital).MaxArmor);
			CHECK("positive vital structure survives", !Model.IsMechDestroyed());
			Model.ApplyInternalDamage(Vital, .25f);
			CHECK("vital component destroyed", Model.IsMechDestroyed());
			Model.Reset();
		}
		Model.ApplyDamage(ERegion::LeftLeg, 96.f, EArmorFacing::Front);
		CHECK("one leg survives", !Model.IsMechDestroyed());
		Model.ApplyInternalDamage(ERegion::RightLeg, 32.f);
		CHECK("both legs destroy mech", Model.IsMechDestroyed());
		Model.Reset();
		Model.ApplyInternalDamage(ERegion::LeftTorso, 31.f);
		const auto Hit = Model.ApplyDamage(ERegion::LeftTorso, 15.f, EArmorFacing::Rear);
		CHECK("lost torso detaches its arm", Model.IsDisabled(ERegion::LeftArm) && Model.GetHealth(ERegion::LeftArm).Armor == 0.f);
		CHECK("arm loss excluded from hit credit", Hit.ArmorDamage == 14.f && Hit.StructureDamage == 1.f && Hit.DiscardedDamage == 0.f);
		CHECK("changed regions include severed arm", Hit.ChangedRegions == (RegionBit(ERegion::LeftTorso) | RegionBit(ERegion::LeftArm)));
		CHECK("one XLR side survives", !Model.IsMechDestroyed() && IsFull(Model, ERegion::RightArm) && IsFull(Model, ERegion::LeftLeg));
		uint8_t Changed = 0;
		const float Loss = Model.ApplyInternalDamage(ERegion::RightTorso, 32.f, &Changed);
		CHECK("internal destruction also detaches arm", Loss == 32.f && Changed == (RegionBit(ERegion::RightTorso) | RegionBit(ERegion::RightArm)));
		CHECK("both XLR sides are fatal", Model.IsMechDestroyed() && IsFull(Model, ERegion::Hull));
		Model.Reset();
		CHECK("reset clears destruction and restores attachment", !Model.IsMechDestroyed() && IsFull(Model, ERegion::LeftArm) && IsFull(Model, ERegion::RightArm));
	}

	void TestDestroyedSectionTransfer()
	{
		struct FLimb { ERegion Region, Side; };
		const FLimb Limbs[] = {
			{ERegion::LeftArm, ERegion::LeftTorso}, {ERegion::LeftLeg, ERegion::LeftTorso},
			{ERegion::RightArm, ERegion::RightTorso}, {ERegion::RightLeg, ERegion::RightTorso},
		};
		for (const auto& Limb : Limbs)
		{
			FChassisDamageModel Model;
			const char* Name = GetRegionName(Limb.Region);
			const auto& Initial = Model.GetHealth(Limb.Region);
			const auto Direct = Model.ApplyDamage(Limb.Region, Initial.Armor + Initial.Structure + 10.f, EArmorFacing::Rear);
			CHECK(Name, Direct.bDisabledByThisHit && Direct.DiscardedDamage == 6.f && Direct.ChangedRegions == (RegionBit(Limb.Region) | RegionBit(Limb.Side)));
			CHECK(Name, Model.GetHealth(Limb.Side).RearArmor == 10.f && Model.GetHealth(Limb.Side).FrontArmor == 50.f);
			for (const EArmorFacing Facing : {EArmorFacing::Rear, EArmorFacing::Front})
			{
				const auto Hit = Model.ApplyDamage(Limb.Region, 10.f, Facing);
				CHECK(Name, Hit.Region == Limb.Region && !Hit.bDisabledByThisHit && Hit.ChangedRegions == RegionBit(Limb.Side));
				constexpr float Loss = 4.f;
				CHECK(Name, Near(Hit.ArmorDamage, Loss, 1.e-5f) && Hit.StructureDamage == 0.f && Hit.DiscardedDamage == 6.f);
				CHECK(Name, Model.GetHealth(Limb.Side).RearArmor == 6.f);
				CHECK(Name, Near(Model.GetHealth(Limb.Side).FrontArmor, Facing == EArmorFacing::Rear ? 50.f : 46.f, 1.e-5f));
			}
			const auto Undirected = Model.ApplyDamage(Limb.Region, 10.f);
			CHECK(Name, Undirected.DiscardedDamage == 10.f && Undirected.ChangedRegions == 0);
		}
		FChassisDamageModel Model;
		Model.ApplyInternalDamage(ERegion::LeftLeg, 32.f);
		const auto ThroughLeg = Model.ApplyDamage(ERegion::LeftLeg, 125.f, EArmorFacing::Rear);
		CHECK("transferred hit destroys recipient", Near(ThroughLeg.ArmorDamage, 15.6f, 1.e-5f) && ThroughLeg.StructureDamage == 32.f);
		CHECK("transfer loss and overkill", Near(ThroughLeg.DiscardedDamage, 77.4f, 1.e-5f));
		CHECK("recipient arm loss mask", ThroughLeg.bDisabledByThisHit && ThroughLeg.ChangedRegions == (RegionBit(ERegion::LeftTorso) | RegionBit(ERegion::LeftArm) | RegionBit(ERegion::Hull)));
		CHECK("same hit continues through the newly destroyed second section", Near(Model.GetHealth(ERegion::Hull).RearArmor, 16.4f, 1.e-5f) && Model.GetHealth(ERegion::LeftTorso).FrontArmor == 50.f);
		const auto ThroughArmAndTorso = Model.ApplyDamage(ERegion::LeftArm, 25.f, EArmorFacing::Rear);
		CHECK("two links deliver sixteen percent", ThroughArmAndTorso.ArmorDamage == 4.f && ThroughArmAndTorso.DiscardedDamage == 21.f);
		CHECK("only CT changed", ThroughArmAndTorso.ChangedRegions == RegionBit(ERegion::Hull) && Near(Model.GetHealth(ERegion::Hull).RearArmor, 12.4f, 1.e-5f));
		const auto ThroughTorso = Model.ApplyDamage(ERegion::LeftTorso, 50.f, EArmorFacing::Rear);
		CHECK("recipient rear armor opens into structure", Near(ThroughTorso.ArmorDamage, 12.4f, 1.e-5f) && Near(ThroughTorso.StructureDamage, 7.6f, 1.e-5f) && ThroughTorso.DiscardedDamage == 30.f);
		CHECK("CT front survives rear transfer", Model.GetHealth(ERegion::Hull).FrontArmor == 72.f);
	}

	void TestSideTorsoDamage()
	{
		for (const auto Side : {ERegion::LeftTorso, ERegion::RightTorso})
		{
			FChassisDamageModel Model;
			auto Hit = Model.ApplyDamage(Side, 10.f, EArmorFacing::Front);
			CHECK("full hit reaches front armor", Hit.ArmorDamage == 10.f && Hit.StructureDamage == 0.f);
			Hit = Model.ApplyDamage(Side, 60.f, EArmorFacing::Front);
			CHECK("front overflow reaches structure", Hit.ArmorDamage == 40.f && Hit.StructureDamage == 20.f);
			CHECK("rear plate survives front penetration", Model.GetHealth(Side).RearArmor == 14.f);
			Model.Reset();
			Hit = Model.ApplyDamage(Side, 24.f, EArmorFacing::Rear);
			CHECK("rear overflow reaches structure", Hit.ArmorDamage == 14.f && Hit.StructureDamage == 10.f);
			CHECK("front plate survives rear penetration", Model.GetHealth(Side).FrontArmor == 50.f);
		}
	}

	void TestTimberWolfDrive()
	{
		using namespace TimberWolf;
		CHECK("XL 375 with classic Elite Speed Tweak once", FactoryForwardKph == 81. &&
			std::abs(ForwardSpeed * .036 - 87.075) < 1.e-7 && std::abs(ReverseSpeed * .036 - 57.99195) < 1.e-7);
		CHECK("doubled Basic acceleration and braking", std::abs(AccelerationKmhPerSec.At(0.666) - 33.649) < 1.e-6 &&
			std::abs(BrakingKmhPerSec.At(0.666) - 36.4166666667) < 1.e-6);
		const auto Rest = AdvanceDrive(0., 0., 1.);
		const auto Mid = AdvanceDrive(ForwardSpeed * 0.666, 0.666, 1.);
		const auto Full = AdvanceDrive(ForwardSpeed, 1., 1.);
		CHECK("standing, cruising, and top-speed leg turn with doubled Anchor Turn", std::abs(Rest.MaxTurn - 103.132403) < 0.001 &&
			std::abs(Mid.MaxTurn - 72.192682) < 0.001 && std::abs(Full.MaxTurn - 55.003948) < 0.001);
		CHECK("steady forward motion", std::abs(Full.Travel - ForwardSpeed) < 1.e-6);
		const double Presets[][2] = {{0.,0.}, {.1,15.}, {.3,29.9}, {.5,44.3}, {.7,58.6}, {.9,73.5}, {1.,81.},
			{-.1,-15.3}, {-.3,-24.1}, {-.5,-32.6}, {-.7,-41.1}, {-.9,-49.9}, {-1.,-53.946}};
		for (const auto& Preset : Presets)
		{
			const double Fraction = SpeedFractionForThrottle(Preset[0]);
			const double MaxKph = (Preset[0] < 0. ? ReverseSpeed : ForwardSpeed) / KmhToCmPerSec;
			CHECK("Speed Tweak scales the measured factory detents once in both directions", std::abs(MaxKph * Fraction - Preset[1] * 1.075) <= .48);
			CHECK("speed pointer meets its preset marker at cruise", std::abs(ThrottleForSpeedFraction(Fraction) - Preset[0]) < 1.e-8);
		}
		CHECK("zero and low throttle join continuously",
			SpeedFractionForThrottle(0.) == 0. && SpeedFractionForThrottle(.00001) < .00003 &&
			std::abs(ThrottleForSpeedFraction(SpeedFractionForThrottle(.05)) - .05) < 1.e-8);
		for (const auto& Calibration : {PrimeDrive, VictorDrive})
		{
			for (const double LaunchSpeed : {Calibration.Forward, -Calibration.Reverse, 0.})
			{
				for (const double Demand : {-1., 0., 1.})
				{
					const auto Air = AdvanceDrive(LaunchSpeed, Demand, .5, Calibration, false);
					const double LegTurn = (LaunchSpeed == 0. ? Rest.MaxTurn : Full.MaxTurn) * .5;
					CHECK("flight preserves signed speed and still allows the legs to turn",
						Air.Speed == LaunchSpeed && Air.Travel == LaunchSpeed * .5 && std::abs(Air.MaxTurn - LegTurn) < 1.e-6);
				}
			}
		}
		const auto Powered = AdvanceJetTravel(0., 0., 90., 1., ForwardSpeed, 1.);
		CHECK("forward jet throttle carries a stationary mech in leg direction",
			std::abs(Powered.X) < 1.e-8 && std::abs(Powered.Y - 205.) < 1.e-8 && std::abs(Powered.Speed - 410.) < 1.e-8);
		const auto Stationary = AdvanceJetTravel(0., 0., 90., 0., ForwardSpeed, 1.);
		CHECK("a neutral jump stays vertical", Stationary.X == 0. && Stationary.Y == 0.);
		const auto Coast = AdvanceJetTravel(600., 0., 90., 0., ForwardSpeed, .5);
		CHECK("turning without powered forward thrust preserves airborne momentum",
			Coast.X == 300. && Coast.Y == 0. && Coast.Yaw == 0. && Coast.Speed == 600.);
		const auto Across = AdvanceJetTravel(600., 0., 90., 1., ForwardSpeed, .5);
		CHECK("vectoring blends running momentum into the new firing lane",
			Across.X > 200. && Across.X < 300. && Across.Y > 0. && Across.Yaw > 0. && Across.Yaw < 90.);
		const auto AtLimit = AdvanceJetTravel(0., 0., 0., 1., 205., 2.);
		CHECK("thrust stops accelerating at chassis speed and coasts for the rest of the frame",
			AtLimit.Speed == 205. && std::abs(AtLimit.X - 358.75) < 1.e-8);
		for (double Launch : {600., -300.})
		{
			const auto Frame = AdvanceJetTravel(Launch, 15., 117., .8, ForwardSpeed, 1.5);
			double V = Launch, Yaw = 15., X = 0., Y = 0.;
			for (int I = 0; I < 90; ++I)
			{
				const auto Tick = AdvanceJetTravel(V, Yaw, 117., .8, ForwardSpeed, 1. / 60.);
				V = Tick.Speed; Yaw = Tick.Yaw; X += Tick.X; Y += Tick.Y;
			}
			CHECK("forward thrust integrates the same displacement across frame rates",
				std::abs(X - Frame.X) < 1.e-7 && std::abs(Y - Frame.Y) < 1.e-7 && std::abs(V - Frame.Speed) < 1.e-7);
		}
		const auto FullReverse = AdvanceDrive(-ReverseSpeed, -1., 1.);
		CHECK("full reverse and full forward share the classic turn limit",
			std::abs(FullReverse.MaxTurn - Full.MaxTurn) < .001 && std::abs(FullReverse.Travel + ReverseSpeed) < 1.e-6);
		CHECK("reverse steering samples the same relative speed as forward",
			std::abs(AdvanceDrive(-ReverseSpeed * .5, -.5, 1.).MaxTurn - AdvanceDrive(ForwardSpeed * .5, .5, 1.).MaxTurn) < .001);
		CHECK("opposing throttle crosses zero", AdvanceDrive(ForwardSpeed, -1., 10.).Speed == -ReverseSpeed);

		auto Maneuver = [](int Fps)
		{
			FDriveStep Total{};
			for (int Frame = 0; Frame < 5 * Fps; ++Frame)
			{
				const double Command = Frame < Fps ? 1. : (Frame < 2 * Fps ? 0. : -1.);
				const auto Step = AdvanceDrive(Total.Speed, Command, 1. / Fps);
				Total.Speed = Step.Speed;
				Total.Travel += Step.Travel;
				Total.MaxTurn += Step.MaxTurn;
			}
			return Total;
		};
		const auto At30 = Maneuver(30);
		const auto At144 = Maneuver(144);
		CHECK("reverse terminal speed", At30.Speed == -ReverseSpeed && At144.Speed == -ReverseSpeed);
		CHECK("frame-rate independent signed travel and steering", std::abs(At30.Travel - At144.Travel) < 3. &&
			std::abs(At30.MaxTurn - At144.MaxTurn) < 0.15);

		int AccelTicks = 0;
		int BrakeTicks = 0;
		double Speed = 0.;
		double StopDistance = 0.;
		while (Speed < ForwardSpeed && AccelTicks < 2400)
		{
			Speed = AdvanceDrive(Speed, 1., 1. / 120.).Speed;
			++AccelTicks;
		}
		while (Speed > 0. && BrakeTicks < 2400)
		{
			const auto Step = AdvanceDrive(Speed, 0., 1. / 120.);
			StopDistance += Step.Travel;
			Speed = Step.Speed;
			++BrakeTicks;
		}
		CHECK("rest to top speed and back", AccelTicks < 2400 && BrakeTicks < 2400 && StopDistance > 0.);
		std::printf("Classic Timber Wolf: 0-87.075 km/h %.3f s, full-speed stop %.3f s / %.2f m\n",
			AccelTicks / 120., BrakeTicks / 120., StopDistance / 100.);

		for (int Fps : {30, 60, 144})
		{
			const double Dt = 1. / Fps;
			double Reverse = 0., Time = 0., StopCm = 0.;
			while (Reverse > -ReverseSpeed && Time < 3.)
			{
				Reverse = AdvanceDrive(Reverse, -1., Dt).Speed;
				Time += Dt;
			}
			CHECK("classic reverse reaches 58 km/h in about 1.86 s",
				Reverse == -ReverseSpeed && std::abs(Time - 1.86) < Dt + .015);
			Time = 0.;
			while (Reverse < 0. && Time < 3.)
			{
				const auto Step = AdvanceDrive(Reverse, 0., Dt);
				StopCm -= Step.Travel;
				Reverse = Step.Speed;
				Time += Dt;
			}
			CHECK("full reverse braking takes about 1.45 s and 15.1 metres",
				Reverse == 0. && std::abs(Time - 1.45) < Dt + .015 && std::abs(StopCm - 1506.) < 6.);
			// One hitch may include reverse braking through zero and the start of the forward curve.
			const auto Hitch = AdvanceDrive(-ReverseSpeed, 1., 1.6);
			double SplitSpeed = -ReverseSpeed, SplitTravel = 0.;
			for (int I = 0; I < 4 * Fps; ++I)
			{
				const auto Step = AdvanceDrive(SplitSpeed, 1., .4 * Dt);
				SplitSpeed = Step.Speed;
				SplitTravel += Step.Travel;
			}
			CHECK("direction reversal accounts for braking and forward travel across frames",
				Hitch.Speed > 0. && std::abs(SplitSpeed - Hitch.Speed) < 18. && std::abs(SplitTravel - Hitch.Travel) < 6.);
		}
	}

	void TestTimberWolfAim()
	{
		using namespace TimberWolf;
		CHECK("classic torso angle and rate", Near(YawAxis.TorsoRate, 103.95f, .001f) && YawAxis.TorsoLimit == 99.75f);
		CHECK("classic torso pitch", Near(PitchAxis.TorsoRate, 76.7865f, .001f) && PitchAxis.TorsoLimit == 31.5f);
		CHECK("doubled Arm Reflex and installed lower-arm yaw travel", YawAxis.ArmRate == 200.8125f && YawAxis.ArmLimit == 25.f);
		CHECK("doubled Arm Reflex and installed lower-arm pitch travel", PitchAxis.ArmRate == 200.8125f && PitchAxis.ArmLimit == 30.f);

		struct FAimTestState
		{
			const FAimAxis& Axis;
			float Torso = 0.f, Arm = 0.f, Goal = 0.f;

			void Frame(float Displacement, float Seconds, bool Locked)
			{
				if (Displacement != 0.f)
					Goal = Axis.MouseGoal(Torso, Arm, Displacement, Seconds, Locked, 1.f);
				Axis.Advance(Torso, Arm, Goal, Seconds, Locked, 1.f);
			}
		};

		for (const int Fps : {30, 60, 144})
		{
			const float Dt = 1.f / Fps;
			FAimTestState Yaw{YawAxis}, Pitch{PitchAxis};
			for (int Frame = 0; Frame < Fps / 6; ++Frame)
			{
				Yaw.Frame(100.f, Dt, false);
				Pitch.Frame(-100.f, Dt, false);
			}
			CHECK("simultaneous slew uses the full budget on each axis", Near(Yaw.Torso, YawAxis.TorsoRate / 6.f, .001f) &&
				Near(Pitch.Torso, -PitchAxis.TorsoRate / 6.f, .001f) && Near(Yaw.Arm, YawAxis.ArmRate / 6.f, .001f) &&
				Near(Pitch.Arm, -PitchAxis.ArmRate / 6.f, .001f));

			const float Reached = Yaw.Arm;
			for (int Frame = 0; Frame < Fps; ++Frame) Yaw.Frame(0.f, Dt, false);
			CHECK("stationary free arms lead the torso until it catches up", Yaw.Torso == Reached && Yaw.Arm == Reached);
			Yaw.Frame(-100.f, Dt, true);
			const float Locked = Reached - YawAxis.TorsoRate * Dt;
			Yaw.Frame(0.f, Dt, true);
			CHECK("a locked flick stops with the mouse", Near(Yaw.Torso, Locked, .001f) && Yaw.Arm == Yaw.Torso);
			Yaw.Frame(.2f, Dt, true);
			CHECK("small reversed input takes effect immediately", Near(Yaw.Torso, Locked + .2f, .001f));

			FAimTestState AtJoint{YawAxis, 0.f, 25.f, 25.f};
			AtJoint.Frame(100.f, Dt, false);
			const float MovingStop = AtJoint.Arm;
			CHECK("a free swipe cannot bank travel past its moving joint", Near(MovingStop, YawAxis.ArmLimit + YawAxis.TorsoRate * Dt, .001f) &&
				AtJoint.Goal == MovingStop);
			AtJoint.Frame(0.f, Dt, false);
			CHECK("released arms hold at the point actually reached", AtJoint.Arm == MovingStop && AtJoint.Torso > YawAxis.TorsoRate * Dt);

			FAimTestState Slow{YawAxis};
			for (int Frame = 0; Frame < Fps; ++Frame) Slow.Frame(18.f / Fps, Dt, true);
			CHECK("the same slow mouse displacement yields the same angle at every frame rate", Near(Slow.Torso, 18.f, .001f));

			for (int Frame = 0; Frame < 2 * Fps; ++Frame)
			{
				Yaw.Frame(100.f, Dt, false);
				Pitch.Frame(-100.f, Dt, false);
				CHECK("free sights stay inside their moving stops", std::abs(Yaw.Arm - Yaw.Torso) <= 25.0001f &&
					std::abs(Pitch.Arm - Pitch.Torso) <= 30.0001f);
			}
			CHECK("full free travel at both stops", Yaw.Torso == 99.75f && Yaw.Arm == 124.75f &&
				Pitch.Torso == -31.5f && Pitch.Arm == -61.5f);
			Yaw.Frame(-.25f, Dt, false);
			Pitch.Frame(.25f, Dt, false);
			CHECK("reversal responds at the physical stops", Yaw.Arm == 124.5f && Pitch.Arm == -61.25f);
		}
	}

	void TestStockWeapons()
	{
		using namespace TimberWolf;
		FOnlineMounts Online;
		const auto& Fit = Armory::TimberWolfStock;
		CHECK("starter socket families", Armory::Accepts(Fit.MountKind(0), Armory::ERMediumLaser.Mount) &&
			!Armory::Accepts(Fit.MountKind(0), Armory::LRM20.Mount) && !Armory::Accepts(Fit.MountKind(7), Armory::MachineGun.Mount));
		Online.fill(true);
		for (int Fps : {30, 60, 144})
		{
			FArsenal Rack;
			Rack.QueueGroup(1);
			Rack.QueueGroup(5);
			double Burn = 0.;
			int Rounds = 0, Missiles = 0;
			for (int Frame = 0; Frame < 2 * Fps; ++Frame)
			{
				auto Events = Rack.Advance(1. / Fps, 1u << 3, Online);
				for (const auto& Event : Events)
				{
					Burn += Event.BeamDamage;
					Rounds += Event.Rounds;
					Missiles += Event.Missiles;
				}
			}
			CHECK("paired burns integrate at every frame rate", std::abs(Burn - 22.) < 1.e-6);
			CHECK("two MGs at ten rounds per second", Rounds == 40 && Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == 2160);
			CHECK("two 20-round streams per tap", Missiles == 40 && Rack.Ammo(EWeapon::LRM20) == 440);
			CHECK("17 doubles shed 3.91 heat per second with Cool Run",
				std::abs(Rack.Heat - (31. - (2. - 1./120.) * 3.91)) < .001);
		}
		FArsenal Rack;
		Online[7] = false;
		Rack.LRMRounds[ERegion::RightTorso] = 13;
		Rack.LRMRounds[ERegion::LeftTorso] = 0;
		Rack.QueueGroup(5);
		auto First = Rack.Advance(0.025, 0, Online);
		CHECK("one live rack takes partial bin", First[7].Missiles == 0 && First[8].Missiles == 2 && Rack.Ammo(EWeapon::LRM20) == 0);
		Online[8] = false;
		Rack.Advance(0.05, 0, Online);
		CHECK("disabling a rack returns unlaunched ammunition", Rack.Ammo(EWeapon::LRM20) == 11 && Rack.Cycles[8].MissilesLeft == 0);
		Online.fill(true);
		Rack = FArsenal{};
		Rack.Heat = 58.5;
		Rack.QueueGroup(1);
		auto Hot = Rack.Advance(0.02, 0, Online);
		CHECK("paired beams begin before thermal shutoff", Hot[0].Starts == 1 && Hot[1].Starts == 1 && !Rack.Shutdown);
		Rack.Advance(0.10, 0, Online);
		CHECK("paired beam heat crosses the shutdown threshold during burn", Rack.Shutdown);
		Rack.QueueGroup(4);
		Rack.Advance(0.2, 0, Online);
		CHECK("shutdown blocks new fire", Rack.RemainingAmmo(Armory::EAmmo::MachineGun) == StockMGAmmo);
		Rack.Advance(12., 0, Online);
		CHECK("sinks recover thermal interlock", !Rack.Shutdown && Rack.Heat < HeatCapacity * 0.8);
		CHECK("energy range falloff", DamageFraction(Weapons[0], 740.) == 1. && DamageFraction(Weapons[0], 1110.) == 0.5 && DamageFraction(Weapons[0], 1480.) == 0.);
		CHECK("Clan LRM close-range ramp and cutoff", DamageFraction(Weapons[4], 90.) == 0.25 && DamageFraction(Weapons[4], 180.) == 1. && DamageFraction(Weapons[4], 901.) == 0.);
		CHECK("base ballistic range", std::abs(Weapons[3].OptimalMeters - 130.) < 0.001 && std::abs(Weapons[3].MaxMeters - 260.) < 0.001);
		CHECK("direct-fire LRM velocity", std::abs(DirectLRMMetersPerSecond - 245.) < 0.001);
		std::puts("Stock armament checked at 30, 60 and 144 FPS.");
	}

    void TestPPCImpact()
    {
        FChassisDamageModel Model;
        const auto Rear = EArmorFacing::Rear;
        const auto Before = Model.GetAllHealth();
        const auto Hit = Model.ApplyWeaponImpact(ERegion::Hull, 10.f, Rear, .25f);
        CHECK("one PPC hit credits the three affected armor sections", Hit.ArmorDamage == 15.f &&
            Hit.ChangedRegions == (RegionBit(ERegion::Hull) | RegionBit(ERegion::LeftTorso) | RegionBit(ERegion::RightTorso)));
        for (const auto Side : {ERegion::LeftTorso, ERegion::RightTorso})
        {
            const auto& Old = Before[ToIndex(Side)];
            const auto& New = Model.GetHealth(Side);
            CHECK("splash stays on the impacted facing", Old.RearArmor - New.RearArmor == 2.5f && Old.FrontArmor == New.FrontArmor);
        }
        Model.Reset();
        CHECK("arm hit splashes only the attached torso",
            Model.ApplyWeaponImpact(ERegion::RightArm, 10.f, EArmorFacing::Front, .25f).ArmorDamage == 12.5f);
        Model.Reset();
        CHECK("direct head hit has no adjacent section",
            Model.ApplyWeaponImpact(ERegion::Cockpit, 10.f, EArmorFacing::Front, .25f).ChangedRegions == RegionBit(ERegion::Cockpit));
        Model.Reset();
        CHECK("ordinary PPC stays pinpoint",
            Model.ApplyWeaponImpact(ERegion::Hull, 10.f, EArmorFacing::Front, 0.f).ArmorDamage == 10.f);
    }

	void TestReset()
	{
		FChassisDamageModel Model;
		for (const ERegion Region : AllRegions)
		{
			Model.ApplyDamage(Region, 10000.f);
			CHECK(GetRegionName(Region), Model.IsDisabled(Region));
		}
		Model.Reset();
		for (const ERegion Region : AllRegions)
		{
			CHECK(GetRegionName(Region), IsFull(Model, Region));
		}
		const FDamageResult Result = Model.ApplyDamage(ERegion::Cockpit, 28.f);
		CHECK("after reset", Result.ArmorDamage == 18.f && Result.StructureDamage == 10.f && !Model.IsDisabled(ERegion::Cockpit));
	}
}

int main()
{
	TestDefinitionTable();
	TestStockProtection();
	TestStandingBounds();
	TestImpacts();
	TestArmorThenStructureThenDisabled();
	TestOverflowIsDiscardedAndIsolated();
	TestImpactFacings();
	TestTorsoPlates();
	TestArmorAndStructureReadouts();
	TestSharedAndUndirectedArmor();
	TestChassisDestruction();
	TestDestroyedSectionTransfer();
	TestSideTorsoDamage();
    TestPPCImpact();
	TestReset();
	TestTimberWolfDrive();
	TestTimberWolfAim();
	TestStockWeapons();
	std::printf("%s: %d impact cases, %d failures\n", Failures == 0 ? "PASS" : "FAIL",
		static_cast<int>(sizeof(ImpactCases) / sizeof(ImpactCases[0])), Failures);
	return Failures == 0 ? 0 : 1;
}
