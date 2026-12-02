// Weapon definitions: everything known about a weapon in one value.
//
// Plain C++17 with no Unreal types, like ChassisModel.h, so it builds inside the MechPrototype module and in the
// portable tests under tests/. TimberWolfArsenal.h uses these definitions for the fitted weapons.
//
// Units: metres, seconds and degrees; damage, heat and tons as the cockpit shows them. A weapon performs the same
// on whatever carries it: no chassis changes these numbers. Anything that does change them for everyone, such as
// a pilot skill or a piece of equipment, is a bonus applied by Install(). MechLoadout.h says what may be fitted where.
//
// To add a weapon, start from the maker for the way it delivers damage and chain what else is known:
//
//     inline constexpr FWeaponDefinition MyCannon =
//         Cannon("MyCannon", "MY AC", EMount::Ballistic, 10., 3., 2.5, Shell(1300.).Falls())
//             .From2017<1020>().Shoves(.04).Feeds("MyCannonAmmo", 1);
//
// then list it in Catalogue. Anything left out keeps its default, which is always "none".

#pragma once

#include <array>
#include <cmath>
#include <cstddef>

namespace Armory
{
	enum class EMount { Energy, Ballistic, Missile };

	// Whose engineering a weapon is. Two factions' versions of a weapon are separate entries wherever they perform
	// differently; a weapon that would be the same either way is entered once, as Any.
	enum class EFaction { Any, Clan, InnerSphere };

	// How a weapon delivers its damage. Firing code switches on this and never on which weapon it is.
	enum class EDelivery
	{
		Beam,       // Damage spread evenly over a burn held on the target.
		Stream,     // Rounds at a steady rate for as long as the trigger is held.
		Projectile, // One or more shells or bolts that fly to the target.
		Missile,    // A salvo launched in volleys, guided when it has a lock.
	};

	// --- Range ------------------------------------------------------------

	struct FRangePoint
	{
		double Meters = 0.;
		double Scale = 0.;    // Share of full damage at this range.
		double Exponent = 1.; // Shape of the run to the next point: 1 is a straight line.
		bool HoldUntilNext = false;
	};

	// The 2017 ATMs use seven points, including a dead zone and three damage bands.
	struct FRangeCurve
	{
		std::array<FRangePoint, 7> Points{};
		int Count = 0;

		constexpr double Max() const { return Count > 0 ? Points[static_cast<std::size_t>(Count - 1)].Meters : 0.; }

		// End of the highest-damage band. A range bonus leaves a weapon's minimum range alone.
		constexpr int OptimalIndex() const
		{
			int Index = 0;
			for (int I = 1; I < Count; ++I)
				if (Points[static_cast<std::size_t>(I)].Scale >= Points[static_cast<std::size_t>(Index)].Scale) Index = I;
			return Index;
		}
		constexpr double Optimal() const { return Count > 0 ? Points[static_cast<std::size_t>(OptimalIndex())].Meters : 0.; }

		constexpr double At(double Meters) const
		{
			if (Count == 0 || Meters < Points[0].Meters || Meters > Max()) return 0.;
			for (int I = 0; I + 1 < Count; ++I)
			{
				const FRangePoint& Near = Points[static_cast<std::size_t>(I)];
				const FRangePoint& Far = Points[static_cast<std::size_t>(I + 1)];
				if (Meters >= Far.Meters) continue;
				if (Near.HoldUntilNext) return Near.Scale;
				const double Span = Far.Meters - Near.Meters;
				const double T = Span > 0. ? (Meters - Near.Meters) / Span : 1.;
				const double Eased = Near.Exponent == 1. ? T : Near.Exponent == 2. ? T * T : std::pow(T, Near.Exponent);
				return Near.Scale + (Far.Scale - Near.Scale) * Eased;
			}
			return Points[static_cast<std::size_t>(Count - 1)].Scale;
		}

		constexpr FRangeCurve Scaled(double Factor) const
		{
			FRangeCurve Curve = *this;
			for (int I = OptimalIndex(); I < Count; ++I) Curve.Points[static_cast<std::size_t>(I)].Meters *= Factor;
			return Curve;
		}
	};

	template<std::size_t Count>
	constexpr FRangeCurve RangeKnots(const FRangePoint (&Points)[Count])
	{
		FRangeCurve Curve;
		static_assert(Count <= Curve.Points.size(), "Range curve has more points than the runtime can store");
		for (std::size_t I = 0; I < Count; ++I) Curve.Points[I] = Points[I];
		Curve.Count = static_cast<int>(Count);
		return Curve;
	}

	constexpr FRangePoint RangeStep(double Meters, double Scale) { return {Meters, Scale, 1., true}; }

	// Full damage out to Optimal, falling in a straight line to nothing at Max. Equal values cut off at Optimal.
	constexpr FRangeCurve Reach(double Optimal, double Max)
	{
		FRangeCurve Curve;
		Curve.Points[0] = {0., 1., 1.};
		Curve.Points[1] = {Optimal, 1., 1.};
		Curve.Count = 2;
		if (Max > Optimal)
		{
			Curve.Points[2] = {Max, 0., 1.};
			Curve.Count = 3;
		}
		return Curve;
	}

	// As Reach, behind a minimum range: ScaleAtZero of full damage point blank, rising to all of it at FullFrom.
	constexpr FRangeCurve ReachPast(double FullFrom, double ScaleAtZero, double Optimal, double Max, double Exponent = 2.)
	{
		FRangeCurve Curve;
		Curve.Points[0] = {0., ScaleAtZero, Exponent};
		Curve.Points[1] = {FullFrom, 1., 1.};
		Curve.Points[2] = {Optimal, 1., 1.};
		Curve.Count = 3;
		if (Max > Optimal)
		{
			Curve.Points[3] = {Max, 0., 1.};
			Curve.Count = 4;
		}
		return Curve;
	}

	// --- Delivery ---------------------------------------------------------
	// A definition carries all four. Only the one its Delivery names is read.

	struct FBeam
	{
		double Burn = 0.; // Seconds the beam is held; its damage is spread evenly across them.
	};

	struct FStream
	{
		double RoundsPerSecond = 0.;
		double SpreadDegrees = 0.;
	};

	struct FProjectile
	{
		double MetersPerSecond = 0.;
		bool bFalls = false;        // Drops under gravity in flight.
		int Shells = 1;             // Fired for one pull of the trigger.
		double ShellDelay = 0.;     // Seconds between those shells.
		int Pellets = 1;            // Each shell breaks into this many; Damage is one pellet's.
		double SpreadDegrees = 0.;
		double Splash = 0.;         // Share of the damage also dealt to each neighbouring section.
		double Charge = 0.;         // Seconds the trigger is held before releasing it fires.
		double ChargeHold = 0.;     // Seconds a full charge keeps before it is lost.
		int ExtraShots = 0;         // Further pulls allowed during the cooldown.
        double SpinUp = 0., SpinDown = 0., JamRamp = 0., JamCool = 0.;
        constexpr FProjectile Rotary(double Up, double Down, double Ramp, double Cool, double Chance, double Jam) const
        {
            auto P = *this;
            P.SpinUp = Up; P.SpinDown = Down; P.JamRamp = Ramp; P.JamCool = Cool;
            P.JamChance = Chance; P.JamSeconds = Jam;
            return P;
        }
		double JamChance = 0.;      // Chance that an extra shot jams the weapon,
		double JamSeconds = 0.;     // and for how long.

		constexpr FProjectile Falls() const { FProjectile P = *this; P.bFalls = true; return P; }
		constexpr FProjectile Burst(int Count, double Delay) const { FProjectile P = *this; P.Shells = Count; P.ShellDelay = Delay; return P; }
		constexpr FProjectile Scatters(int Count, double Degrees) const { FProjectile P = *this; P.Pellets = Count; P.SpreadDegrees = Degrees; return P; }
		constexpr FProjectile Splashes(double Share) const { FProjectile P = *this; P.Splash = Share; return P; }
		constexpr FProjectile Charges(double Seconds, double Hold) const { FProjectile P = *this; P.Charge = Seconds; P.ChargeHold = Hold; return P; }
		constexpr FProjectile DoubleTaps(double Chance, double Seconds, int Extra = 1) const
		{
			FProjectile P = *this;
			P.ExtraShots = Extra;
			P.JamChance = Chance;
			P.JamSeconds = Seconds;
			return P;
		}
	};

	// A shell or bolt leaving the muzzle at this speed.
	constexpr FProjectile Shell(double MetersPerSecond)
	{
		FProjectile P;
		P.MetersPerSecond = MetersPerSecond;
		return P;
	}

	struct FMissile
	{
		int Salvo = 0;                  // Missiles for one pull of the trigger; Damage is one missile's.
		int VolleySize = 0;             // Leaving the rack together,
		double VolleyDelay = 0.;        // this many seconds apart.
		double MetersPerSecond = 0.;
		double DirectSpeedScale = 1.;   // Faster on a flat course with the target in sight.
		double SpreadDegrees = 0.;      // Fired over cover.
		double DirectSpreadDegrees = 0.;
		bool bGuided = false;
		bool bNeedsLock = false;
		double Tracking = 0.;           // How hard a guided missile turns after its target.

		constexpr FMissile Guided(double Strength, bool NeedsLock = false) const { FMissile M = *this; M.bGuided = true; M.bNeedsLock = NeedsLock; M.Tracking = Strength; return M; }
		constexpr FMissile Spreads(double OverCover, double InSight) const
		{
			FMissile M = *this;
			M.SpreadDegrees = OverCover;
			M.DirectSpreadDegrees = InSight;
			return M;
		}
		constexpr FMissile Direct(double SpeedScale) const { FMissile M = *this; M.DirectSpeedScale = SpeedScale; return M; }
	};

	constexpr FMissile Rack(int Salvo, int VolleySize, double VolleyDelay, double MetersPerSecond)
	{
		FMissile M;
		M.Salvo = Salvo;
		M.VolleySize = VolleySize;
		M.VolleyDelay = VolleyDelay;
		M.MetersPerSecond = MetersPerSecond;
		return M;
	}

	// --- Presentation -----------------------------------------------------

	struct FTint
	{
		float R = 0.f;
		float G = 0.f;
		float B = 0.f; // Linear, and brighter than 1 where it should bloom.
	};

	// What it looks and sounds like. Sounds are asset names for the engine side to find; empty plays nothing.
	struct FWeaponLook
	{
		const char* FireSound = "";
		const char* PairedFireSound = ""; // For the right-hand twin of a paired mount. Empty reuses FireSound.
		const char* LastRoundSound = "";
		FTint Glow{};             // Beam, tracer or bolt.
		double WidthCm = 0.;      // Of the beam or bolt.
		double PulseCm = 0.;      // How far the width swings either way,
		double PulsePeriod = 0.;  // Seconds between accented discharges.
		double PulseReturn = 0.;  // Offset of the softer discharge in each pair.
		const char* Mesh = "";
		bool bArchivedMesh = false; // Mesh is a donor model converted from the client, kept in the private local content.
		const char* ArmorSound = "";
		const char* TerrainSound = "";
		const char* ChargeSound = "";
		const char* HoldSound = "";
		const char* CancelSound = "";
		double MarkRadiusCm = 0.; // The scorch or crater it leaves,
		double MarkSeconds = 0.;  // how long that glows,
		FTint MarkGlow{};         // and how hot.

		constexpr FWeaponLook Sounds(const char* Fire, const char* Paired = "") const
		{
			FWeaponLook L = *this;
			L.FireSound = Fire;
			L.PairedFireSound = Paired;
			return L;
		}
		constexpr FWeaponLook LastRound(const char* Sound) const { FWeaponLook L = *this; L.LastRoundSound = Sound; return L; }
		constexpr FWeaponLook Model(const char* Asset) const { FWeaponLook L = *this; L.Mesh = Asset; L.bArchivedMesh = false; return L; }
		constexpr FWeaponLook ArchivedModel(const char* Asset) const { FWeaponLook L = Model(Asset); L.bArchivedMesh = true; return L; }
		constexpr FWeaponLook Pulses(double Cm, double Period, double Return) const
		{
			FWeaponLook L = *this;
			L.PulseCm = Cm;
			L.PulsePeriod = Period;
			L.PulseReturn = Return;
			return L;
		}
		constexpr FWeaponLook Contacts(const char* Armor, const char* Terrain) const
		{
			FWeaponLook L = *this;
			L.ArmorSound = Armor;
			L.TerrainSound = Terrain;
			return L;
		}
		constexpr FWeaponLook Charging(const char* Charge, const char* Hold, const char* Cancel) const
		{
			FWeaponLook L = *this;
			L.ChargeSound = Charge;
			L.HoldSound = Hold;
			L.CancelSound = Cancel;
			return L;
		}
		constexpr FWeaponLook Marks(double RadiusCm, double Seconds, FTint Hot) const
		{
			FWeaponLook L = *this;
			L.MarkRadiusCm = RadiusCm;
			L.MarkSeconds = Seconds;
			L.MarkGlow = Hot;
			return L;
		}
	};

	constexpr FWeaponLook Glowing(FTint Glow, double WidthCm = 0.)
	{
		FWeaponLook L;
		L.Glow = Glow;
		L.WidthCm = WidthCm;
		return L;
	}

	// The Standard recordings are assigned to individual client items. Related weapons
	// can share a Look, whose original sound names also identify the optional mixes.
	constexpr const char* StandardLaserFireSound(int ClientItemId)
	{
		switch (ClientItemId)
		{
			case 1003: return "IS_Standard_Laser_Small";
			case 1001: return "IS_Standard_Laser_Medium";
			case 1008: // IS Standard Large and IS ER Large use the same recording.
			case 1005: return "IS_Standard_Laser_Large";
			case 1045: return "IS_ER_Laser_Small";
			case 1046: return "IS_ER_Laser_Medium";
			case 1211: return "Clan_ER_Laser_Small";
			case 1212: return "Clan_ER_Laser_Medium";
			case 1213: return "Clan_ER_Laser_Large";
			default: return nullptr;
		}
	}

	// --- Definition -------------------------------------------------------

	// Firing several weapons of one family together costs extra heat once the count reaches From.
	enum class EClassicVolley { Unrestricted, ClanERLarge, ISLarge, PPC, Medium, Count };

	namespace Client2017
	{
		enum class EHardpoint { Energy, Ballistic, Missile, AMS };

		struct FHeatPenalty
		{
			int Family, From;
			double Multiplier;
		};

		struct FWeapon
		{
			int Id, InheritsFrom; // Zero for a standalone item.
			const char* Name;
			EFaction Faction;
			EHardpoint Hardpoint;
			double Tons;
			int Slots;
			double Health, Damage, Heat, Cooldown, Duration, Speed;
			int NumFiring, VolleySize; // Zero for an unspecified XML attribute.
			double VolleyDelay;
			FHeatPenalty Penalty;
			FRangeCurve Range;
		};

#include "WeaponCatalog2017.inl"

		constexpr const FWeapon* Find(int Id)
		{
			for (const auto& Weapon : Weapons)
				if (Weapon.Id == Id) return &Weapon;
			return nullptr;
		}

		// An installed definition must name an actual item in the archived client.
		template<int Id>
		constexpr const FWeapon& Item() { return *Find(Id); }

		// What ArtSource/Weapons/Stock/stock_weapons.py reads for an imported item beyond the catalogue: its ammunition
		// and full-ton module, the client's impulse, missile spread, tracking and volley spacing, and its donor model.
		struct FImport
		{
			int Id;
			const char* Ammo;
			int AmmoPerShot, AmmoModule, RoundsPerTon;
			double Impulse, Spread, Tracking, VolleyDelay, Lifetime;
			int Mouths; // Of the donor housing; at least the salvo.
			const char* Mesh;
		};

#include "WeaponImports2017.inl"

		constexpr const FImport* FindImport(int Id)
		{
			for (const auto& Import : Imports)
				if (Import.Id == Id) return &Import;
			return nullptr;
		}

		// Only an item the importer accepted can be installed from it.
		template<int Id>
		constexpr const FImport& Imported() { return *FindImport(Id); }

		constexpr EClassicVolley ClassicVolley(int Id)
		{
			switch (Id)
			{
				case 1213: return EClassicVolley::ClanERLarge;
				case 1005: case 1008: return EClassicVolley::ISLarge; // IS ER and standard large.
				case 1006: case 1009: case 1047: case 1048: case 1049: case 1217: return EClassicVolley::PPC;
				case 1001: case 1011: case 1046: case 1212: case 1215: case 1247: return EClassicVolley::Medium;
				default: return EClassicVolley::Unrestricted;
			}
		}
	}

	struct FHeatScale
	{
		int Family = 0; // Weapons sharing a number count together. Zero is no penalty.
		int From = 0;
		double Penalty = 0.;
		EClassicVolley ClassicVolley = EClassicVolley::Unrestricted;
		double ReferenceHeat = 0.; // 2017 base heat used by the classic excess-volley calculation.
	};

	struct FWeaponDefinition
	{
		const char* Id = "";   // Stable key. It does not change once anything is saved against it.
		const char* Name = ""; // As the cockpit shows it.
		EFaction Faction = EFaction::Any;
		EMount Mount = EMount::Energy;
		EDelivery Delivery = EDelivery::Beam;

		double Damage = 0.;   // One full burn, round, pellet or missile.
		double Heat = 0.;     // For one pull of the trigger.
		double Cooldown = 0.; // After the burn or the last shell or volley.
		FRangeCurve Range{};

		double Tons = 0.;
		int Slots = 0;
		double Health = 0.;
		double Impulse = 0.;       // How hard one hit shakes the cockpit it lands on.
		const char* Ammo = "";     // Empty needs none.
		int AmmoPerShot = 0;
		FHeatScale HeatScale{};
		double ExplodeChance = 0.; // When the weapon itself is destroyed,
		double ExplodeDamage = 0.; // dealt to the section that held it.

		FBeam Beam{};
		FStream Stream{};
		FProjectile Projectile{};
		FMissile Missile{};
		FWeaponLook Look{};
		int ClientItemId = 0;

		template<int ItemId>
		constexpr FWeaponDefinition From2017() const
		{
			const auto& Source = Client2017::Item<ItemId>();
			FWeaponDefinition W = *this;
			W.ClientItemId = ItemId;
			W.Faction = Source.Faction;
			W.Range = Source.Range;
			W.Tons = Source.Tons;
			W.Slots = Source.Slots;
			W.Health = Source.Health;
			W.HeatScale = {Source.Penalty.Family, Source.Penalty.From, Source.Penalty.Multiplier,
				Client2017::ClassicVolley(ItemId), Source.Heat};
			return W;
		}

        constexpr FWeaponDefinition WithArtemis() const
        {
            auto W = *this;
            W.Missile.DirectSpreadDegrees *= .7;
            W.Tons += 1.;
            ++W.Slots;
            return W;
        }
        constexpr bool IsTAG() const { return ClientItemId == 1037 || ClientItemId == 1236; }
        constexpr bool IsNARC() const { return ClientItemId == 1029 || ClientItemId == 1235; }
		constexpr bool IsPPC() const { return HeatScale.ClassicVolley == EClassicVolley::PPC; }

		// Everything one pull of the trigger can deliver at full damage.
		constexpr double DamagePerPull() const
		{
			switch (Delivery)
			{
				case EDelivery::Projectile: return Damage * Projectile.Shells * Projectile.Pellets;
				case EDelivery::Missile: return Damage * Missile.Salvo;
				default: return Damage;
			}
		}

		// From one pull to the next the weapon will accept.
		constexpr double CycleSeconds() const
		{
			switch (Delivery)
			{
				case EDelivery::Beam: return Beam.Burn + Cooldown;
				case EDelivery::Stream: return Stream.RoundsPerSecond > 0. ? 1. / Stream.RoundsPerSecond : 0.;
				case EDelivery::Projectile: return Projectile.Charge + (Projectile.Shells - 1) * Projectile.ShellDelay + Cooldown;
				case EDelivery::Missile:
					return Missile.VolleySize > 0 ?
						((Missile.Salvo + Missile.VolleySize - 1) / Missile.VolleySize - 1) * Missile.VolleyDelay + Cooldown : Cooldown;
			}
			return Cooldown;
		}

		constexpr FWeaponDefinition Weighs(double InTons, int InSlots, double InHealth) const
		{
			FWeaponDefinition W = *this;
			W.Tons = InTons;
			W.Slots = InSlots;
			W.Health = InHealth;
			return W;
		}
		constexpr FWeaponDefinition Of(EFaction InFaction) const { FWeaponDefinition W = *this; W.Faction = InFaction; return W; }
		constexpr FWeaponDefinition Shoves(double InImpulse) const { FWeaponDefinition W = *this; W.Impulse = InImpulse; return W; }
		constexpr FWeaponDefinition Feeds(const char* InAmmo, int PerShot) const
		{
			FWeaponDefinition W = *this;
			W.Ammo = InAmmo;
			W.AmmoPerShot = PerShot;
			return W;
		}
		constexpr FWeaponDefinition Stacks(int Family, int From, double Penalty,
			EClassicVolley Volley = EClassicVolley::Unrestricted) const
		{
			FWeaponDefinition W = *this;
			W.HeatScale = {Family, From, Penalty, Volley, Heat};
			return W;
		}
		constexpr FWeaponDefinition Explodes(double Chance, double InDamage) const
		{
			FWeaponDefinition W = *this;
			W.ExplodeChance = Chance;
			W.ExplodeDamage = InDamage;
			return W;
		}
		constexpr FWeaponDefinition Looks(const FWeaponLook& InLook) const { FWeaponDefinition W = *this; W.Look = InLook; return W; }
	};

	constexpr FWeaponDefinition Define(const char* Id, const char* Name, EMount Mount, EDelivery Delivery,
		double Damage, double Heat, double Cooldown, const FRangeCurve& Range)
	{
		FWeaponDefinition W;
		W.Id = Id;
		W.Name = Name;
		W.Mount = Mount;
		W.Delivery = Delivery;
		W.Damage = Damage;
		W.Heat = Heat;
		W.Cooldown = Cooldown;
		W.Range = Range;
		return W;
	}

	// A beam of any kind. A pulse laser is a short burn with a pulsing look.
	constexpr FWeaponDefinition Laser(const char* Id, const char* Name, double Damage, double Heat, double Cooldown,
		double Burn, const FRangeCurve& Range = {})
	{
		FWeaponDefinition W = Define(Id, Name, EMount::Energy, EDelivery::Beam, Damage, Heat, Cooldown, Range);
		W.Beam.Burn = Burn;
		return W;
	}

	// Machine guns and anything else that fires for as long as it is held.
	constexpr FWeaponDefinition Repeater(const char* Id, const char* Name, EMount Mount, double Damage, double Heat,
		double RoundsPerSecond, double SpreadDegrees, const FRangeCurve& Range = {})
	{
		FWeaponDefinition W = Define(Id, Name, Mount, EDelivery::Stream, Damage, Heat, 0., Range);
		W.Stream = {RoundsPerSecond, SpreadDegrees};
		return W;
	}

	// Autocannons, Gauss rifles and PPCs: whatever throws something that takes time to arrive.
	constexpr FWeaponDefinition Cannon(const char* Id, const char* Name, EMount Mount, double Damage, double Heat,
		double Cooldown, const FProjectile& Round, const FRangeCurve& Range = {})
	{
		FWeaponDefinition W = Define(Id, Name, Mount, EDelivery::Projectile, Damage, Heat, Cooldown, Range);
		W.Projectile = Round;
		return W;
	}

	constexpr FWeaponDefinition Launcher(const char* Id, const char* Name, double Damage, double Heat, double Cooldown,
		const FMissile& Salvo, const FRangeCurve& Range = {})
	{
		FWeaponDefinition W = Define(Id, Name, EMount::Missile, EDelivery::Missile, Damage, Heat, Cooldown, Range);
		W.Missile = Salvo;
		return W;
	}

	// --- Installation -----------------------------------------------------

	enum class EStat { Heat, Cooldown, Range, Velocity, Spread, Duration };
	enum class EApplies { All, Energy, Ballistic, Missile };

	// One thing a pilot skill or a piece of equipment adds: +0.15 is fifteen percent more, -0.05 five percent less.
	struct FBonus
	{
		EApplies To;
		EStat Stat;
		double Amount;
	};

	constexpr bool Covers(EApplies To, EMount Mount)
	{
		return To == EApplies::All || (To == EApplies::Energy && Mount == EMount::Energy) ||
			(To == EApplies::Ballistic && Mount == EMount::Ballistic) || (To == EApplies::Missile && Mount == EMount::Missile);
	}

	// Bonuses to one figure add together before they multiply it, as the live game stacks them.
	template <std::size_t Count>
	constexpr double BonusFactor(const std::array<FBonus, Count>& Bonuses, EMount Mount, EStat Stat)
	{
		double Sum = 0.;
		for (const FBonus& Bonus : Bonuses)
			if (Bonus.Stat == Stat && Covers(Bonus.To, Mount)) Sum += Bonus.Amount;
		return 1. + Sum;
	}

	// The weapon as it performs once fitted. A stream's rate of fire is its own and takes no cooldown bonus.
	template <std::size_t Count>
	constexpr FWeaponDefinition Install(const FWeaponDefinition& Base, const std::array<FBonus, Count>& Bonuses)
	{
		FWeaponDefinition W = Base;
		const double Velocity = BonusFactor(Bonuses, W.Mount, EStat::Velocity);
		const double Spread = BonusFactor(Bonuses, W.Mount, EStat::Spread);
		W.Heat *= BonusFactor(Bonuses, W.Mount, EStat::Heat);
		W.Cooldown *= BonusFactor(Bonuses, W.Mount, EStat::Cooldown);
		W.Range = W.Range.Scaled(BonusFactor(Bonuses, W.Mount, EStat::Range));
		W.Beam.Burn *= BonusFactor(Bonuses, W.Mount, EStat::Duration);
		W.Stream.SpreadDegrees *= Spread;
		W.Projectile.MetersPerSecond *= Velocity;
		W.Projectile.SpreadDegrees *= Spread;
		W.Missile.MetersPerSecond *= Velocity;
		W.Missile.SpreadDegrees *= Spread;
		W.Missile.DirectSpreadDegrees *= Spread;
		return W;
	}

	// --- Catalogue --------------------------------------------------------
	// From2017 supplies range, fit cost and classic heat scale from the archived client. Other discharge and
	// presentation values retain the established playtest tuning. Save IDs and the positions below are stable.

	// The stock Timber Wolf Prime's five, in the order TimberWolf::EWeapon numbers them.
	inline constexpr FWeaponDefinition ERLargeLaser =
		Laser("ERLargeLaser", "ER LARGE", 11., 9.5, 4.25, 1.25)
			.From2017<1213>()
			.Looks(Glowing({.12f, .65f, 4.0f}, 4.5).Model("SM_ERLargeLaser").Sounds("LaserBurn", "LaserBurnRight").Marks(11., 7., {3.2f, 5.0f, 8.0f}));

	inline constexpr FWeaponDefinition ERMediumLaser =
		Laser("ERMediumLaser", "ER MED", 6., 4.8, 4.0, 1.05)
			.From2017<1212>()
			.Looks(Glowing({.06f, 2.4f, .26f}, 2.8).Model("SM_ERMediumLaser").Sounds("ERMediumBurn", "ERMediumBurnRight").Marks(8.5, 6., {2.6f, 6.0f, 3.1f}));

	inline constexpr FWeaponDefinition MediumPulseLaser =
		Laser("MediumPulseLaser", "MED PULSE", 7., 3.7, 3.0, .8)
			.From2017<1215>()
			.Looks(Glowing({.44f, 2.7f, .10f}, 3.2).Model("SM_MediumPulseLaser").Pulses(3.9, .262, .112).Sounds("PulseFire").Marks(10.5, 5., {5.0f, 6.8f, 2.4f}));

	inline constexpr FWeaponDefinition MachineGun =
		Repeater("MachineGun", "MG", EMount::Ballistic, .1, 0., 10., .84)
			.From2017<1209>().Shoves(.001).Feeds("MachineGunAmmo", 1)
			.Looks(Glowing({3.3f, 1.1f, .19f}).Model("SM_MachineGun").Sounds("MGTick").Marks(4.8, 3.6, {4.4f, 2.0f, .42f}));

	// The Inner Sphere gun: the same stream and feed at twice the weight, in the 0.6-degree cone both clients give it.
	// It has no voice or tracer of its own and borrows the Clan gun's.
	inline constexpr FWeaponDefinition ISMachineGun =
		Repeater("ISMachineGun", "IS MG", EMount::Ballistic, .1, 0., 10., .6)
			.From2017<1024>().Shoves(.001).Feeds("MachineGunAmmo", 1).Looks(MachineGun.Look);

	// The range flies a direct salvo 40% faster than one sent over cover. That figure is this project's reading.
	inline constexpr FWeaponDefinition LRM20 =
		Launcher("LRM20", "LRM 20", 1., 6., 4.6, Rack(20, 2, .05, 175.).Guided(2.).Spreads(6.95, 5.05).Direct(1.4))
			.From2017<1221>().Shoves(.08).Feeds("LRMAmmo", 20)
			.Looks(FWeaponLook{}.Model("SM_LRM20").Sounds("RackLaunch").Contacts("LRMArmor", "LRMTerrain").Marks(30., 6.2, {6.3f, 2.2f, .38f}));

	// The Piranha's center laser uses the authored small-laser report and the projected ER medium housing on refits.
	inline constexpr FWeaponDefinition ERSmallLaser =
		Laser("ERSmallLaser", "ER SMALL", 5., 3., 3.2, .9).From2017<1211>()
			.Looks(ERMediumLaser.Look.Sounds("ISSmallBurn", "ISSmallBurnRight"));

	inline constexpr FWeaponDefinition HeavyMediumLaser =
		Laser("HeavyMediumLaser", "HVY MED", 10., 8., 4.2, 1.25).From2017<1247>().Looks(ERMediumLaser.Look);

	// The Clan rifle keeps the original stable ID. The Victor uses the separate Inner Sphere installation below.
	inline constexpr FWeaponDefinition GaussRifle =
		Cannon("GaussRifle", "GAUSS", EMount::Ballistic, 15., 1., 5., Shell(2000.).Charges(.75, 2.))
			.From2017<1208>().Shoves(.05).Feeds("ClanGaussAmmo", 1).Explodes(1., 20.)
			.Looks(Glowing({.28f, 2.6f, 4.8f}, 9.).Model("SM_GaussRifle").Sounds("GaussFire")
				.Charging("GaussCharge", "GaussHold", "GaussFizzle").Contacts("GaussArmor", "GaussTerrain")
				.Marks(19., 5.4, {5.8f, 3.0f, 1.4f}));

	// The standard Inner Sphere PPC delivers no damage below its 90 m arming distance.
	inline constexpr FWeaponDefinition PPC =
		Cannon("PPC", "PPC", EMount::Energy, 10., 7., 4., Shell(1400.))
			.From2017<1009>().Shoves(.03)
			.Looks(Glowing({.25f, .8f, 4.f}, 16.).Sounds("PPCFire").Contacts("PPCArmor", "PPCTerrain").Marks(18., 4., {.35f, 2.f, 6.f}));

	// Inner Sphere ER PPC from client 1.4.343.0. Its projectile deals full damage at close range.
	inline constexpr FWeaponDefinition ISERPPC =
		Cannon("ISERPPC", "IS ER PPC", EMount::Energy, 10., 12., 4., Shell(2400.))
			.From2017<1006>().Shoves(.03).Looks(PPC.Look);

    inline constexpr auto ERPPC =
        Cannon("ERPPC", "ER PPC", EMount::Energy, 10, 13.5, 5, Shell(1650.).Splashes(.25))
            .From2017<1217>().Shoves(.03).Looks(PPC.Look);

    inline constexpr auto LightPPC =
        Cannon("LightPPC", "LIGHT PPC", EMount::Energy, 5.5, 4.5, 3, Shell(1400.))
            .From2017<1047>().Shoves(.03).Looks(PPC.Look);

    inline constexpr auto HeavyPPC =
        Cannon("HeavyPPC", "HEAVY PPC", EMount::Energy, 15, 13, 5, Shell(1400.))
            .From2017<1048>().Shoves(.03).Looks(PPC.Look);

    inline constexpr auto SnubPPC =
        Cannon("SnubPPC", "SNUB PPC", EMount::Energy, 10, 8, 4, Shell(1200.).Splashes(.25))
            .From2017<1049>().Shoves(.03).Looks(PPC.Look);

	// The Inner Sphere's lasers: lighter hitting, cooler and quicker than the Clans', with less reach.
	// The ER pair has no authored voices; each burns with its standard counterpart's sound and the Clan ER beam.
	inline constexpr FWeaponDefinition ISERLargeLaser =
		Laser("ISERLargeLaser", "IS ER LARGE", 9., 7., 4., 1.)
			.From2017<1005>().Looks(ERLargeLaser.Look.Sounds("ISLargeBurn", "ISLargeBurnRight"));

	inline constexpr FWeaponDefinition ISERMediumLaser =
		Laser("ISERMediumLaser", "IS ER MED", 5., 3.8, 3.6, .9)
			.From2017<1046>().Looks(ERMediumLaser.Look.Sounds("ISMediumBurn", "ISMediumBurnRight"));

	inline constexpr FWeaponDefinition ISMediumPulseLaser =
		Laser("ISMediumPulseLaser", "IS MED PULSE", 6., 3.4, 2.8, .6)
			.From2017<1011>()
			.Looks(MediumPulseLaser.Look.Sounds("ISPulseFire"));

	inline constexpr FWeaponDefinition ISERSmallLaser =
		Laser("ISERSmallLaser", "IS ER SMALL", 3.75, 1.6, 2.5, .75)
			.From2017<1045>().Looks(ERSmallLaser.Look);

	inline constexpr FWeaponDefinition ISLargeLaser =
		Laser("ISLargeLaser", "IS LARGE", 9., 5.9, 3.5, 1.)
			.From2017<1008>().Looks(ERLargeLaser.Look.Sounds("ISLargeBurn", "ISLargeBurnRight"));

	inline constexpr FWeaponDefinition ISMediumLaser =
		Laser("ISMediumLaser", "IS MED", 5., 3., 3., .9)
			.From2017<1001>().Looks(ERMediumLaser.Look.Sounds("ISMediumBurn", "ISMediumBurnRight"));

    inline constexpr FWeaponDefinition ISSmallLaser = []
    {
        constexpr auto& Item = Client2017::Item<1003>();
        return Laser("ISSmallLaser", "IS SMALL", Item.Damage, Item.Heat, Item.Cooldown, Item.Duration)
            .From2017<1003>().Looks(Glowing({3.5f, .16f, .06f}, 2.1).Model("SM_ERMediumLaser")
                .Sounds("ISSmallBurn", "ISSmallBurnRight").Marks(6.5, 4.5, {4.6f, 1.3f, .35f}));
    }();

	inline constexpr FWeaponDefinition ISGaussRifle =
		Cannon("ISGaussRifle", "IS GAUSS", EMount::Ballistic, 15., 1., 4., Shell(2200.).Charges(.75, 2.))
			.From2017<1021>().Shoves(.05).Feeds("GaussAmmo", 1)
			.Explodes(.9, 20.).Looks(GaussRifle.Look);

	inline constexpr FWeaponDefinition ISSRM6 =
		Launcher("ISSRM6", "SRM 6", 2.15, 3.4, 3.75, Rack(6, 6, 0., 400.).Spreads(4.25, 4.25))
			.From2017<1031>().Shoves(.11).Feeds("SRMAmmo", 6)
			.Looks(LRM20.Look);

    template<int Id>
    constexpr FWeaponDefinition ArchivedPulse(const char* Key, const char* Name, const char* Sound, FTint Glow)
    {
        constexpr auto Ref = Client2017::Item<Id>();
        return Laser(Key, Name, Ref.Damage, Ref.Heat, Ref.Cooldown, Ref.Duration).template From2017<Id>()
            .Looks(Glowing(Glow, 3.75).Sounds(Sound));
    }
    inline constexpr auto LargePulseIS = ArchivedPulse<1010>("LargePulseLaser", "IS LARGE PULSE", "ISLargePulseFire", {.044552624f, .14198029f, 1.f});
    inline constexpr auto LargePulseClan = ArchivedPulse<1216>("ClanLargePulseLaser", "CLAN LARGE PULSE", "ClanLargePulseFire", {.044552624f, .80455911f, 1.f});

	inline constexpr FWeaponDefinition AutoCannon5 = []
	{
		constexpr auto& Ref = Client2017::Item<1019>();
		return Cannon("AutoCannon5", "AC/5", EMount::Ballistic, Ref.Damage, Ref.Heat, Ref.Cooldown, Shell(Ref.Speed).Falls())
			.From2017<1019>().Shoves(.04).Feeds("AC5Ammo", 1)
			.Looks(Glowing({5.6f, 2.3f, .45f}, 12.7).Model("SM_AutoCannon").Sounds("AC5Fire")
				.Contacts("AC5Armor", "AC5Terrain").Marks(15.5, 4.6, {5.2f, 2.3f, .72f}));
	}();

	inline constexpr FWeaponDefinition ISLRM10 =
        Launcher("ISLRM10", "LRM 10", 1., 4., 3.7, Rack(10, 10, .5, 160.).Guided(2.).Spreads(4.2, 4.2).Direct(1.4))
            .From2017<1027>().Shoves(.08).Feeds("LRMAmmo", 10).Looks(LRM20.Look);

	// Imported from the archived client. The cannon takes the client's impulse as the AC/5 does; the rack keeps the LRM
	// family's established impulse and direct-fire reading. Each carries its original fitted model.
	inline constexpr FWeaponDefinition AutoCannon10 = []
	{
		constexpr auto& Ref = Client2017::Item<1020>();
		constexpr auto& Import = Client2017::Imported<1020>();
		return Cannon("AutoCannon10", "AC/10", EMount::Ballistic, Ref.Damage, Ref.Heat, Ref.Cooldown, Shell(Ref.Speed).Falls())
			.From2017<1020>().Shoves(Import.Impulse).Feeds(Import.Ammo, Import.AmmoPerShot)
			.Looks(Glowing({6.2f, 2.35f, .45f}, 15.5).ArchivedModel(Import.Mesh).Sounds("AC10Fire").LastRound("AC10LastRound")
				.Contacts("AC10Armor", "AC10Terrain").Marks(17., 7., {5.8f, 2.2f, .45f}));
	}();

	inline constexpr FWeaponDefinition ISLRM15 = []
	{
		constexpr auto& Ref = Client2017::Item<1028>();
		constexpr auto& Import = Client2017::Imported<1028>();
		return Launcher("ISLRM15", "LRM 15", Ref.Damage, Ref.Heat, Ref.Cooldown,
				Rack(Ref.NumFiring, Ref.NumFiring, Import.VolleyDelay, Ref.Speed).Guided(Import.Tracking)
					.Spreads(Import.Spread, Import.Spread).Direct(ISLRM10.Missile.DirectSpeedScale))
			.From2017<1028>().Shoves(ISLRM10.Impulse).Feeds(Import.Ammo, Import.AmmoPerShot)
			.Looks(LRM20.Look.ArchivedModel(Import.Mesh));
	}();

    // New stock-port weapons use client 1.4.343.0 ballistics. The 2017 item supplies the
    // shared fitting ID and classic heat-family convention used by the rest of the arsenal.
    inline constexpr FWeaponDefinition AutoCannon20 = []
    {
        auto Weapon = Cannon("AutoCannon20", "AC/20", EMount::Ballistic, 20., 5., 3.75, Shell(1100.).Falls())
            .From2017<1000>().Shoves(.13).Feeds("AC20Ammo", 1).Looks(AutoCannon5.Look.Sounds("AC10Fire")
                .LastRound("AC10LastRound").Contacts("AC10Armor", "AC10Terrain"));
        Weapon.Range = Reach(300., 600.);
        Weapon.Health = 30.;
        return Weapon;
    }();

    inline constexpr FWeaponDefinition ISSRM4 =
        Launcher("ISSRM4", "SRM 4", 2.15, 2.7, 3., Rack(4, 4, 0., 400.).Spreads(3.75, 3.75))
            .From2017<1004>().Shoves(.11).Feeds("SRMAmmo", 4).Looks(ISSRM6.Look);

    // Inner Sphere donor items from client 1.4.343.0. Both retain the October range curves.
    inline constexpr FWeaponDefinition ISLB10X = []
    {
        auto W = Cannon("ISLB10X", "LB 10-X", EMount::Ballistic, 1., 1., 2., Shell(1500.).Falls().Scatters(10, .9))
            .From2017<1023>().Shoves(.04).Feeds("LB10-XACAmmo", 1).Looks(AutoCannon10.Look);
        W.Health = 16.;
        return W;
    }();
    inline constexpr FWeaponDefinition ISUltraAC5 = []
    {
        auto W = Cannon("ISUltraAC5", "UAC/5", EMount::Ballistic, 5., 1.5, 1.5, Shell(1500.).Falls().DoubleTaps(.14, 4.5))
            .From2017<1025>().Shoves(.04).Feeds("UltraAC5Ammo", 1).Looks(AutoCannon5.Look);
        W.Health = 14.;
        W.Projectile.ShellDelay = .11;
        return W;
    }();
    // Additional October stock families. Firing values follow client 1.4.343.0.
    inline constexpr auto ISSmallPulse = Laser("ISSmallPulse", "IS SML PULSE", 4, 1.25, 2, 0.5)
        .From2017<1012>().Looks(ISMediumPulseLaser.Look);

    inline constexpr auto ClanSmallPulse = Laser("ClanSmallPulse", "CL SML PULSE", 5, 2.2, 2.4, 0.6)
        .From2017<1214>().Looks(MediumPulseLaser.Look);

    inline constexpr auto ClanERMicro = Laser("ClanERMicro", "ER MICRO", 2.4, 1.15, 2.25, 0.75)
        .From2017<1244>().Looks(ERSmallLaser.Look);

    inline constexpr auto ClanHeavySmall = Laser("ClanHeavySmall", "HVY SMALL", 6.5, 3.75, 3.2, 0.9)
        .From2017<1246>().Looks(ERSmallLaser.Look);

    inline constexpr auto ClanHeavyLarge = Laser("ClanHeavyLarge", "HVY LARGE", 18, 14.5, 5.5, 1.45)
        .From2017<1248>().Looks(ERLargeLaser.Look);

    inline constexpr auto ISLRM20 = Launcher("ISLRM20", "LRM 20", 1, 5.4, 4.3,
        Rack(20, 20, 0, 175).Guided(2).Spreads(6.55, 4.7).Direct(1.4))
        .From2017<1002>().Shoves(0.15).Feeds("LRMAmmo", 20).Looks(LRM20.Look);

    inline constexpr auto ISLRM5 = Launcher("ISLRM5", "LRM 5", 1, 2.2, 3.25,
        Rack(5, 5, 0, 175).Guided(2).Spreads(5.4, 3.7).Direct(1.4))
        .From2017<1026>().Shoves(0.15).Feeds("LRMAmmo", 5).Looks(LRM20.Look);

    inline constexpr auto ISSRM2 = Launcher("ISSRM2", "SRM 2", 2.15, 1.45, 2,
        Rack(2, 2, 0, 400).Spreads(2.5, 2.5))
        .From2017<1030>().Shoves(0.11).Feeds("SRMAmmo", 2).Looks(ISSRM6.Look);

    inline constexpr auto ClanLRM5 = Launcher("ClanLRM5", "CL LRM 5", 1, 2.1, 3.5,
        Rack(5, 2, 0.05, 175).Guided(2).Spreads(5.8, 4.05).Direct(1.4))
        .From2017<1218>().Shoves(0.08).Feeds("LRMAmmo", 5).Looks(LRM20.Look);

    inline constexpr auto ClanLRM10 = Launcher("ClanLRM10", "CL LRM 10", 1, 4, 4,
        Rack(10, 2, 0.05, 175).Guided(2).Spreads(5.8, 4.05).Direct(1.4))
        .From2017<1219>().Shoves(0.08).Feeds("LRMAmmo", 10).Looks(LRM20.Look);

    inline constexpr auto ClanLRM15 = Launcher("ClanLRM15", "CL LRM 15", 1, 5, 4.3,
        Rack(15, 2, 0.05, 175).Guided(2).Spreads(6.95, 5.05).Direct(1.4))
        .From2017<1220>().Shoves(0.08).Feeds("LRMAmmo", 15).Looks(LRM20.Look);

    inline constexpr auto ClanSRM2 = Launcher("ClanSRM2", "CL SRM 2", 2, 1.45, 2,
        Rack(2, 2, 0, 400).Spreads(3, 3))
        .From2017<1226>().Shoves(0.11).Feeds("SRMAmmo", 2).Looks(ISSRM6.Look);

    inline constexpr auto ClanSRM4 = Launcher("ClanSRM4", "CL SRM 4", 2, 2.7, 3,
        Rack(4, 4, 0, 400).Spreads(4.25, 4.25))
        .From2017<1227>().Shoves(0.11).Feeds("SRMAmmo", 4).Looks(ISSRM6.Look);

    inline constexpr auto ClanSRM6 = Launcher("ClanSRM6", "CL SRM 6", 2, 3.4, 3.75,
        Rack(6, 6, 0, 400).Spreads(4.5, 4.5))
        .From2017<1228>().Shoves(0.11).Feeds("SRMAmmo", 6).Looks(ISSRM6.Look);

    inline constexpr auto AutoCannon2 =
        Cannon("AutoCannon2", "AC/2", EMount::Ballistic, 2., .5, .7, Shell(2200.).Falls())
            .From2017<1018>().Shoves(.0375).Feeds("AC2Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto StreakSRM2 =
        Launcher("StreakSRM2", "SSRM 2", 2, 1.4, 1.75, Rack(2, 2, .25, 280).Guided(100, true))
            .From2017<1032>().Shoves(.04).Feeds("StreakSRMAmmo", 2).Looks(ISSRM6.Look);

    inline constexpr auto StreakSRM4 =
        Launcher("StreakSRM4", "SSRM 4", 2, 2.8, 2.85, Rack(4, 4, .25, 280).Guided(100, true))
            .From2017<1062>().Shoves(.04).Feeds("StreakSRMAmmo", 4).Looks(ISSRM6.Look);

    inline constexpr auto StreakSRM6 =
        Launcher("StreakSRM6", "SSRM 6", 2, 3.5, 3.75, Rack(6, 6, .25, 280).Guided(100, true))
            .From2017<1063>().Shoves(.04).Feeds("StreakSRMAmmo", 6).Looks(ISSRM6.Look);

    inline constexpr auto ClanStreakSRM2 =
        Launcher("ClanStreakSRM2", "C-SSRM 2", 1.7, 1.4, 2.0, Rack(2, 2, .25, 260).Guided(92, true))
            .From2017<1232>().Shoves(.04).Feeds("ClanStreakSRMAmmo", 2).Looks(ISSRM6.Look);

    inline constexpr auto ClanStreakSRM4 =
        Launcher("ClanStreakSRM4", "C-SSRM 4", 1.7, 2.7, 2.9, Rack(4, 4, .25, 260).Guided(92, true))
            .From2017<1233>().Shoves(.04).Feeds("ClanStreakSRMAmmo", 4).Looks(ISSRM6.Look);

    inline constexpr auto ClanStreakSRM6 =
        Launcher("ClanStreakSRM6", "C-SSRM 6", 1.7, 3.5, 3.8, Rack(6, 6, .25, 260).Guided(92, true))
            .From2017<1234>().Shoves(.04).Feeds("ClanStreakSRMAmmo", 6).Looks(ISSRM6.Look);

    inline constexpr auto ISUltraAC2 =
        Cannon("ISUltraAC2", "UAC/2", EMount::Ballistic, 2, 0.7, 0.7,
            Shell(1800).Falls().Burst(1, .11).DoubleTaps(0.14, 2.5))
            .From2017<1053>().Shoves(0.04).Feeds("UltraAC2Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto ISUltraAC10 =
        Cannon("ISUltraAC10", "UAC/10", EMount::Ballistic, 5, 3, 2.5,
            Shell(1300).Falls().Burst(2, .11).DoubleTaps(0.15, 5.0))
            .From2017<1054>().Shoves(0.04).Feeds("UltraAC10Ammo", 1).Looks(AutoCannon20.Look);

    inline constexpr auto ISUltraAC20 =
        Cannon("ISUltraAC20", "UAC/20", EMount::Ballistic, 6.6666, 6.0, 4.0,
            Shell(1100).Falls().Burst(3, .11).DoubleTaps(0.14, 4.0))
            .From2017<1055>().Shoves(0.04).Feeds("UltraAC20Ammo", 1).Looks(AutoCannon20.Look);

    inline constexpr auto ClanUltraAC2 =
        Cannon("ClanUltraAC2", "C-UAC/2", EMount::Ballistic, 2, 0.7, 0.7,
            Shell(1800).Falls().Burst(1, .11).DoubleTaps(0.16, 2.75))
            .From2017<1204>().Shoves(0.03).Feeds("ClanUltraAC2Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto ClanUltraAC5 =
        Cannon("ClanUltraAC5", "C-UAC/5", EMount::Ballistic, 2.5, 1.5, 1.5,
            Shell(1500).Falls().Burst(2, .11).DoubleTaps(0.16, 4.5))
            .From2017<1205>().Shoves(0.033).Feeds("ClanUltraAC5Ammo", 1).Looks(AutoCannon5.Look);

    inline constexpr auto UltraAutoCannon10 =
        Cannon("UltraAutoCannon10", "C-UAC/10", EMount::Ballistic, 3.3334, 3, 2.5,
            Shell(1300).Falls().Burst(3, .11).DoubleTaps(0.17, 5.0))
            .From2017<1206>().Shoves(0.04).Feeds("ClanUltraAC10Ammo", 1).Looks(AutoCannon20.Look);

    inline constexpr auto ClanUltraAC20 =
        Cannon("ClanUltraAC20", "C-UAC/20", EMount::Ballistic, 5, 5, 4.0,
            Shell(1100).Falls().Burst(4, .11).DoubleTaps(0.16, 4.0))
            .From2017<1207>().Shoves(0.09).Feeds("ClanUltraAC20Ammo", 1).Looks(AutoCannon20.Look);

#include "OctoberStockWeapons.inl"
    inline constexpr const auto& LBXAutoCannon10 = ClanLBXAutoCannon10;

    inline constexpr std::array<FWeaponDefinition, 92> Catalogue = {{
		ERLargeLaser, ERMediumLaser, MediumPulseLaser, MachineGun, LRM20,
		ERSmallLaser, HeavyMediumLaser, UltraAutoCannon10, GaussRifle, ERPPC, PPC,
		ISERLargeLaser, ISERMediumLaser, ISMediumPulseLaser, ISERSmallLaser,
		ISLargeLaser, ISMediumLaser, ISGaussRifle, ISSRM6, LargePulseIS, LargePulseClan, AutoCannon5, ISLRM10,
		AutoCannon10, ISLRM15, ISSmallLaser, AutoCannon20, ISSRM4, ISMachineGun, ISERPPC, ISLB10X, ISUltraAC5,
        ISSmallPulse, ClanSmallPulse, ClanERMicro, ClanHeavySmall, ClanHeavyLarge, ISLRM20, ISLRM5, ISSRM2, ClanLRM5, ClanLRM10, ClanLRM15, ClanSRM2, ClanSRM4, ClanSRM6, LightPPC, HeavyPPC, SnubPPC, AutoCannon2,
        StreakSRM2, StreakSRM4, StreakSRM6, ClanStreakSRM2, ClanStreakSRM4, ClanStreakSRM6,
        ISUltraAC2, ISUltraAC10, ISUltraAC20, ClanUltraAC2, ClanUltraAC5, ClanUltraAC20,
        NarcBeacon, TAG, SRM4Artemis, SRM6Artemis,
        LRM5Artemis, LRM10Artemis, LRM15Artemis, LRM20Artemis,
        LBXAutoCannon2, RotaryAutoCannon2, RotaryAutoCannon5, HeavyMachineGun,
        MRM40, ClanLBXAutoCannon2, ClanLBXAutoCannon5, ClanLBXAutoCannon10,
        ClanLBXAutoCannon20, ClanLRM5Artemis, ClanLRM10Artemis, ClanLRM15Artemis,
        ClanLRM20Artemis, ClanSRM4Artemis, ClanSRM6Artemis, ClanNarcBeacon,
        ClanTAG, ClanLightMachineGun, ClanHeavyMachineGun, ClanATM6,
        ClanATM9, ClanATM12,
	}};

	constexpr bool SameId(const char* A, const char* B)
	{
		while (*A != '\0' && *A == *B)
		{
			++A;
			++B;
		}
		return *A == *B;
	}

	// Null when the catalogue has no weapon of that Id.
	constexpr const FWeaponDefinition* Find(const char* Id)
	{
		for (const FWeaponDefinition& Weapon : Catalogue)
			if (SameId(Weapon.Id, Id)) return &Weapon;
		return nullptr;
	}
}
