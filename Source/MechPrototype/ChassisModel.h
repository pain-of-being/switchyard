// Engine-independent chassis geometry and component damage model.
//
// Plain C++ with no Unreal types, so it builds inside the MechPrototype module
// and in the portable tests under Tests/.
//
// Units and axes: Unreal centimetres, +X forward, +Y right, +Z up.
//
// Chassis space: origin on the ground plane, centred between the feet, on the
// native skeleton origin. Every point passed to or returned from this API is in
// chassis space.
//
// Frames: legs are fixed to the chassis origin (EFrame::Root). Hull, cockpit
// and arms (EFrame::Torso) are placed relative to TorsoPivot and rotate about
// +Z through it by the torso yaw. Positive yaw turns the torso right (+X toward
// +Y), matching FRotator yaw. Queries take the yaw as given; callers apply
// MaxTorsoYawDegrees.
//
// Boxes are inclusive of their faces. Region interiors never overlap, but
// neighbouring regions share faces; equal answers resolve to the earlier
// region in definition order.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

#include "MechEngineType.h"
#include "TimberWolfDrive.h"

namespace MechChassis
{
	enum class ERegion : uint8_t
	{
		Hull,
		Cockpit,
		LeftArm,
		RightArm,
		LeftLeg,
		RightLeg,
		LeftTorso,
		RightTorso,
	};

	inline constexpr std::size_t RegionCount = 8;

	// Definition order: iteration order and tie-break order for every query.
	inline constexpr std::array<ERegion, RegionCount> AllRegions = {
		ERegion::Hull, ERegion::Cockpit, ERegion::LeftArm, ERegion::RightArm, ERegion::LeftLeg, ERegion::RightLeg,
		ERegion::LeftTorso, ERegion::RightTorso,
	};

	constexpr std::size_t ToIndex(ERegion Region)
	{
		return static_cast<std::size_t>(Region);
	}

	static_assert(RegionCount <= 8, "The region-change mask must cover the chassis");
	constexpr uint8_t RegionBit(ERegion Region) { return static_cast<uint8_t>(1u << ToIndex(Region)); }

	constexpr bool HasSeparateRearArmor(ERegion Region)
	{
		return Region == ERegion::Hull || Region == ERegion::LeftTorso || Region == ERegion::RightTorso;
	}

	const char* GetRegionName(ERegion Region);

	enum class EFrame : uint8_t
	{
		Root,  // Centre is relative to the chassis origin; never rotates.
		Torso, // Centre is relative to TorsoPivot; yaws with the upper body.
	};

	struct FVec3
	{
		float X = 0.f;
		float Y = 0.f;
		float Z = 0.f;
	};

	struct FRegionDefinition
	{
		ERegion Region;
		EFrame Frame;
		FVec3 Center;      // Box centre in its frame (cm).
		FVec3 HalfExtents; // Box half-extents (cm), same convention as a UE box extent.
		float MaxArmor;
		float MaxStructure;
		float RearArmor = 0.f;

		constexpr float MaxFrontArmor() const { return MaxArmor - RearArmor; }
		constexpr float MaxRearArmor() const { return RearArmor; }
	};

	constexpr FRegionDefinition DefineRegion(ERegion Region, EFrame Frame, FVec3 Center, FVec3 HalfExtents,
		float FrontArmor, float RearArmor, float Structure)
	{
		return { Region, Frame, Center, HalfExtents, FrontArmor + RearArmor, Structure, RearArmor };
	}

	struct FChassisDefinition
	{
		FVec3 TorsoPivot;         // Torso yaw pivot in chassis space (cm).
		float MaxTorsoYawDegrees; // Symmetric torso yaw limit.
		std::array<FRegionDefinition, RegionCount> Regions; // Must be in ERegion order.
		EEngineType Engine = EEngineType::XLR;
		int IntegralSinks = 10;
        bool bSingleHeatSinks = false;
        std::array<int, RegionCount> ExternalSinks{};
        int EngineMountedSinks = 0;
        bool bClanSinkTechnology = false;
	};

	// MWO 1.4.343.0, TBR-Prime neutral pose. The first-person view is 8 cm behind COCKPIT_CAM.
	inline constexpr FVec3 TorsoYawPivot = { -30.71f, 0.f, 1095.78f }; // Bip01 Spine2
	inline constexpr FVec3 CockpitEye = { 277.71f, 0.f, 1229.17f };
	inline constexpr float BareShoulderHeight = 1437.87f;
	inline constexpr float AntennaHeight = 1558.16f;
	inline constexpr float StockRackHeight = 1571.20f;
	inline constexpr float StockWidth = 1184.63f;
	// The walking capsule clears terrain at the bare shoulder. Equipment has its own shot collision.
	inline constexpr float MovementCapsuleRadius = 250.f;

	// Native target01..07 joints and the head plate centre in the same zero-yaw rest frame.
	inline constexpr std::array<FVec3, RegionCount> TargetPoints = {{
		{144.29f, 0.f, 1193.77f}, {438.5f, 0.f, 1189.4f},
		{-151.64f, -539.19f, 803.89f}, {-169.63f, 487.75f, 853.40f},
		{-192.96f, -250.34f, 562.51f}, {-193.73f, 307.64f, 548.28f},
		{78.90f, -175.f, 1193.77f}, {78.90f, 175.f, 1193.77f}
	}};

	constexpr FVec3 InTorsoFrame(FVec3 Point)
	{
		return { Point.X - TorsoYawPivot.X, Point.Y - TorsoYawPivot.Y, Point.Z - TorsoYawPivot.Z };
	}

	// Coarse region guides in centimetres around the native body, feet and fitted forearms.
	// The game intersects the visible posed triangles for weapon hits.
	inline constexpr FChassisDefinition DefaultChassis = {
		TorsoYawPivot, TimberWolf::TorsoYawLimit,
		{ {
			// Region, reference frame, centre, half extents, front armor, rear armor, structure.
			DefineRegion(ERegion::Hull,       EFrame::Torso, InTorsoFrame({30, 0, 1050}),     {220, 135, 210}, 72, 18, 46),
			DefineRegion(ERegion::Cockpit,    EFrame::Torso, InTorsoFrame({356, 0, 1218}),    {102, 100, 55},  18,  0, 15),
			DefineRegion(ERegion::LeftArm,    EFrame::Torso, InTorsoFrame({0, -495, 910}),    {220, 84, 158},  48,  0, 24),
			DefineRegion(ERegion::RightArm,   EFrame::Torso, InTorsoFrame({0, 495, 910}),     {220, 84, 158},  48,  0, 24),
			DefineRegion(ERegion::LeftLeg,    EFrame::Root, {-60, -288.51f, 417.345f},        {235, 115, 417.345f}, 64, 0, 32),
			DefineRegion(ERegion::RightLeg,   EFrame::Root, {-60, 288.51f, 417.345f},         {235, 115, 417.345f}, 64, 0, 32),
			DefineRegion(ERegion::LeftTorso,  EFrame::Torso, InTorsoFrame({0, -276, 1218}),   {228, 130, BareShoulderHeight - 1218.f}, 50, 14, 32),
			DefineRegion(ERegion::RightTorso, EFrame::Torso, InTorsoFrame({0, 276, 1218}),    {228, 130, BareShoulderHeight - 1218.f}, 50, 14, 32),
		} },
        EEngineType::ClanXL, 10, false, {0, 0, 1, 1, 0, 0, 0, 0}, 5, true
	};

	// Regions in ERegion order, positive extents, non-negative armor, positive
	// structure, and a yaw limit within [0, 180].
	constexpr bool IsValidChassisDefinition(const FChassisDefinition& Chassis)
	{
		if (!(Chassis.MaxTorsoYawDegrees >= 0.f && Chassis.MaxTorsoYawDegrees <= 180.f))
		{
			return false;
		}
		for (std::size_t Index = 0; Index < RegionCount; ++Index)
		{
			const FRegionDefinition& Definition = Chassis.Regions[Index];
			if (Definition.Region != AllRegions[Index])
			{
				return false;
			}
			if (!(Definition.HalfExtents.X > 0.f && Definition.HalfExtents.Y > 0.f && Definition.HalfExtents.Z > 0.f))
			{
				return false;
			}
			if (!(Definition.MaxArmor >= 0.f && Definition.MaxStructure > 0.f))
			{
				return false;
			}
			if (!(Definition.RearArmor >= 0.f && Definition.MaxFrontArmor() >= 0.f) ||
				(!HasSeparateRearArmor(Definition.Region) && Definition.RearArmor != 0.f))
			{
				return false;
			}
		}
		return true;
	}

	static_assert(IsValidChassisDefinition(DefaultChassis), "DefaultChassis must be in ERegion order with valid values");

	inline const FRegionDefinition& GetRegionDefinition(const FChassisDefinition& Chassis, ERegion Region)
	{
		return Chassis.Regions[ToIndex(Region)];
	}

	// --- Geometry ---------------------------------------------------------

	struct FBounds
	{
		FVec3 Min;
		FVec3 Max;
	};

	struct FSegmentHit
	{
		ERegion Region = ERegion::Hull;
		float Fraction = 0.f; // Entry point as a fraction of Start->End, in [0, 1].
		FVec3 Location;       // Entry point in chassis space.
	};

	// Axis-aligned bounds of every region at the given torso yaw.
	FBounds GetChassisBounds(const FChassisDefinition& Chassis, float TorsoYawDegrees);

	// First region entered by the segment Start->End. A segment starting inside
	// or on a box enters it at fraction 0, so a zero-length segment hits the
	// region containing that point. Equal entry fractions resolve to definition
	// order. Non-finite coordinates or yaw are a miss.
	bool IntersectSegment(const FChassisDefinition& Chassis, const FVec3& Start, const FVec3& End, float TorsoYawDegrees,
		FSegmentHit& OutHit);

	// --- Damage -----------------------------------------------------------

	enum class EArmorFacing : uint8_t
	{
		Undirected,
		Front,
		Rear,
	};

	// Travel is the projectile's incoming movement in chassis space at impact.
	// Exactly broadside and vertical hits use the front plate.
	EArmorFacing GetImpactFacing(const FVec3& Travel, float TorsoYawDegrees);

	struct FRegionHealth
	{
		float Armor = 0.f; // Sum of the surviving plates, also used by whole-region wear.
		float Structure = 0.f;
		float FrontArmor = 0.f; // The full single pool for head, arms and legs.
		float RearArmor = 0.f;
	};

	struct FDamageResult
	{
		ERegion Region = ERegion::Hull; // Original impact location, even on transfer.
		float ArmorDamage = 0.f;
		float StructureDamage = 0.f;
		// Includes transfer attenuation and overkill. Detached arm health is uncredited.
		float DiscardedDamage = 0.f;
		bool bDisabledByThisHit = false; // A previously live recipient lost its structure.
		uint8_t ChangedRegions = 0;
	};

	// Directed weapon damage carries 40% of its remainder across each destroyed section to the next inward
	// section, on the same facing. Undirected damage stays in the addressed section.
	class FChassisDamageModel
	{
	public:
		explicit FChassisDamageModel(const FChassisDefinition& InChassis = DefaultChassis);

		// Restores every region to its maximum armor and structure.
		void Reset();
		void RefitProtection(const FChassisDefinition& Fit);
        const FChassisDefinition& Definition() const { return Chassis; }

		// Amount must be finite and positive; anything else changes nothing and
		// returns an all-zero result.
		// Undirected hits retain the pooled contract, spending front then rear before structure.
		FDamageResult ApplyWeaponImpact(ERegion Region, float Amount, EArmorFacing Facing, float SplashFraction);
		FDamageResult ApplyDamage(ERegion Region, float Amount, EArmorFacing Facing = EArmorFacing::Undirected);
		float ApplyInternalDamage(ERegion Region, float Amount, uint8_t* OutChangedRegions = nullptr);

		const FRegionHealth& GetHealth(ERegion Region) const;
		const std::array<FRegionHealth, RegionCount>& GetAllHealth() const { return Health; }
		void RestoreNetworkHealth(ERegion Region, float Front, float Rear, float Structure);
		float GetArmorFraction(ERegion Region, bool bRear) const;
		float GetStructureFraction(ERegion Region) const;
		float GetIntegrityPercent() const;
		bool IsDisabled(ERegion Region) const;
		bool IsMechDestroyed() const;

	private:
		FChassisDefinition Chassis;
		std::array<FRegionHealth, RegionCount> Health;
		std::array<std::array<float, 2>, RegionCount> ArmorDamage{};
	};
}
