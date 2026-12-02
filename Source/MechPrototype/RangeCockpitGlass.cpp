#include "RangeHUD.h"

#include "Camera/PlayerCameraManager.h"
#include "CanvasItem.h"
#include "Engine/Canvas.h"
#include "Engine/Texture2D.h"
#include "GameFramework/PlayerController.h"
#include "RangeWalker.h"
#include "TextureResource.h"
#include "UObject/ConstructorHelpers.h"

ARangeHUD::ARangeHUD()
{
    static ConstructorHelpers::FObjectFinder<UTexture2D> Finish(TEXT("/Game/Switchyard/Range/Textures/T_Metal_Color.T_Metal_Color"));
    CanopyFinish=Finish.Object;
}

void ARangeHUD::DrawCockpitFrame(const APlayerController& PC, const ARangeWalker& Pilot,float W,float H)
{
    if (Pilot.IsNativeCockpitVisible()) return;
    // Cross sections of the two canopy rails, in the neutral cockpit view.
    struct FSection { double X,Y,Half; };
    static constexpr FSection Hoop[]={
        {.435,-.079,.056},{.251,.012,.052},{.144,.111,.052},{.077,.210,.051},
        {.065,.270,.042},{.122,.362,.034},{.200,.502,.029},{.259,.663,.025},
        {.315,.854,.021},{.369,1.043,.018}};
    static constexpr FSection SideWindow[]={{-.065,.403,.037},{.036,.379,.032},{.084,.390,.031},{.143,.440,.025},{.203,.533,.021}};
    static constexpr FSection Sill[]={{-.039,.960,.045},{.052,.916,.046},{.150,.907,.037},{.239,.921,.031},{.344,.925,.023}};

    const auto View=PC.PlayerCameraManager ? PC.PlayerCameraManager->GetCameraRotation() : Pilot.GetSightDirection().Rotation();
    const auto Sight=Pilot.GetSightDirection().Rotation();
    const float Zoom=Pilot.GetZoom();
    const FVector2D Offset(-FMath::FindDeltaAngleDegrees(Sight.Yaw,View.Yaw)*W*.009,
        FMath::FindDeltaAngleDegrees(Sight.Pitch,View.Pitch)*H*.012);
    const auto P=[&](double U,double V,int Side)
    {
        return FVector2D(W*.5,H*.5)+Offset+FVector2D(Side*(.5-U)*W,(V-.5)*H)*Zoom;
    };

    const FLinearColor Rubber=FLinearColor(FColor(10,13,16)),Dark=FLinearColor(FColor(20,25,31));
    const FLinearColor Cut=FLinearColor(FColor(48,58,68)),Edge=FLinearColor(FColor(84,96,104));
    const FLinearColor Face=FLinearColor(FColor(31,39,47)),Lip=FLinearColor(FColor(56,65,74));
    for (int Side : {-1,1})
    {
        auto Shell=[&](std::initializer_list<FVector2D> Vertices,const FLinearColor& Finish)
        {
            TArray<FVector2D> Screen;
            for (const auto& V : Vertices) Screen.Add(P(V.X,V.Y,Side));
            FillPoly(Screen,Finish);
        };
        // The armored brow and the instrument shroud close the outboard window at the roof and sill.
        Shell({{-.11,-.11},{.47,-.10},{.27,.007},{.18,.103},{.085,.251},{.033,.326},{-.11,.36}},Rubber);
        Shell({{-.09,-.10},{.32,-.08},{.19,.045},{.087,.152},{.013,.259},{-.08,.304}},Face);
        Shell({{-.08,-.09},{.26,-.08},{.132,.044},{.060,.135},{-.012,.197},{-.08,.208}},FLinearColor(FColor(25,45,47)));
        Shell({{-.09,.952},{.067,.895},{.162,.900},{.302,.94},{.462,1.001},{.50,1.055},{-.09,1.08}},Dark);
        Shell({{.092,.936},{.157,.932},{.285,.958},{.422,1.004},{.48,1.048},{.18,1.025}},Face);
        Shell({{.047,.958},{.071,.935},{.145,.938},{.175,.962},{.194,1.035},{.044,1.039}},Rubber);
        Shell({{.056,.962},{.073,.946},{.140,.948},{.166,.968},{.178,1.008},{.054,1.012}},Cut);
        Shell({{.062,.965},{.074,.951},{.138,.954},{.157,.969},{.167,1.005},{.061,1.005}},Dark);
        auto Rail=[&](TArrayView<const FSection> Path,int Rails)
        {
            TArray<FVector2D, TInlineAllocator<12>> Centers,Normals;
            for (int I=0;I<Path.Num();++I) Centers.Add(P(Path[I].X,Path[I].Y,Side));
            for (int I=0;I<Path.Num();++I)
            {
                const auto Tangent=(Centers[FMath::Min(I+1,Path.Num()-1)]-Centers[FMath::Max(I-1,0)]).GetSafeNormal();
                Normals.Add(FVector2D(Tangent.Y,-Tangent.X)*(-Side)*Path[I].Half*H*Zoom);
            }
            const auto At=[&](int I,double K){ return Centers[I]+Normals[I]*K; };
            for (int I=0;I+1<Path.Num();++I)
            {
                const auto Band=[&](double A,double B,const FLinearColor& Col)
                {
                    FillPoly({At(I,A),At(I+1,A),At(I+1,B),At(I,B)},Col);
                };
                Band(-1.,1.,Dark);
                Band(-1.,-.84,Rubber);
                Band(-.84,-.72,Cut);
                Band(-.72,-.56,Lip);
                Band(-.56,.66,Face);
                Band(.66,.85,Dark);
                Band(.85,1.,Rubber);
                if (CanopyFinish && CanopyFinish->GetResource())
                {
                    // A small repeat of the range's painted steel scan breaks up the broad recessed face.
                    FCanvasUVTri A{},B{};
                    const FVector2D P0=At(I,-.58)*Unit,P1=At(I+1,-.58)*Unit,P2=At(I+1,.68)*Unit,P3=At(I,.68)*Unit;
                    const float U=static_cast<float>(I%3)*.29f, V=I%2==0?.03f:.44f;
                    const FLinearColor Tint(.11f,.16f,.21f,.16f);
                    A.V0_Pos=P0; A.V1_Pos=P1; A.V2_Pos=P2;
                    A.V0_UV={U,V}; A.V1_UV={U+.26,V}; A.V2_UV={U+.26,V+.16};
                    B.V0_Pos=P0; B.V1_Pos=P2; B.V2_Pos=P3;
                    B.V0_UV=A.V0_UV; B.V1_UV=A.V2_UV; B.V2_UV={U,V+.16};
                    A.V0_Color=A.V1_Color=A.V2_Color=B.V0_Color=B.V1_Color=B.V2_Color=Tint;
                    FCanvasTriangleItem Scuff(TArray<FCanvasUVTri>{A,B},CanopyFinish->GetResource());
                    Scuff.BlendMode=SE_BLEND_Translucent;
                    Canvas->DrawItem(Scuff);
                }
                Line(At(I,-.70),At(I+1,-.70),Edge,.8f*Zoom);
                Line(At(I,.70),At(I+1,.70),Cut,.9f*Zoom);

                // Embedded clamp blocks bridge selected sections of the hoop and window returns.
                if (Rails==2 || (Rails==1 && I!=2) || (Rails==0 && I!=2 && I!=5 && I!=7)) continue;
                const auto Prev=Centers[I], Next=Centers[I+1];
                const auto Tangent=(Next-Prev).GetSafeNormal();
                const auto Normal=Normals[I].GetSafeNormal();
                const auto Center=Prev+(Next-Prev)*.55+Normals[I]*.04;
                const double R=Path[I].Half*H*Zoom*.78;
                const auto Q=[&](double T,double N){return Center+Tangent*T*R+Normal*N*R;};
                FillPoly({Q(-.62,-.42),Q(-.54,-.54),Q(.57,-.54),Q(.65,-.43),Q(.60,.46),Q(-.59,.46)},Rubber);
                FillPoly({Q(-.47,-.39),Q(.46,-.39),Q(.48,.33),Q(-.48,.33)},Cut);
                FillPoly({Q(-.36,-.27),Q(.37,-.27),Q(.33,.23),Q(-.36,.23)},Dark);
                Line(Q(-.43,-.39),Q(.41,-.39),Edge,.8f*Zoom);
                for (const double K : {-.40,.40})
                    Line(Q(K,-.21),Q(K,.21),Lip,1.0f*Zoom);
            }
        };
        Rail(MakeArrayView(Sill),2);
        Rail(MakeArrayView(SideWindow),1);
        Rail(MakeArrayView(Hoop),0);
    }
}
