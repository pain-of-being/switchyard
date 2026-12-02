// v2 motor tactics. Included inside FCanyonArenaSim (CanyonTacticalGym.h), just before TranslateTacticalAction, and run only for a
// team whose TacticsV2 switch is on. They refine HOW a pilot's tactical request is carried out; WHAT to do stays the pilot's choice:
//
//   jink     a strafe request of JinkMinStrafe or more, while engaged, alternates direction on the motor's own timer, so a pilot
//            (scripted or learned) only has to ask for it. v1 timed the same alternation from the match clock inside the teacher,
//            which a cockpit observation cannot see.
//   cover    a pilot that holds fire to cool (FireChoice 0), or pokes (FireChoice 3) with nothing ready that reaches its target, and
//            is not pushing forward, backs into the nearest reachable pocket that terrain screens from every enemy it knows of, and
//            waits there. "Knows of" is its own picture only: what it sees, what the team spots, tracks younger than ThreatMemorySec.
//   re-peek  a pilot that advances on a target it cannot see walks back to the spot it last had a shot from, not at the enemy.
//   search   with no track at all, a pilot walks to the freshest last known enemy position it has not yet looked at, then sweeps
//            around the objective.
//   damage   optional (bDamageTargets, bDamageAim): target option 2 and the aimed component follow the damage this pilot can
//            actually deliver and the wear it knows of (SelectDamageTargetV2, DamageAimRegionV2).
//   lanes    a gun whose path from its own muzzle passes a wingman (or where that wingman is about to be) is not started, and a
//            charging Gauss is held rather than released into one (FireEtiquetteV2, after the command layer picks its triggers).
//
// Everything is read through the pilot's own tracks (DelayedEnemyPos, LastEnemySeenTime, the seen and spotted flags) and the terrain
// map, never an unseen enemy's true state. State between ticks lives in FCanyonMech::Tactics.

    struct FTacticsV2Plan
    {
        bool bGoal = false;      // walk (routed) to Goal instead of the target track or the objective
        FVec Goal{};
        bool bNoRegroup = false; // the cover move replaces the contextual regroup for this tick
    };

    struct FDirectFire
    {
        double Loaded = 0.;      // damage of one volley of the grouped, online, loaded direct-fire mounts at that range
        double Ready = 0.;       // the part of it that can start now
        bool bCommitted = false; // a beam or Ultra volley is underway, or a Gauss is charging
    };

    FDirectFire DirectFireAt(const FCanyonMech& Self, double RangeM) const
    {
        FDirectFire Fire;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const std::size_t U = static_cast<std::size_t>(M);
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[U] || !Self.Arsenal.Groups.Members[U]) continue;
            const auto& Cycle = Self.Arsenal.Cycles[U];
            Fire.bCommitted |= Cycle.BurnLeft > 0.02 || Cycle.ChargeStart >= 0.;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Missile.bGuided || Self.Arsenal.Readout(M, true).Ammo == 0) continue;
            const double Damage = WeaponShotDamage(Spec, Def) * TimberWolf::DamageFraction(Spec, RangeM);
            Fire.Loaded += Damage;
            if (Self.Arsenal.CanStart(M, Online, Self.Arsenal.Groups.Members[U])) Fire.Ready += Damage;
            Fire.bCommitted |= Damage > 0. && IsUltraFollowupPending(Self.Arsenal, M, Def.Projectile);
        }
        return Fire;
    }

    // Observable enemy aim point anchored to this pilot's delayed track. Detailed chassis pose
    // offsets require actual personal direct sight; hidden, allied-spotted, or report-only
    // contacts fall back to a simple height estimate derived from this pilot's own eye height.
    FVec ObservableEnemyPoint(const FCanyonMech& Self, const FCanyonMech& Enemy, ERegion Region) const
    {
        const std::size_t T = static_cast<std::size_t>(Enemy.Index);
        if (Self.EnemySeenDirect[T] && Enemy.Alive())
            return Self.DelayedEnemyPos[T] + (Enemy.RegionCenter(Region) - Enemy.Position);
        const double EyeHeight = Self.Eye().Z - Self.Position.Z;
        const double Scale = (Region == ERegion::Cockpit) ? 1.0 : 0.75;
        return Self.DelayedEnemyPos[T] + FVec{0., 0., Scale * EyeHeight};
    }

    bool HasDirectFireLane(const FCanyonMech& Self, const FCanyonMech& Target, bool bKeepCommitted = false) const
    {
        const std::size_t T = static_cast<std::size_t>(Target.Index);
        if (!Self.EnemySeenDirect[T]) return false;
        const double RangeM = Length2D(Self.DelayedEnemyPos[T] - Self.Position) * 0.01;
        const FVec Hull = ObservableEnemyPoint(Self, Target, ERegion::Hull);
        const FVec Head = ObservableEnemyPoint(Self, Target, ERegion::Cockpit);
        const auto Online = Self.OnlineMounts();
        for (int Mount = 0; Mount < Armory::SocketCount; ++Mount)
        {
            const auto W = Self.Arsenal.MountedWeapon(Mount);
            if (!W || !Online[Mount] || !Self.Arsenal.Groups.Members[Mount]) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            if (Def.Missile.bGuided || WeaponShotDamage(Spec, Def) <= 0. || TimberWolf::DamageFraction(Spec, RangeM) <= 0.) continue;
            const auto& Cycle = Self.Arsenal.Cycles[Mount];
            const bool bCommitted = bKeepCommitted && (Cycle.BurnLeft > 0.02 || Cycle.ChargeStart >= 0.);
            if (!bCommitted && !Self.Arsenal.CanStart(Mount, Online, Self.Arsenal.Groups.Members[Mount])) continue;
            if (LiveDirectFireLane ? LiveDirectFireLane(Self.Index, Mount, Target.Index) :
                (Map->HasLineOfSight(Self.MuzzleOrigin(Mount), Hull) ||
                 Map->HasLineOfSight(Self.MuzzleOrigin(Mount), Head))) return true;
        }
        return false;
    }

    int FindVisibleShot(const FCanyonMech& Self) const
    {
        int Best = -1;
        double BestCost = 1.e9;
        const FVec Axis = Direction(Self.LegYaw + Self.TorsoYaw, Self.Pitch);
        for (const auto& Enemy : Mechs)
        {
            if (Enemy.Team == Self.Team || !Enemy.Alive() || !Self.EnemySeenDirect[Enemy.Index] ||
                SimTime - Self.LastEnemySeenTime[Enemy.Index] > 1.) continue;
            const FVec To = Self.DelayedEnemyPos[Enemy.Index] - Self.Position;
            const double Cost = Length2D(To) * 0.01 + 2. * MechBot::AngleBetween(Axis, To);
            if (Cost >= BestCost || !HasDirectFireLane(Self, Enemy)) continue;
            Best = Enemy.Index;
            BestCost = Cost;
        }
        return Best;
    }

    // Seconds until at least Share of that volley can start (0 when it already can; large when it never will).
    double DirectReadyIn(const FCanyonMech& Self, double RangeM, double Share) const
    {
        std::array<std::pair<double, double>, Armory::SocketCount> Guns{};
        int N = 0;
        double Loaded = 0.;
        const auto Online = Self.OnlineMounts();
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const std::size_t U = static_cast<std::size_t>(M);
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[U] || !Self.Arsenal.Groups.Members[U]) continue;
            const auto& Spec = TimberWolf::Weapons[static_cast<std::size_t>(*W)];
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Missile.bGuided || Self.Arsenal.Readout(M, true).Ammo == 0) continue;
            const double Damage = WeaponShotDamage(Spec, Def) * TimberWolf::DamageFraction(Spec, RangeM);
            if (Damage <= 0.) continue;
            Loaded += Damage;
            Guns[static_cast<std::size_t>(N++)] = {Self.Arsenal.CanStart(M, Online, Self.Arsenal.Groups.Members[U]) ?
                0. : std::max(0.05, Self.Arsenal.Cycles[U].ReadyAt - Self.Arsenal.Time), Damage};
        }
        if (Loaded <= 0.) return 1.e9;
        std::sort(Guns.begin(), Guns.begin() + N);
        double Sum = 0.;
        for (int K = 0; K < N; ++K)
        {
            Sum += Guns[static_cast<std::size_t>(K)].second;
            if (Sum >= Share * Loaded) return Guns[static_cast<std::size_t>(K)].first;
        }
        return Guns[static_cast<std::size_t>(N - 1)].first;
    }

    // Where this pilot believes the enemies that can hurt it are looking from: its nearest known tracks, at its own eye height.
    struct FTacticsThreats
    {
        std::array<FVec, 6> Eye{};
        int Count = 0;
    };

    FTacticsThreats KnownThreats(const FCanyonMech& Self) const
    {
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        const double EyeHeight = Self.Eye().Z - Self.Position.Z;
        std::array<std::pair<double, int>, kMaxMechs> Found{};
        int N = 0;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            const std::size_t J = static_cast<std::size_t>(E.Index);
            if (!Self.EnemySeenDirect[J] && !Self.EnemySpottedByAlly[J] && SimTime - Self.LastEnemySeenTime[J] >= D.ThreatMemorySec) continue;
            const double Dist = Length2D(Self.DelayedEnemyPos[J] - Self.Position);
            if (Dist <= D.ThreatRangeCm) Found[static_cast<std::size_t>(N++)] = {Dist, E.Index};
        }
        std::sort(Found.begin(), Found.begin() + N);
        FTacticsThreats Threats;
        for (int K = 0; K < N && Threats.Count < static_cast<int>(Threats.Eye.size()); ++K)
            Threats.Eye[static_cast<std::size_t>(Threats.Count++)] =
                Self.DelayedEnemyPos[static_cast<std::size_t>(Found[static_cast<std::size_t>(K)].second)] + FVec{0., 0., EyeHeight};
        return Threats;
    }

    bool ExposedTo(const FTacticsThreats& Threats, FVec Head) const
    {
        for (int K = 0; K < Threats.Count; ++K)
            if (Map->HasLineOfSight(Threats.Eye[static_cast<std::size_t>(K)], Head)) return true;
        return false;
    }

    // The nearest pocket this pilot can walk straight to where terrain hides its head from every known threat. Rings are tried from
    // the closest out; within a ring, backing straight away from the nearest threat is preferred, then a short walk back to the
    // firing spot.
    bool FindCoverPocket(const FCanyonMech& Self, const FTacticsThreats& Threats, FVec& Out, double MaxReachCm = 1.e9) const
    {
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        const double EyeHeight = Self.Eye().Z - Self.Position.Z;
        const double Away = YawOf(Self.Position - Threats.Eye[0]);
        const bool bPeek = SimTime - Self.Tactics.PeekTime < D.PeekMemorySec;
        for (const double Reach : {1200., 2400., 4000., 6000.})
        {
            if (Reach > D.CoverReachCm || Reach > MaxReachCm) break;
            double BestScore = 1.e18;
            for (int K = 0; K < 12; ++K)
            {
                const double Turn = K <= 6 ? K * 30. : (12 - K) * 30.; // degrees off "straight away", 0..180
                FVec P = Self.Position + Direction(Away + K * 30., 0.) * Reach;
                if (!Map->IsWalkable(P.X, P.Y) || !Map->IsWalkLineClear(Self.Position, P, 230.)) continue;
                P.Z = Map->FloorHeightCm(P.X, P.Y);
                if (ExposedTo(Threats, P + FVec{0., 0., EyeHeight})) continue;
                const double Score = 6. * Turn + (bPeek ? 0.1 * Length2D(P - Self.Tactics.PeekPoint) : 0.);
                if (Score < BestScore)
                {
                    BestScore = Score;
                    Out = P;
                }
            }
            if (BestScore < 1.e17) return true;
        }
        return false;
    }

    // --- Damage-first targeting (doctrine switches bDamageTargets and bDamageAim) -------------------------------------------------
    // The aim is damage delivered. A pilot knows an enemy's component state only from a completed scan of the contact it has
    // selected; on any other enemy it can see no more than a lost arm or side torso. Both rules use exactly that.

    // The live components of Enemy this pilot knows the wear of, most worn first: wear is the share of front armour and structure
    // gone, an arm's scaled by ArmAimWeight. Empty without a completed scan.
    struct FKnownWear
    {
        std::array<std::pair<double, ERegion>, 7> Parts{};
        int Count = 0;
    };

    FKnownWear KnownComponentWear(const FCanyonMech& Self, const FCanyonMech& Enemy) const
    {
        FKnownWear Known;
        if (!HasScannedPaperdoll(Self, Enemy.Index)) return Known;
        const bool bDirect = Self.EnemySeenDirect[static_cast<std::size_t>(Enemy.Index)];
        const double ArmWeight = DoctrineFor(Self.Team).ArmAimWeight;
        for (const ERegion Region : {ERegion::Hull, ERegion::LeftTorso, ERegion::RightTorso, ERegion::LeftLeg, ERegion::RightLeg,
                                     ERegion::LeftArm, ERegion::RightArm})
        {
            if (Enemy.Damage.IsDisabled(Region) ||
                (bDirect && (Enemy.ShedSections & MechChassis::RegionBit(Region)) != 0)) continue;
            double Wear = 1. - ScannedFrontCondition(Enemy, Region);
            if (Region == ERegion::LeftArm || Region == ERegion::RightArm) Wear *= ArmWeight;
            Known.Parts[static_cast<std::size_t>(Known.Count++)] = {Wear, Region};
        }
        std::stable_sort(Known.Parts.begin(), Known.Parts.begin() + Known.Count,
                         [](const auto& A, const auto& B) { return A.first > B.first; });
        return Known;
    }

    bool ComponentOpen(const FCanyonMech& Self, const FCanyonMech& Enemy, ERegion Region) const
    {
        if (!Self.EnemySeenDirect[static_cast<std::size_t>(Enemy.Index)]) return false;
        const FVec Center = Enemy.RegionCenter(Region);
        const FCanyonCockpitView View(Self.LegYaw + Self.TorsoYaw, Self.Pitch);
        if (!View.Contains(Center - Self.Eye())) return false;
        const auto Probe = TraceRange(Self.Eye(), Center, Self.Index);
        return Probe.Mech == Enemy.Index && Probe.Region == Region;
    }

    // Target option 2 under bDamageTargets. Among enemies in this pilot's sights that a loaded weapon reaches, the one its volley
    // is worth most on: the volley's damage at that range, more for the wear it knows of on a component it can actually hit, a
    // share more for the team's focus, and a share more for the contact it already holds (a new contact starts unscanned, so a
    // near-equal one is not worth the switch). With nothing in reach the v1 ordering decides whom to close on.
    // Wear is known only on the held contact, so it keeps a pilot on an enemy it has opened up; it cannot draw it to another.
    // An enemy behind a wingman counts for LaneBlockedShare of its volley (1 = the lane is ignored).
    int SelectDamageTargetV2(const FCanyonMech& Self, int AllyFocus, bool bDirectOnly) const
    {
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        int Best = -1;
        double BestScore = -1.e18;
        for (const auto& E : Mechs)
        {
            if (E.Team == Self.Team) continue;
            const std::size_t J = static_cast<std::size_t>(E.Index);
            const bool bDirect = Self.EnemySeenDirect[J], bSpot = Self.EnemySpottedByAlly[J];
            if (bDirectOnly && !bDirect) continue;
            if (!bDirect && !bSpot && SimTime - Self.LastEnemySeenTime[J] > 12.0) continue;
            const double DistM = Length2D(Self.DelayedEnemyPos[J] - Self.Position) * 0.01;
            const double Volley = bDirect ? DirectFireAt(Self, DistM).Loaded : 0.;
            double Score = -DistM + (bDirect ? 250. : 0.) + (bSpot ? 100. : 0.) + (E.Index == AllyFocus ? 120. : 0.);
            if (Volley > 0.)
            {
                double Wear = (bDirect && E.ShedSections) ? D.ShedWear : 0.;
                const FKnownWear Known = KnownComponentWear(Self, E);
                for (int K = 0; K < Known.Count; ++K)
                {
                    const auto& Part = Known.Parts[static_cast<std::size_t>(K)];
                    if (Part.first <= Wear) break;
                    if (ComponentOpen(Self, E, Part.second)) { Wear = Part.first; break; }
                }
                double Value = Volley * (1. + D.WearBonus * Wear) * (E.Index == AllyFocus ? 1. + D.FocusShare : 1.) *
                               (E.Index == Self.SelectedEnemyIdx ? 1. + D.HoldShare : 1.);
                // A wingman in, or about to cross, the line to this enemy: the lane check holds those guns, so little of the volley
                // would arrive, and what did would risk the wingman.
                if (D.LaneBlockedShare < 1.)
                {
                    const FVec From = Self.Eye();
                    const FVec To = Self.DelayedEnemyPos[J] - From;
                    const double Reach = Length(To);
                    if (Reach > 1. && AllyNearShot(Self, From, To * (1. / Reach), Reach, D.LaneLeadSec, D.LaneTargetRadiusCm))
                        Value *= D.LaneBlockedShare;
                }
                // Equal volleys (several enemies inside every gun's best range) go to the nearer enemy: 1 m counts as 0.01 damage.
                Score = 1.e6 - 0.01 * DistM + Value;
            }
            if (Score > BestScore)
            {
                BestScore = Score;
                Best = E.Index;
            }
        }
        return Best;
    }

    // The component to aim at under bDamageAim: the most worn one a shot can reach, then the next most worn that is open. The
    // pilot's own choice stands when the target is unscanned or nothing on it is worn enough to matter.
    ERegion DamageAimRegionV2(const FCanyonMech& Self, const FCanyonMech& Enemy, ERegion PilotChoice) const
    {
        if (!Self.EnemySeenDirect[static_cast<std::size_t>(Enemy.Index)]) return PilotChoice;
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        const FKnownWear Known = KnownComponentWear(Self, Enemy);
        for (int K = 0; K < Known.Count; ++K)
        {
            const auto& Part = Known.Parts[static_cast<std::size_t>(K)];
            if (Part.first < D.MinAimWear) break;
            if (ComponentOpen(Self, Enemy, Part.second)) return Part.second;
        }
        return PilotChoice;
    }

    // A wingman whose centre is within RadiusCm of the shot's path from this muzzle, now or LeadSec from now at its present speed.
    bool AllyNearShot(const FCanyonMech& Shooter, FVec Muzzle, FVec Axis, double ReachCm, double LeadSec, double RadiusCm) const
    {
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Shooter.Team || Ally.Index == Shooter.Index || !Ally.Alive()) continue;
            const FVec Centre = Ally.RegionCenter(ERegion::Hull);
            const FVec Later = Centre + Direction(Ally.LegYaw, 0.) * (Ally.Speed * LeadSec);
            for (const FVec& P : {Centre, Later})
            {
                const FVec Rel = P - Muzzle;
                const double Along = Dot(Rel, Axis);
                if (Along <= 0. || Along >= ReachCm) continue;
                if (Length(Rel - Axis * Along) < RadiusCm) return true;
            }
        }
        return false;
    }

    // The reticle is at the eye and the shot leaves a mount. A ray parallel to the
    // reticle can miss a friendly arm in the converging lane. Use the estimated
    // range of the visible track and only the positions of living teammates.
    bool FriendlyBodyInLane(const FCanyonMech& Shooter, FVec From, FVec ViewAxis,
                            double TargetCm, double ReachCm, double LeadSec) const
    {
        const FVec Aim = Shooter.Eye() + ViewAxis * TargetCm;
        const FVec Offset = Aim - From;
        const double Range = Length(Offset);
        if (Range < 1.) return false;
        const FVec Axis = Offset * (1. / Range);
        const FVec End = From + Axis * ReachCm;
        for (const auto& Ally : Mechs)
        {
            if (Ally.Team != Shooter.Team || Ally.Index == Shooter.Index || !Ally.Alive()) continue;
            const FVec Travel = Direction(Ally.LegYaw, 0.) * (Ally.Speed * LeadSec);
            const FVec Rel = Ally.RegionCenter(ERegion::Hull) - From;
            const double Nearest = std::clamp(Dot(Rel, Axis), 0., ReachCm);
            if (Length(Rel - Axis * Nearest) > 2200. * Ally.ChassisScale + Length(Travel)) continue;
            for (const double Fraction : {0., 0.5, 1.})
            {
                const FVec Shift = Travel * Fraction;
                FCanyonGeometryHit Hit;
                if (Ally.IntersectBody(From - Shift, End - Shift, Hit)) return true;
            }
        }
        return false;
    }

    // Fire etiquette after the command layer has chosen its triggers. The v1 interlock is a thin ray from the eye along the aim axis;
    // rounds leave from the mount, and a wingman can step into a burn that has already started. Here each mount about to fire is
    // checked along its own muzzle line, with a margin and the wingman's next LaneLeadSec of travel. A blocked gun is not started.
    // A Gauss that is already charging is held instead of released into the wingman (its charge lapses by itself if the lane
    // stays blocked). Guided missiles arc over the lane and are left alone.
    void FireEtiquetteV2(FCanyonMech& Self, MechBot::FCommand& Cmd, int TargetIdx, double Dt) const
    {
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        if (!D.bLaneCheck || TargetIdx < 0) return;
        const double TargetCm = Length(Self.DelayedEnemyPos[static_cast<std::size_t>(TargetIdx)] - Self.Eye());
        const auto Online = Self.OnlineMounts();
        unsigned Withhold = 0, Hold = 0;
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const std::size_t U = static_cast<std::size_t>(M);
            const auto W = Self.Arsenal.MountedWeapon(M);
            const unsigned Group = Self.Arsenal.Groups.Members[U];
            if (!W || !Online[U] || !Group) continue;
            const auto& Def = TimberWolf::WeaponDefinition(*W);
            if (Def.Missile.bGuided) continue;
            const bool bCharging = Def.Projectile.Charge > 0. && Self.Arsenal.Cycles[U].ChargeStart >= 0.;
            if (!bCharging && !((Cmd.Trigger | Cmd.TappedGroups) & Group)) continue;
            const double Reach = std::min(TargetCm + 1500., TimberWolf::Weapons[static_cast<std::size_t>(*W)].MaxMeters * 100.);
            const FVec From = Self.MuzzleOrigin(M), Axis = Self.AimAxisForMount(M);
            if (!AllyNearShot(Self, From, Axis, Reach, D.LaneLeadSec, D.LaneRadiusCm) &&
                !(D.bBodyLane && FriendlyBodyInLane(Self, From, Axis, TargetCm, Reach, D.LaneLeadSec))) continue;
            (bCharging ? Hold : Withhold) |= Group;
            if (bCharging) Cmd.ChargedReleaseMounts &= ~(uint64_t{1} << M);
        }
        if (!Withhold && !Hold) return;
        Cmd.TappedGroups &= ~Withhold;
        Cmd.Trigger = (Cmd.Trigger & ~Withhold) | Hold;
        Self.Tactics.LaneHoldSeconds += Dt;
    }

    // A cockpit can clear the ridge before the gun mounts. Do not remember that as a firing
    // position. Aim at a visible torso or head, using only guns that can reach this contact.
    bool HasTradeMuzzleLane(const FCanyonMech& Self, const FCanyonMech& Enemy, double RangeM) const
    {
        if (!Self.EnemySeenDirect[static_cast<std::size_t>(Enemy.Index)]) return false;
        const auto Online = Self.OnlineMounts();
        const FVec Hull = ObservableEnemyPoint(Self, Enemy, ERegion::Hull);
        const FVec Head = ObservableEnemyPoint(Self, Enemy, ERegion::Cockpit);
        for (int M = 0; M < Armory::SocketCount; ++M)
        {
            const auto W = Self.Arsenal.MountedWeapon(M);
            if (!W || !Online[M] || !Self.Arsenal.Groups.Members[M] || Self.Arsenal.Ammo(*W) == 0 ||
                TimberWolf::WeaponDefinition(*W).Missile.bGuided ||
                TimberWolf::DamageFraction(TimberWolf::Weapons[static_cast<std::size_t>(*W)], RangeM) <= 0.) continue;
            const FVec From = Self.MuzzleOrigin(M);
            if (Map->HasLineOfSight(From, Hull) || Map->HasLineOfSight(From, Head)) return true;
        }
        return false;
    }

    // A Canyon walker has a forward and a reverse gear. A lateral request still has to be
    // flown with the legs; choose the feasible heading that costs the least travel and turning.
    bool SetFiringBearing(FCanyonMech& Self, int Target, double Travel, double Speed,
                          double& Heading, double& Sign) const
    {
        const auto& D = DoctrineFor(Self.Team);
        const double Sight = YawOf(Self.DelayedEnemyPos[Target] - Self.Position);
        const double Arc = std::max(5., Self.YawAxis.TorsoLimit - std::max(0., D.ArcReserveDeg));
        if (D.bFiringArc)
        {
            double Cost = 1.e9;
            for (const double Gear : {1., -1.})
            {
                const double Wanted = Travel + (Gear < 0. ? 180. : 0.);
                const double Candidate = Sight + std::clamp(DeltaAngle(Sight, Wanted), -Arc, Arc);
                const double Loss = std::abs(DeltaAngle(Wanted, Candidate)) +
                    0.36 * std::abs(DeltaAngle(Self.LegYaw, Candidate)) + (Gear < 0. ? 5. : 0.);
                if (Loss < Cost) { Heading = Candidate; Sign = Gear; Cost = Loss; }
            }
        }
        if (!D.bSettleTurn || Speed < 0.15 || std::abs(DeltaAngle(Self.LegYaw, Sight)) > Arc) return false;
        auto& Mem = Self.Tactics;
        if (Mem.SettleTarget != Target) Mem.SettleUntil = 0.;
        if (SimTime >= Mem.NextSettle && std::abs(DeltaAngle(Self.LegYaw, Heading)) > 5.)
        {
            const double Dwell = std::clamp(D.SettleSeconds, 0.05, 1.2);
            Mem.SettleTarget = Target;
            Mem.SettleUntil = SimTime + Dwell;
            Mem.NextSettle = Mem.SettleUntil + 0.5;
        }
        if (Mem.SettleTarget != Target || SimTime >= Mem.SettleUntil) return false;
        Heading = Self.LegYaw;
        return true;
    }

    // Compare the next volley and the traverse needed for it using personal, current sights.
    // A new contact can still win immediately through a better lane, range, focus or a scanned weak centre.
    int PreferUsableTrack(const FCanyonMech& Self, int Proposed, int AllyFocus) const
    {
        const int Held = Self.SelectedEnemyIdx;
        if (Held < 0 || Proposed < 0 || Held == Proposed || !Self.EnemySeenDirect[Held] ||
            !Mechs[Held].Alive()) return Proposed;
        const auto& D = DoctrineFor(Self.Team);
        const FVec Axis = Direction(Self.LegYaw + Self.WeaponYaw, Self.WeaponPitch);
        auto Opportunity = [&](int T)
        {
            if (!Self.EnemySeenDirect[T]) return 0.;
            const double Meters = Length2D(Self.DelayedEnemyPos[T] - Self.Position) * 0.01;
            auto Fire = DirectFireAt(Self, Meters);
            if (Fire.Loaded <= 0. || !HasTradeMuzzleLane(Self, Mechs[T], Meters)) return 0.;
            double Value = 0.75 * Fire.Loaded + 0.25 * Fire.Ready;
            if (T == AllyFocus) Value *= 1. + D.FocusShare;
            if (HasScannedPaperdoll(Self, T))
                Value *= 1. + D.WearBonus * (1. - Mechs[T].Damage.GetStructureFraction(ERegion::Hull));
            const double Turn = MechBot::AngleBetween(Axis, ObservableEnemyPoint(Self, Mechs[T], ERegion::Hull) - Self.Eye());
            return Value / (1. + D.TrackTurnPenalty * Turn / 90.);
        };
        const double Current = Opportunity(Held);
        if (Current <= 0.) return Proposed;
        return Opportunity(Proposed) > Current * (1. + D.TrackSwitchMargin) ? Proposed : Held;
    }

    // Read the selected opponent's visible firing effects. The arsenal clock only timestamps
    // flashes: no opponent cooldown, heat, ammo, arm-lock or internal mount-aim state enters the pilot.
    // Discard emissions preceding sight acquisition, even when the radio has a current track.
    void PlanTradeTiming(FCanyonMech& Self, FTacticalAction& Act, int Target, const FDirectFire& Fire) const
    {
        auto& Sight = Self.TradeSight;
        if (Target < 0 || !Self.EnemySeenDirect[Target])
        {
            Sight = {};
            return;
        }
        const auto& Enemy = Mechs[static_cast<std::size_t>(Target)];
        if (Target != Sight.Target || SimTime - Sight.LastLook > 0.25 ||
            Enemy.Arsenal.Time < Sight.SampledArsenalTime)
        {
            Sight = {};
            Sight.Target = Target;
            Sight.AcquiredAt = SimTime;
            Sight.SampledArsenalTime = Enemy.Arsenal.Time;
        }
        else
        {
            const FCanyonCockpitView View(Self.LegYaw + Self.TorsoYaw, Self.Pitch);
            const FVec EnemyHeading = Direction(Enemy.LegYaw + Enemy.TorsoYaw, Enemy.Pitch);
            const double MaxAge = std::max(0., SimTime - Sight.LastLook);
            for (int M = 0; M < Armory::SocketCount; ++M)
            {
                if (!Enemy.Arsenal.MountedWeapon(M)) continue;
                const double Flash = Enemy.Arsenal.Cycles[M].LastEmission;
                if (Flash <= Sight.SampledArsenalTime || Flash > Enemy.Arsenal.Time) continue;
                const FVec From = Enemy.MuzzleOrigin(M);
                if (View.Contains(From - Self.Eye()) &&
                    MechBot::AngleBetween(EnemyHeading, Self.Eye() - From) <= 25. &&
                    Map->HasLineOfSight(Self.Eye(), From))
                {
                    const double Age = std::clamp(Enemy.Arsenal.Time - Flash, 0., MaxAge);
                    Sight.LastFlashAt = std::max(Sight.LastFlashAt, SimTime - Age);
                }
            }
        }
        Sight.SampledArsenalTime = Enemy.Arsenal.Time;
        Sight.LastLook = SimTime;
        if (!Self.bGrounded || Fire.Loaded <= 0.) return;
        const double RangeM = Length2D(Self.DelayedEnemyPos[Target] - Self.Position) * 0.01;
        if (SimTime >= Sight.NextLaneCheck)
        {
            Sight.bClearMuzzle = HasTradeMuzzleLane(Self, Enemy, RangeM);
            Sight.NextLaneCheck = SimTime + 0.2;
        }
        if (Act.FireChoice == 0 || Act.FireChoice == 4 || Act.MoveForward < -0.65f ||
            Self.Arsenal.Heat >= 0.75 * Self.HeatSinks().Capacity) return;
        // With only a fraction of a second left to recycle, keep tracking. Starting a 62-degree
        // shield twist here can cost more time turning the barrels back than the reload itself.
        const bool bSoon = Fire.bCommitted || Fire.Ready > 0. ||
            (Act.FireChoice == 3 && DirectReadyIn(Self, RangeM, 0.25) < 0.65);
        if (!bSoon) return;
        if (Act.FireChoice == 3)
        {
            Act.FireChoice = 1;
            Act.TorsoTwist = 0.f;
        }
        // Briefly finish the peek instead of reversing at first sight. A single visible volley
        // followed by a gap buys another short opportunity. Sustained fire keeps resetting the gap.
        const double QuietSec = SimTime - Sight.LastFlashAt;
        const bool bWindow = QuietSec >= 0.25 && QuietSec <= 1.1;
        if (SimTime - Sight.AcquiredAt > 0.9 && !bWindow) return;
        if (std::count(Self.EnemySeenDirect.begin(), Self.EnemySeenDirect.end(), true) > 1) return;
        Act.MoveForward = std::max(Act.MoveForward, Sight.bClearMuzzle ? 0.f : 0.35f);
    }

    void PlanTacticsV2(FCanyonMech& Self, FTacticalAction& Act, int TargetIdx, double Dt, FTacticsV2Plan& Plan) const
    {
        static_assert(kDoctrineMaxMechs == kMaxMechs, "FCanyonTacticalMemory is sized for kMaxMechs");
        using EMode = FCanyonTacticalMemory::EMode;
        const FCanyonDoctrine& D = DoctrineFor(Self.Team);
        FCanyonTacticalMemory& Mem = Self.Tactics;
        const EMode Before = Mem.Mode;
        Mem.Mode = EMode::Fight;

        const std::size_t T = static_cast<std::size_t>(std::max(0, TargetIdx));
        const bool bTrack = TargetIdx >= 0 && SimTime - Self.LastEnemySeenTime[T] < 15.;
        const bool bDirect = TargetIdx >= 0 && Self.EnemySeenDirect[T];
        const bool bSpotted = TargetIdx >= 0 && Self.EnemySpottedByAlly[T];
        const FVec TargetPos = TargetIdx >= 0 ? Self.DelayedEnemyPos[T] : FVec{};
        const FDirectFire Fire = bTrack ? DirectFireAt(Self, Length2D(TargetPos - Self.Position) * 0.01) : FDirectFire{};

        if (D.bTradeTiming) PlanTradeTiming(Self, Act, TargetIdx, Fire);

        // The firing spot: wherever this pilot stands on the ground with a direct line to its target and a weapon that reaches it.
        if (bDirect && Fire.Loaded > 0. && Self.bGrounded && (!D.bTradeTiming || Self.TradeSight.bClearMuzzle))
        {
            Mem.PeekPoint = Self.Position;
            Mem.PeekTime = SimTime;
            Mem.PeekTarget = TargetIdx;
        }

        // Jink: the pilot asks how hard, the motor alternates the side (the v1 teacher's own schedule).
        if (D.bMotorJink && (bDirect || bSpotted) && std::abs(Act.MoveStrafe) >= D.JinkMinStrafe)
        {
            const double Phase = std::sin(MechBot::Pi * SimTime / std::max(0.5, D.JinkFlipSec) + Self.Index);
            const double Side = ((Self.Index % 2) == 0 ? 1. : -1.) * (Phase >= 0. ? 1. : -1.);
            Act.MoveStrafe = static_cast<float>(Side * std::abs(Act.MoveStrafe));
        }

        if (D.bCover && bTrack && Self.bGrounded)
        {
            // A pilot hidden to cool may be kept there down to CoolExitHeat, so one volley's worth of cooling is not spent on a re-peek.
            const double Heat = Self.Arsenal.Heat / std::max(1., Self.HeatSinks().Capacity);
            const bool bWasHidden = Before == EMode::Covered || Before == EMode::Ducking;
            if (Act.FireChoice == 0) Mem.bCooling = D.CoolExitHeat > 0.;
            else if (Mem.bCooling && bWasHidden && Heat > D.CoolExitHeat && Act.FireChoice != 4)
            {
                Act.FireChoice = 0;
                Act.MoveForward = std::min(Act.MoveForward, 0.f);
            }
            else Mem.bCooling = false;

            // Between volleys a hide has to last: nothing useful ready, and the guns need MinHideSec before they are again.
            const double RangeM = Length2D(TargetPos - Self.Position) * 0.01;
            const bool bIdle = Act.FireChoice == 3 && (Fire.Loaded <= 0. || (Fire.Ready < D.PokeHideReady * Fire.Loaded &&
                               (bWasHidden || DirectReadyIn(Self, RangeM, D.PeekReady) >= D.MinHideSec)));
            const bool bHide = !Fire.bCommitted && Act.MoveForward <= D.HideMaxForward && (Act.FireChoice == 0 || bIdle);
            const FTacticsThreats Threats = bHide ? KnownThreats(Self) : FTacticsThreats{};
            if (bHide && Threats.Count > 0)
            {
                if (!ExposedTo(Threats, Self.Eye()))
                {
                    Act.MoveForward = Act.MoveStrafe = 0.f;
                    Plan.bNoRegroup = true;
                    Mem.Mode = EMode::Covered;
                }
                else
                {
                    if (!Mem.bCover || SimTime >= Mem.NextCoverSearch)
                    {
                        Mem.NextCoverSearch = SimTime + D.CoverSearchSec;
                        Mem.bCover = FindCoverPocket(Self, Threats, Mem.CoverPoint, Act.FireChoice == 0 ? D.CoverReachCm : D.PokeReachCm);
                    }
                    if (Mem.bCover)
                    {
                        const FVec ToPocket = Mem.CoverPoint - Self.Position;
                        const double Reach = Length2D(ToPocket);
                        if (Reach > 150.)
                        {
                            // Back into a pocket behind the pilot with its front to the enemy; walk a routed line to one ahead or abeam.
                            const FVec Fwd = Direction(YawOf(TargetPos - Self.Position), 0.);
                            const double Radial = (ToPocket.X * Fwd.X + ToPocket.Y * Fwd.Y) / Reach;
                            if (Radial <= -0.1)
                            {
                                Act.MoveForward = static_cast<float>(Radial);
                                Act.MoveStrafe = static_cast<float>((ToPocket.Y * Fwd.X - ToPocket.X * Fwd.Y) / Reach);
                            }
                            else
                            {
                                Plan.bGoal = true;
                                Plan.Goal = Mem.CoverPoint;
                                Act.MoveForward = 1.f;
                                Act.MoveStrafe = 0.f;
                            }
                        }
                        else
                        {
                            // Standing on the pocket and still in view (the enemy moved): look again at once.
                            Act.MoveForward = Act.MoveStrafe = 0.f;
                            Mem.bCover = false;
                            Mem.NextCoverSearch = SimTime;
                        }
                        Plan.bNoRegroup = true;
                        Mem.Mode = EMode::Ducking;
                    }
                }
            }
            else if (!bDirect && Act.FireChoice != 0 && Act.FireChoice != 4 && Act.MoveForward > 0.1f && Mem.PeekTarget == TargetIdx &&
                     SimTime - Mem.PeekTime < D.PeekMemorySec)
            {
                if (Length2D(Mem.PeekPoint - Self.Position) > 250.)
                {
                    Plan.bGoal = true;
                    Plan.Goal = Mem.PeekPoint;
                    Mem.Mode = EMode::Repeek;
                }
                else Mem.PeekTime = -100.; // back on the firing spot and the target is gone: close on the track as usual
            }
        }

        if (D.bSearch && !bTrack)
        {
            int Best = -1;
            double BestSeen = -1.e18;
            for (const auto& E : Mechs)
            {
                if (E.Team == Self.Team) continue;
                const std::size_t J = static_cast<std::size_t>(E.Index);
                const double Seen = Self.LastEnemySeenTime[J];
                if (Seen < -50. || SimTime - Seen > D.SearchMemorySec || Seen <= Mem.ClearedAt[J] || Seen <= BestSeen) continue;
                BestSeen = Seen;
                Best = E.Index;
            }
            if (Best >= 0)
            {
                const FVec Spot = Self.DelayedEnemyPos[static_cast<std::size_t>(Best)];
                const double EyeHeight = Self.Eye().Z - Self.Position.Z;
                // Close enough with a clear view of the spot and no sighting (one would have refreshed the track): nothing is there.
                if (Length2D(Spot - Self.Position) < D.SearchClearCm && Map->HasLineOfSight(Self.Eye(), Spot + FVec{0., 0., 0.75 * EyeHeight}))
                    Mem.ClearedAt[static_cast<std::size_t>(Best)] = SimTime;
                else
                {
                    Plan.bGoal = true;
                    Plan.Goal = Spot;
                    Mem.Mode = EMode::Search;
                }
            }
            else if (!Self.bLiveWaypoint && D.SweepRadiusCm > 0.)
            {
                // The objective itself turned up nothing: walk a ring around it, the whole team the same way round.
                const FVec Theta = Map->ThetaObjective();
                if (Mem.SweepLeg == 0 && Length2D(Theta - Self.Position) < 9000.)
                {
                    Mem.SweepLeg = 1;
                    Mem.SweepLegAt = SimTime;
                }
                if (Mem.SweepLeg > 0)
                {
                    const FVec Want = Theta + Direction(45. + 90. * ((Mem.SweepLeg - 1 + 2 * Self.Team) % 4), 0.) * D.SweepRadiusCm;
                    // Reached, or unreachable for too long (a ring point can lie inside a cliff): on to the next.
                    if (Length2D(Want - Self.Position) < 9000. || SimTime - Mem.SweepLegAt > 40.)
                    {
                        ++Mem.SweepLeg;
                        Mem.SweepLegAt = SimTime;
                    }
                    Plan.bGoal = true;
                    Plan.Goal = Want;
                    Mem.Mode = EMode::Search;
                }
            }
        }
        else if (bTrack) Mem.SweepLeg = 0;

        if (Mem.Mode == EMode::Ducking) { Mem.DuckSeconds += Dt; Mem.Ducks += Before != EMode::Ducking && Before != EMode::Covered; }
        else if (Mem.Mode == EMode::Covered) { Mem.CoveredSeconds += Dt; Mem.Ducks += Before != EMode::Ducking && Before != EMode::Covered; }
        else if (Mem.Mode == EMode::Repeek) { Mem.RepeekSeconds += Dt; Mem.Repeeks += Before != EMode::Repeek; }
        else if (Mem.Mode == EMode::Search) Mem.SearchSeconds += Dt;
    }
