#include "RangeWaterReflections.h"
#include "Engine/World.h"
#include "HAL/IConsoleManager.h"
#include "Materials/MaterialParameterCollection.h"
#include "Materials/MaterialParameterCollectionInstance.h"
#include "RenderUtils.h"
#include "RHI.h"
#include "SceneManagement.h"

namespace
{
const TCHAR* const WaterCollection = TEXT("/Game/LocalPlaytests/ClassicCanyon2017/Materials/MPC_RetailWater.MPC_RetailWater");
const FName LumenReflections(TEXT("LumenReflections"));

int32 Value(const TConsoleVariableData<int32>* Variable)
{
    return Variable ? Variable->GetValueOnGameThread() : 0;
}

// The renderer's own test (ShouldRenderLumenReflections and ShouldRenderLumenDiffuseGI in UE 5.8), on the game thread.
// Software Lumen reflections need Lumen GI, mesh distance fields and a shader platform that runs Lumen. Canyon has no
// post-process volumes, so the console variables decide both methods. They are looked up once and read live each frame.
bool LumenReflectionsDrawn()
{
    IConsoleManager& Console = IConsoleManager::Get();
    static const TConsoleVariableData<int32>* const GiMethod = Console.FindTConsoleVariableDataInt(TEXT("r.DynamicGlobalIlluminationMethod"));
    static const TConsoleVariableData<int32>* const ReflectionMethod = Console.FindTConsoleVariableDataInt(TEXT("r.ReflectionMethod"));
    static const TConsoleVariableData<int32>* const LumenGi = Console.FindTConsoleVariableDataInt(TEXT("r.Lumen.DiffuseIndirect.Allow"));
    static const TConsoleVariableData<int32>* const LumenReflectionsAllowed = Console.FindTConsoleVariableDataInt(TEXT("r.Lumen.Reflections.Allow"));
    return DoesPlatformSupportLumenGI(GMaxRHIShaderPlatform) && DoesProjectSupportDistanceFields()
        && Value(GiMethod) == 1 && Value(ReflectionMethod) == 1 && Value(LumenGi) != 0 && Value(LumenReflectionsAllowed) != 0;
}
}

bool URangeWaterReflections::ShouldCreateSubsystem(UObject* Outer) const
{
    const UWorld* World = Cast<UWorld>(Outer);
    return World && World->IsGameWorld();
}

void URangeWaterReflections::OnWorldBeginPlay(UWorld& World)
{
    Super::OnWorldBeginPlay(World);
    // Only the locally imported October Canyon water uses the collection; elsewhere it is simply absent.
    Collection = LoadObject<UMaterialParameterCollection>(nullptr, WaterCollection, nullptr, LOAD_NoWarn | LOAD_Quiet);
}

void URangeWaterReflections::Tick(float DeltaTime)
{
    UMaterialParameterCollectionInstance* Instance = Collection ? GetWorld()->GetParameterCollectionInstance(Collection) : nullptr;
    if (!Instance) return;
    const int32 Drawn = LumenReflectionsDrawn() ? 1 : 0;
    if (Drawn == Applied) return;
    Applied = Drawn;
    Instance->SetScalarParameterValue(LumenReflections, Drawn);
    UE_LOG(LogTemp, Display, TEXT("Water reflections | Lumen reflections %d | captured sky probe %s"), Drawn, Drawn ? TEXT("left to Lumen") : TEXT("kept"));
}

TStatId URangeWaterReflections::GetStatId() const
{
    RETURN_QUICK_DECLARE_CYCLE_STAT(URangeWaterReflections, STATGROUP_Tickables);
}
