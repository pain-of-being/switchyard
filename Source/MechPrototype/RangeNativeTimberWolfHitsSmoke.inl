// Independently decoded donor rays catch render-mesh head/CT misclassification, and
// limb rays catch shots that pass through when the attached armor collision is missing.
// The 2017 and latest clients have the same 13 body proxies (1,209 labeled faces) and
// 18 attached armor proxies (1,480 labeled faces).
void FRangeSmokeCheck::CheckNativeTimberWolfHits()
{
    const auto* Hull = LoadObject<URangeNativeHitModel>(nullptr, DragonSlayer::NativeTimberHitModel());
    int32 Faces = 0;
    if (Hull) for (const auto& Part : Hull->Parts) Faces += Part.Indices.Num() / 3;
    Check(Hull && Faces == 1209 + 1480 && Hull->TargetCenters.Num() == 8,
        TEXT("native Timber Wolf imports all 2689 original body and attached armor collision triangles"));
    auto* Peer = Range.GetWorld()->SpawnActor<ARangeDuelWalker>(Pilot.GetActorLocation() + FVector(0., 6000., 0.), FRotator::ZeroRotator);
    Check(Peer != nullptr, TEXT("duel pawn spawns for shared hit-model verification"));
    // Chassis centimetres from tests/test_timberwolf_hits.py, placed in the frame of the joint carrying the armor.
    struct FRay { double Y, Z, X; ERegion Region; const TCHAR* Bone; };
    const FRay Rays[] = {{-5.,1255.,365.941707,ERegion::Hull,TEXT("Torso")}, {18.,1163.2,457.231135,ERegion::Cockpit,TEXT("Torso")},
        {0.,1190.,443.059757,ERegion::Cockpit,TEXT("Torso")}, {0.,1100.,451.067869,ERegion::Hull,TEXT("Torso")},
        // Left calf, also 3 cm to either side, and left foot: attached armor, not body proxies.
        {-212.,633.,-179.062836,ERegion::LeftLeg,TEXT("Shin_L")}, {-209.,633.,-179.093132,ERegion::LeftLeg,TEXT("Shin_L")},
        {-215.,633.,-179.032539,ERegion::LeftLeg,TEXT("Shin_L")}, {-250.,20.,190.86,ERegion::LeftLeg,TEXT("Foot_L")}};
    for (ARangeWalker* Walker : {&Pilot, static_cast<ARangeWalker*>(Peer)})
    {
        if (!Walker) continue;
        auto* Mesh = Walker->GetChassisMesh();
        Check(Mesh && Mesh->GetSkinnedAsset() && Mesh->GetSkinnedAsset()->GetOutermost()->GetName() == DragonSlayer::NativeTimberSkin(),
            TEXT("both range and duel pawns select native geometry"));
        if (!Mesh) continue;
        Mesh->Pose(0.f, 0.f, 0.f, 0.f, 0.f, 0.f, false, false);
        FRangeDuelHistory History;
        History.Capture(*Walker, 1.);
        for (const auto& Ray : Rays)
        {
            const auto Frame = Mesh->GetBindToPose(Ray.Bone) * Mesh->GetComponentTransform();
            const FVector Start = Frame.TransformPosition(FVector(3000., Ray.Y, Ray.Z));
            const FVector End = Frame.TransformPosition(FVector(-3000., Ray.Y, Ray.Z));
            const FVector Expected = Frame.TransformPosition(FVector(Ray.X, Ray.Y, Ray.Z));
            FTimberWolfSurfaceHit Live, Rewound;
            Check(Walker->IntersectBody(Start, End, Live) && Live.Region == Ray.Region &&
                Live.Facing == MechChassis::EArmorFacing::Front && FVector::Dist(Live.Point, Expected) < .05,
                TEXT("live body shot matches the donor armor label and intersection"));
            Check(History.Trace(*Walker, Start, End, 1., 1., Rewound) && Rewound.Region == Ray.Region &&
                Rewound.Facing == Live.Facing && FVector::Dist(Rewound.Point, Expected) < .05,
                TEXT("duel rewind uses the same donor hit shapes as the live client trace"));
        }
    }
    if (Peer) Peer->Destroy();
    UE_LOG(LogTemp, Display, TEXT("Native Timber Wolf hits | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"));
    UE_LOG(LogTemp, Display, TEXT("Range smoke %s | %s"), bPassed ? TEXT("PASSED") : TEXT("FAILED"), *Range.GetBuildLabel());
    FPlatformMisc::RequestExitWithStatus(false, bPassed ? 0 : 1);
}
