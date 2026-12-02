// Exercise an actual donor plant on Canyon with the same bound throttle input the player uses.
void FRangeControlSmoke::ScriptCanyonBrush()
{
    struct FLane { ARangeCanyonBrush* Brush=nullptr; int32 Id=INDEX_NONE; int32 Neighbor=INDEX_NONE; FVector RayA, RayB; };
    auto Lane=MakeShared<FLane>();
    Do([this,Lane]
    {
        TActorIterator<ARangeCanyonBrush> It(Range.GetWorld());
        if (!It || !It->bReady) return;
        auto& Brush=**It;
        Lane->Brush=&Brush;
        for (int32 Id=0; Id<Brush.Plants.Num(); ++Id)
        {
            const auto& P=Brush.Plants[Id];
            FHitResult Start;
            bool Clear=true;
            for (int32 Step=-3; Step<=3 && Clear; ++Step)
            {
                const FVector Point=P.Stem+FVector(Step*400.,0,0);
                FHitResult Floor;
                Clear=Range.GetWorld()->LineTraceSingleByObjectType(Floor,Point+FVector(0,0,650.),
                    Point-FVector(0,0,650.),FCollisionObjectQueryParams(ECC_WorldStatic)) &&
                    Floor.ImpactNormal.Z>.96 && FMath::Abs(Floor.ImpactPoint.Z-P.Stem.Z)<130.;
                if (Step==-3) Start=Floor;
            }
            if (!Clear || Brush.IsDown[Id]) continue;
            const auto* Trunk=Brush.StemCollision[P.Group].Get();
            if (!Trunk) continue;
            const FBox Hull=Trunk->GetStaticMesh()->GetBoundingBox().TransformBy(P.Upright);
            bool IntersectsTrunk=false;
            for (double Height : {.7,.55,.4})
            {
                const FVector Center(Hull.GetCenter().X,Hull.GetCenter().Y,FMath::Lerp(Hull.Min.Z,Hull.Max.Z,Height));
                Lane->RayA=Center-FVector(Hull.GetExtent().X+50.,0.,0.);
                Lane->RayB=Center+FVector(Hull.GetExtent().X+50.,0.,0.);
                FHitResult Hit;
                if (Range.GetWorld()->LineTraceSingleByChannel(Hit,Lane->RayA,Lane->RayB,
                    ECC_Visibility,FCollisionQueryParams(SCENE_QUERY_STAT(CanyonBrushShot),true,&Pilot)) &&
                    Hit.GetComponent()==Trunk && Hit.Item==P.Instance)
                { IntersectsTrunk=true; break; }
            }
            if (!IntersectsTrunk) continue;
            // Confirm a plant outside the driving lane, on the same visual mesh, stays upright.
            for (int32 J=0; J<Brush.Plants.Num(); ++J)
            {
                const auto& Other=Brush.Plants[J];
                if (Other.Group==P.Group && !Brush.IsDown[J] && FMath::Abs(P.Stem.Y-Other.Stem.Y)>1500.)
                { Lane->Neighbor=J; break; }
            }
            if (Lane->Neighbor==INDEX_NONE) continue;
            Lane->Id=Id;
            Pilot.SetActorLocationAndRotation(Start.ImpactPoint+FVector(0,0,Pilot.ActualHalfHeight()+5.),
                FRotator::ZeroRotator,false,nullptr,ETeleportType::TeleportPhysics);
            return;
        }
    });
    Expect(TEXT("a standing Canyon plant and neighboring instance are available"),[Lane]{ return Lane->Id!=INDEX_NONE; });
    Wait(.35f);
    Press(EKeys::W);
    ExpectMotion(TEXT("the player walks through the stem and only contacted brush tips over"),[this,Lane]
    {
        if (Lane->Id==INDEX_NONE) return false;
        const auto& Brush=*Lane->Brush;
        const auto& P=Brush.Plants[Lane->Id];
        const auto& N=Brush.Plants[Lane->Neighbor];
        FTransform Fallen, Neighbor, Trunk;
        FHitResult Shot;
        const bool StillIntersects=Range.GetWorld()->LineTraceSingleByChannel(Shot,Lane->RayA,Lane->RayB,ECC_Visibility,
            FCollisionQueryParams(SCENE_QUERY_STAT(CanyonBrushShot),true,&Pilot)) &&
            Shot.GetComponent()==Brush.StemCollision[P.Group] && Shot.Item==P.Instance;
        return Brush.IsDown[Lane->Id] && !Brush.IsDown[Lane->Neighbor] &&
            Pilot.GetActorLocation().X>P.Stem.X+350. &&
            Brush.Groups[P.Group]->GetInstanceTransform(P.Instance,Fallen) &&
            Brush.Groups[N.Group]->GetInstanceTransform(N.Instance,Neighbor) &&
            Fallen.GetRotation().AngularDistance(P.Upright.GetRotation())>FMath::DegreesToRadians(74.) &&
            Neighbor.Equals(N.Upright,.025) && Brush.StemCollision[P.Group]->GetInstanceTransform(P.Instance,Trunk) &&
            Fallen.Equals(Trunk,.025) && !StillIntersects;
    },9.f);
    Do([this]{ Input(EKeys::W,IE_Released,0.f); });
}
