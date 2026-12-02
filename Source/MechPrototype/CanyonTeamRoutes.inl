// Included inside FCanyonArenaSim. Prefer a walkable shoulder of the existing approach while the
// pilot is looking for a firing lane. Both legs must be open and reconnect to the same approach.
double HighApproachBearing(FCanyonMech& Self, FVec Goal, double Bearing) const
{
    const double GoalDistance = Length2D(Goal - Self.Position);
    if (GoalDistance < 5500.)
    {
        Self.bOnHighRoute = false;
        return Bearing;
    }
    if (Self.bOnHighRoute && Length2D(Self.HighRouteGoal - Goal) < 4000. &&
        Length2D(Self.HighRoutePoint - Self.Position) > 850. && SimTime < Self.NextHighRouteReview)
        return YawOf(Self.HighRoutePoint - Self.Position);

    Self.bOnHighRoute = false;
    if (SimTime < Self.NextHighRouteReview) return Bearing;
    Self.NextHighRouteReview = SimTime + 4.;
    const double Leg = std::min(11000., 0.46 * GoalDistance);
    const FVec Forward = Direction(Bearing, 0.);
    const FVec Right{-Forward.Y, Forward.X, 0.};
    const FVec Mid = Self.Position + Forward * Leg;
    const FVec Join = Mid + Forward * Leg;
    const double Width = 420. * Self.ChassisScale;
    const bool bPreferRamps = !Self.HasJumpJets();
    const double MidFloor = Map->FloorHeightCm(Mid.X, Mid.Y);
    const double StartFloor = Map->FloorHeightCm(Self.Position.X, Self.Position.Y);
    // A route may turn before the sampled midpoint. Avoid aiming through the outside of the bend.
    if (!Map->IsWalkable(Join.X, Join.Y) || Length2D(Join - Goal) > GoalDistance - 0.5 * Leg)
        return Bearing;

    double BestGain = 550.; // six metres of prominence is enough to change a Canyon sightline
    for (double Side : {-0.55, 0.55, -0.30, 0.30})
    {
        FVec Shoulder = Mid + Right * (Side * Leg);
        Shoulder.Z = Map->FloorHeightCm(Shoulder.X, Shoulder.Y);
        const double Gain = Shoulder.Z - std::max(StartFloor, MidFloor);
        if (Gain <= BestGain || !Map->IsWalkLineClear(Self.Position, Shoulder, Width, bPreferRamps) ||
            !Map->IsWalkLineClear(Shoulder, Join, Width, bPreferRamps)) continue;
        // Leave a shoulder already occupied by a teammate available for that pilot to fire from.
        const bool Occupied = std::any_of(Mechs.begin(), Mechs.end(), [&](const FCanyonMech& Ally)
        {
            return Ally.Team == Self.Team && Ally.Index != Self.Index && Ally.Alive() &&
                std::abs(Shoulder.Z - Ally.Position.Z) < 1400. && Length2D(Shoulder - Ally.Position) < 2800.;
        });
        if (Occupied) continue;
        BestGain = Gain;
        Self.HighRoutePoint = Shoulder;
        Self.bOnHighRoute = true;
    }
    if (!Self.bOnHighRoute) return Bearing;
    ++Self.HighRouteLegs;
    Self.HighRouteGoal = Goal;
    Self.NextHighRouteReview = SimTime + 11.;
    return YawOf(Self.HighRoutePoint - Self.Position);
}

// The existing echelon rule can steer a follower sideways into a ramp wall. Look along the actual
// approach leg, leave stopping room before capsule contact, and pass a stationary wingman only
// along a clear shoulder. Keep the lead pilot free to clear the lane.
void SpaceApproach(FCanyonMech& Self, FVec Forward, FVec Right, FVec& Wish, double Dt) const
{
    const double Speed = Length2D(Wish);
    const double ForwardRequest = Dot(Forward, Wish);
    const double LateralRequest = Dot(Right, Wish);
    // If the pilot is already opening a lane or turning to take a different branch, let it finish.
    if (ForwardRequest < 0.25 || std::abs(LateralRequest) > 0.55 * ForwardRequest ||
        std::abs(DeltaAngle(Self.LegYaw, YawOf(Forward))) > 25.) return;

    // All members of a single file must face the same compass sector and move toward increasing
    // coordinates on that sector's axis. Opposing lanes and cross traffic cannot form a wait cycle.
    auto Sector = [](double Yaw) { return static_cast<int>(std::floor(Yaw / 45. + 0.5)) & 7; };
    const int Lane = Sector(Self.LegYaw);
    const FVec LaneAxis = Direction(45. * Lane, 0.);
    const FCanyonMech* Lead = nullptr;
    double Nearest = 1.e30;
    double Separation = 0.;
    for (const auto& Ally : Mechs)
    {
        if (Ally.Team != Self.Team || Ally.Index == Self.Index || !Ally.Alive() ||
            Sector(Ally.LegYaw) != Lane || Ally.Speed < -120.) continue;
        const FVec Delta = Ally.Position - Self.Position;
        const double Body = 480. * (Self.ChassisScale + Ally.ChassisScale);
        const double Ahead = Dot(Delta, Forward);
        if (Ahead <= 0. || Ahead >= Nearest || Ahead > Body + 3200. || Dot(Delta, LaneAxis) <= 0. ||
            std::abs(Dot(Delta, Right)) > Body || std::abs(Delta.Z) > 1400. ||
            !Map->IsWalkLineClear(Self.Position, Ally.Position)) continue;
        Lead = &Ally;
        Nearest = Ahead;
        Separation = Body;
    }
    if (!Lead) return;
    const double AheadSpeed = Dot(Direction(Lead->LegYaw, 0.) * Lead->Speed, Forward);
    bool HasWalkableShoulder = false;
    for (double Sign : {1., -1.})
    {
        const FVec Offset = Right * (Sign * (Separation + 600.));
        const FVec Entry = Self.Position + Offset;
        const FVec Exit = Lead->Position + Offset + Forward * 2000.;
        const double Width = 380. * Self.ChassisScale;
        if (!Map->IsWalkLineClear(Self.Position, Entry, Width) || !Map->IsWalkLineClear(Entry, Exit, Width))
            continue;
        HasWalkableShoulder = true;
        if (AheadSpeed > 120. || Nearest - Separation > 1700.) break;
        // A free patch of terrain may already be another wingman's lane.
        const bool Occupied = std::any_of(Mechs.begin(), Mechs.end(), [&](const FCanyonMech& Ally)
        {
            if (Ally.Index == Self.Index || Ally.Index == Lead->Index || Ally.Team != Self.Team || !Ally.Alive() ||
                std::abs(Ally.Position.Z - Self.Position.Z) > 1400.) return false;
            const double Margin = 480. * (Self.ChassisScale + Ally.ChassisScale) + 450.;
            return DistanceToSegment2D(Ally.Position, Self.Position, Entry) < Margin ||
                DistanceToSegment2D(Ally.Position, Entry, Exit) < Margin;
        });
        if (Occupied) continue;
        Wish = Forward * std::min(ForwardRequest, 0.35) + Right * (Sign * std::min(Speed, 0.7));
        Self.TrafficYieldSeconds += Dt;
        return;
    }
    if (HasWalkableShoulder && AheadSpeed <= 120.) return;

    // Meter only the obstructed file. Leave roughly two and a half capsule diameters centre to
    // centre so the lead can reverse, and retain the pilot's lateral clearance from nearby hulls.
    const double Pace = std::clamp((std::max(0., AheadSpeed) + (Nearest - 2.5 * Separation) * 0.8) /
                                   std::max(1., Self.Drive.Forward), HasWalkableShoulder ? 0.35 : 0., 1.);
    if (Pace < ForwardRequest)
    {
        Wish = Wish - Forward * (ForwardRequest - Pace);
        Self.TrafficYieldSeconds += Dt;
    }
}
