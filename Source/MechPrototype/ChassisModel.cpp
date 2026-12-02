#include "ChassisModel.h"

#include <algorithm>
#include <cmath>

namespace MechChassis
{
	namespace
	{
		constexpr double RadiansPerDegree = 3.14159265358979323846 / 180.0;

		constexpr ERegion InwardRegion(ERegion Region)
		{
			switch (Region)
			{
			case ERegion::LeftArm:
			case ERegion::LeftLeg: return ERegion::LeftTorso;
			case ERegion::RightArm:
			case ERegion::RightLeg: return ERegion::RightTorso;
			case ERegion::LeftTorso:
			case ERegion::RightTorso: return ERegion::Hull;
			default: return Region;
			}
		}

		struct FVec3d
		{
			double X;
			double Y;
			double Z;
		};

		FVec3d ToDouble(const FVec3& Value)
		{
			return { static_cast<double>(Value.X), static_cast<double>(Value.Y), static_cast<double>(Value.Z) };
		}

		FVec3 ToFloat(const FVec3d& Value)
		{
			return { static_cast<float>(Value.X), static_cast<float>(Value.Y), static_cast<float>(Value.Z) };
		}

		bool IsFinite(const FVec3& Value)
		{
			return std::isfinite(Value.X) && std::isfinite(Value.Y) && std::isfinite(Value.Z);
		}

		double Component(const FVec3d& Value, int Axis)
		{
			return Axis == 0 ? Value.X : (Axis == 1 ? Value.Y : Value.Z);
		}

		// A region's box as a centre and yaw in chassis space, in double precision.
		struct FBoxFrame
		{
			FVec3d Center;
			FVec3d HalfExtents;
			double Cos;
			double Sin;
		};

		FBoxFrame GetBoxFrame(const FChassisDefinition& Chassis, ERegion Region, float TorsoYawDegrees)
		{
			const FRegionDefinition& Definition = GetRegionDefinition(Chassis, Region);
			const FVec3d Local = ToDouble(Definition.Center);

			FBoxFrame Frame{};
			Frame.HalfExtents = ToDouble(Definition.HalfExtents);
			if (Definition.Frame == EFrame::Torso)
			{
				const double YawRadians = static_cast<double>(TorsoYawDegrees) * RadiansPerDegree;
				Frame.Cos = std::cos(YawRadians);
				Frame.Sin = std::sin(YawRadians);
				const FVec3d Pivot = ToDouble(Chassis.TorsoPivot);
				Frame.Center = {
					Pivot.X + Local.X * Frame.Cos - Local.Y * Frame.Sin,
					Pivot.Y + Local.X * Frame.Sin + Local.Y * Frame.Cos,
					Pivot.Z + Local.Z,
				};
			}
			else
			{
				Frame.Cos = 1.0;
				Frame.Sin = 0.0;
				Frame.Center = Local;
			}
			return Frame;
		}

		// Chassis-space offset rotated into the box's axes.
		FVec3d ToBoxLocal(const FBoxFrame& Frame, const FVec3d& Offset)
		{
			return {
				Offset.X * Frame.Cos + Offset.Y * Frame.Sin,
				-Offset.X * Frame.Sin + Offset.Y * Frame.Cos,
				Offset.Z,
			};
		}

		// Slab test. Returns the entry fraction in [0, 1], or a negative value on a miss.
		double IntersectBox(const FBoxFrame& Frame, const FVec3d& Start, const FVec3d& Delta)
		{
			const FVec3d Origin =
				ToBoxLocal(Frame, { Start.X - Frame.Center.X, Start.Y - Frame.Center.Y, Start.Z - Frame.Center.Z });
			const FVec3d Direction = ToBoxLocal(Frame, Delta);

			double Enter = 0.0;
			double Exit = 1.0;
			for (int Axis = 0; Axis < 3; ++Axis)
			{
				const double O = Component(Origin, Axis);
				const double D = Component(Direction, Axis);
				const double H = Component(Frame.HalfExtents, Axis);
				if (D == 0.0)
				{
					if (std::fabs(O) > H)
					{
						return -1.0;
					}
					continue;
				}
				double Near = (-H - O) / D;
				double Far = (H - O) / D;
				if (Near > Far)
				{
					const double Swap = Near;
					Near = Far;
					Far = Swap;
				}
				if (Near > Enter)
				{
					Enter = Near;
				}
				if (Far < Exit)
				{
					Exit = Far;
				}
				if (Enter > Exit)
				{
					return -1.0;
				}
			}
			return Enter;
		}
	}

	const char* GetRegionName(ERegion Region)
	{
		switch (Region)
		{
		case ERegion::Hull:
			return "Hull";
		case ERegion::Cockpit:
			return "Cockpit";
		case ERegion::LeftArm:
			return "LeftArm";
		case ERegion::RightArm:
			return "RightArm";
		case ERegion::LeftLeg:
			return "LeftLeg";
		case ERegion::RightLeg:
			return "RightLeg";
		case ERegion::LeftTorso:
			return "LeftTorso";
		case ERegion::RightTorso:
			return "RightTorso";
		}
		return "Unknown";
	}

	FBounds GetChassisBounds(const FChassisDefinition& Chassis, float TorsoYawDegrees)
	{
		FVec3d Min = { HUGE_VAL, HUGE_VAL, HUGE_VAL };
		FVec3d Max = { -HUGE_VAL, -HUGE_VAL, -HUGE_VAL };
		for (const ERegion Region : AllRegions)
		{
			const FBoxFrame Frame = GetBoxFrame(Chassis, Region, TorsoYawDegrees);
			const double ExtentX = std::fabs(Frame.Cos) * Frame.HalfExtents.X + std::fabs(Frame.Sin) * Frame.HalfExtents.Y;
			const double ExtentY = std::fabs(Frame.Sin) * Frame.HalfExtents.X + std::fabs(Frame.Cos) * Frame.HalfExtents.Y;
			const double ExtentZ = Frame.HalfExtents.Z;
			Min.X = std::fmin(Min.X, Frame.Center.X - ExtentX);
			Min.Y = std::fmin(Min.Y, Frame.Center.Y - ExtentY);
			Min.Z = std::fmin(Min.Z, Frame.Center.Z - ExtentZ);
			Max.X = std::fmax(Max.X, Frame.Center.X + ExtentX);
			Max.Y = std::fmax(Max.Y, Frame.Center.Y + ExtentY);
			Max.Z = std::fmax(Max.Z, Frame.Center.Z + ExtentZ);
		}
		return { ToFloat(Min), ToFloat(Max) };
	}

	bool IntersectSegment(const FChassisDefinition& Chassis, const FVec3& Start, const FVec3& End, float TorsoYawDegrees,
		FSegmentHit& OutHit)
	{
		if (!IsFinite(Start) || !IsFinite(End) || !std::isfinite(TorsoYawDegrees))
		{
			return false;
		}
		const FVec3d StartD = ToDouble(Start);
		const FVec3d EndD = ToDouble(End);
		const FVec3d Delta = { EndD.X - StartD.X, EndD.Y - StartD.Y, EndD.Z - StartD.Z };

		bool bFound = false;
		double BestFraction = 0.0;
		ERegion BestRegion = ERegion::Hull;
		for (const ERegion Region : AllRegions)
		{
			const double Fraction = IntersectBox(GetBoxFrame(Chassis, Region, TorsoYawDegrees), StartD, Delta);
			if (Fraction >= 0.0 && (!bFound || Fraction < BestFraction))
			{
				bFound = true;
				BestFraction = Fraction;
				BestRegion = Region;
			}
		}
		if (bFound)
		{
			OutHit.Region = BestRegion;
			OutHit.Fraction = static_cast<float>(BestFraction);
			OutHit.Location = ToFloat({
				StartD.X + Delta.X * BestFraction,
				StartD.Y + Delta.Y * BestFraction,
				StartD.Z + Delta.Z * BestFraction,
			});
		}
		return bFound;
	}

	FChassisDamageModel::FChassisDamageModel(const FChassisDefinition& InChassis)
		: Chassis(InChassis)
	{
		Reset();
	}

	EArmorFacing GetImpactFacing(const FVec3& Travel, float TorsoYawDegrees)
	{
		const double Yaw = TorsoYawDegrees * RadiansPerDegree;
		const double ForwardTravel = Travel.X * std::cos(Yaw) + Travel.Y * std::sin(Yaw);
		// Keep exact broadside hits stable through world/chassis rotation and float conversion.
		const double SideTolerance = 1.e-6 * std::hypot(static_cast<double>(Travel.X), static_cast<double>(Travel.Y));
		return ForwardTravel > SideTolerance ? EArmorFacing::Rear : EArmorFacing::Front;
	}

	void FChassisDamageModel::Reset()
	{
		ArmorDamage = {};
		for (const ERegion Region : AllRegions)
		{
			const FRegionDefinition& Definition = GetRegionDefinition(Chassis, Region);
			Health[ToIndex(Region)] = { Definition.MaxArmor, Definition.MaxStructure, Definition.MaxFrontArmor(), Definition.MaxRearArmor() };
		}
	}

	float FChassisDamageModel::ApplyInternalDamage(ERegion Region, float Amount, uint8_t* OutChangedRegions)
	{
		if (OutChangedRegions) *OutChangedRegions = 0;
		if (!std::isfinite(Amount) || Amount <= 0.f) return 0.f;
		auto& Structure = Health[ToIndex(Region)].Structure;
		const float Loss = std::min(Structure, Amount);
		if (Loss <= 0.f) return 0.f;
		Structure -= Loss;
		uint8_t Changed = RegionBit(Region);
		if (Structure == 0.f && (Region == ERegion::LeftTorso || Region == ERegion::RightTorso))
		{
			const ERegion Arm = Region == ERegion::LeftTorso ? ERegion::LeftArm : ERegion::RightArm;
			auto& ArmHealth = Health[ToIndex(Arm)];
			if (ArmHealth.Armor > 0.f || ArmHealth.Structure > 0.f)
			{
				ArmHealth = {};
				Changed |= RegionBit(Arm);
			}
		}
		if (OutChangedRegions) *OutChangedRegions = Changed;
		return Loss;
	}

	FDamageResult FChassisDamageModel::ApplyDamage(ERegion Region, float Amount, EArmorFacing Facing)
	{
		FDamageResult Result;
		Result.Region = Region;
		if (!std::isfinite(Amount) || !(Amount > 0.f))
		{
			return Result;
		}

		float Remaining = Amount;
		while (Remaining > 0.f)
		{
			FRegionHealth& Section = Health[ToIndex(Region)];
			if (Section.Structure > 0.f)
			{
				const bool bRear = Facing == EArmorFacing::Rear && HasSeparateRearArmor(Region);
				float& Plate = bRear ? Section.RearArmor : Section.FrontArmor;
				const float PlateLoss = std::min(Remaining, Plate);
				Plate -= PlateLoss;
				ArmorDamage[ToIndex(Region)][bRear ? 1 : 0] += PlateLoss;
				Remaining -= PlateLoss;
				float RearLoss = 0.f;
				if (Facing == EArmorFacing::Undirected)
				{
					RearLoss = std::min(Remaining, Section.RearArmor);
					Section.RearArmor -= RearLoss;
					ArmorDamage[ToIndex(Region)][1] += RearLoss;
					Remaining -= RearLoss;
				}
				Section.Armor = Section.FrontArmor + Section.RearArmor;
				Result.ArmorDamage += PlateLoss + RearLoss;
				uint8_t Changed = 0;
				const float StructureLoss = ApplyInternalDamage(Region, Remaining, &Changed);
				Remaining -= StructureLoss;
				Result.StructureDamage += StructureLoss;
				Result.ChangedRegions |= Changed | RegionBit(Region);
				Result.bDisabledByThisHit |= Section.Structure == 0.f;
			}

			const ERegion Next = InwardRegion(Region);
			if (Remaining <= 0.f || Facing == EArmorFacing::Undirected || Next == Region || IsMechDestroyed())
				break;
			const float Inward = Remaining * .4f;
			Result.DiscardedDamage += Remaining - Inward;
			Remaining = Inward;
			Region = Next;
		}
		Result.DiscardedDamage += Remaining;
		return Result;
	}

    FDamageResult FChassisDamageModel::ApplyWeaponImpact(ERegion Region, float Amount, EArmorFacing Facing, float SplashFraction)
    {
        auto Total = ApplyDamage(Region, Amount, Facing);
        if (!(SplashFraction > 0.f) || IsMechDestroyed()) return Total;
        auto Splash = [&](ERegion Neighbor)
        {
            if (IsMechDestroyed()) return;
            const auto Hit = ApplyDamage(Neighbor, Amount * SplashFraction, Facing);
            Total.ArmorDamage += Hit.ArmorDamage;
            Total.StructureDamage += Hit.StructureDamage;
            Total.DiscardedDamage += Hit.DiscardedDamage;
            Total.ChangedRegions |= Hit.ChangedRegions;
            Total.bDisabledByThisHit |= Hit.bDisabledByThisHit;
        };
        switch (Region)
        {
            case ERegion::Hull: Splash(ERegion::LeftTorso); Splash(ERegion::RightTorso); break;
            case ERegion::LeftTorso: Splash(ERegion::Hull); Splash(ERegion::LeftArm); break;
            case ERegion::RightTorso: Splash(ERegion::Hull); Splash(ERegion::RightArm); break;
            case ERegion::Cockpit: break;
            default: Splash(InwardRegion(Region)); break;
        }
        return Total;
    }

	const FRegionHealth& FChassisDamageModel::GetHealth(ERegion Region) const
	{
		return Health[ToIndex(Region)];
	}

	void FChassisDamageModel::RestoreNetworkHealth(ERegion Region, float Front, float Rear, float Structure)
	{
		const auto I = ToIndex(Region);
		const auto& Limits = Chassis.Regions[I];
		Front = std::clamp(Front, 0.f, Limits.MaxFrontArmor());
		Rear = std::clamp(Rear, 0.f, Limits.MaxRearArmor());
		Health[I] = { Front + Rear, std::clamp(Structure, 0.f, Limits.MaxStructure), Front, Rear };
		ArmorDamage[I] = {Limits.MaxFrontArmor() - Front, Limits.MaxRearArmor() - Rear};
	}

	void FChassisDamageModel::RefitProtection(const FChassisDefinition& Fit)
	{
		for (const auto Region : AllRegions)
		{
			const auto Index = ToIndex(Region);
			auto& Existing = Chassis.Regions[Index];
			const auto& New = Fit.Regions[Index];
			auto& State = Health[Index];
			// A stripped facing still owes its prior damage if the pilot removes and later replaces the plate.
			if (State.Structure > 0.f)
			{
				State.FrontArmor = std::max(0.f, New.MaxFrontArmor() - ArmorDamage[Index][0]);
				State.RearArmor = std::max(0.f, New.MaxRearArmor() - ArmorDamage[Index][1]);
			}
			else
			{
				State.FrontArmor = std::min(State.FrontArmor, New.MaxFrontArmor());
				State.RearArmor = std::min(State.RearArmor, New.MaxRearArmor());
			}
			State.Armor = State.FrontArmor + State.RearArmor;
			Existing.MaxArmor = New.MaxArmor;
			Existing.RearArmor = New.RearArmor;
		}
		Chassis.Engine = Fit.Engine;
		Chassis.IntegralSinks = Fit.IntegralSinks;
        Chassis.ExternalSinks = Fit.ExternalSinks;
        Chassis.EngineMountedSinks = Fit.EngineMountedSinks;
        Chassis.bSingleHeatSinks = Fit.bSingleHeatSinks;
        Chassis.bClanSinkTechnology = Fit.bClanSinkTechnology;
	}

	float FChassisDamageModel::GetArmorFraction(ERegion Region, bool bRear) const
	{
		const FRegionDefinition& Definition = GetRegionDefinition(Chassis, Region);
		const FRegionHealth& RegionHealth = GetHealth(Region);
		const bool bRearPlate = bRear && HasSeparateRearArmor(Region);
		const float Max = bRearPlate ? Definition.MaxRearArmor() : Definition.MaxFrontArmor();
		const float Current = bRearPlate ? RegionHealth.RearArmor : RegionHealth.FrontArmor;
		return Max > 0.f ? Current / Max : 0.f;
	}

	float FChassisDamageModel::GetIntegrityPercent() const
	{
		float Remaining = 0.f, Maximum = 0.f;
		for (const auto& Part : Definition().Regions)
		{
			const auto& Hp = GetHealth(Part.Region);
			Remaining += Hp.Armor + Hp.Structure;
			Maximum += Part.MaxArmor + Part.MaxStructure;
		}
		return 100.f * Remaining / Maximum;
	}

	float FChassisDamageModel::GetStructureFraction(ERegion Region) const
	{
		const float Max = GetRegionDefinition(Chassis, Region).MaxStructure;
		return Max > 0.f ? GetHealth(Region).Structure / Max : 0.f;
	}

	bool FChassisDamageModel::IsDisabled(ERegion Region) const
	{
		return Health[ToIndex(Region)].Structure <= 0.f;
	}

	bool FChassisDamageModel::IsMechDestroyed() const
	{
		return IsDisabled(ERegion::Hull) || IsDisabled(ERegion::Cockpit) ||
			(IsDisabled(ERegion::LeftLeg) && IsDisabled(ERegion::RightLeg)) ||
			(HasSideMountedEngine(Chassis.Engine) && IsDisabled(ERegion::LeftTorso) && IsDisabled(ERegion::RightTorso));
	}
}
