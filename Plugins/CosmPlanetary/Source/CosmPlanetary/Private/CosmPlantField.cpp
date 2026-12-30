#include "CosmPlanetActor.h"

#include "CosmEcology.h"
#include "CosmOriginSubsystem.h"
#include "CosmPlanetGeography.h"
#include "CosmPlanetVisual.h"
#include "CosmPlantGrid.h"
#include "CosmTimeSubsystem.h"
#include "Components/InstancedStaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "HAL/IConsoleManager.h"
#include "Engine/World.h"
#include "Materials/MaterialInstanceDynamic.h"
#include "MeshDescription.h"
#include "ProceduralMeshComponent.h"
#include "StaticMeshAttributes.h"
#include "ProfilingDebugging/CpuProfilerTrace.h"

// Temporarily disabled by default; enable at runtime with `cosm.Vegetation 1`.
static TAutoConsoleVariable<int32> CVarCosmVegetation(
	TEXT("cosm.Vegetation"), 0,
	TEXT("Procedural vegetation generation (0 = off for now, 1 = enabled)."),
	ECVF_Default);

namespace
{
	enum EPlantKind : int32
	{
		Shrub, Broadleaf, Conifer, Reed, Palm, Alpine,
		MidBroadleaf, MidConifer, MidShrub, MidReed,
		FarBroadleaf, FarConifer, FarShrub, FarReed,
		HorizonBroadleaf, HorizonConifer, HorizonShrub, HorizonReed,
		PlantKinds
	};
	constexpr int32 NearPlantKinds = MidBroadleaf;
	constexpr int32 FarPlantBase = FarBroadleaf;
	constexpr int32 HorizonPlantBase = HorizonBroadleaf;

	// Immutable prototypes per species and distance tier. Instances retain
	// their cell's ground point, species, size and orientation; only the mesh
	// topology is shared. Mid/far prototypes are low-poly canopy clusters;
	// horizon prototypes are wide, fewer-crown groves for kilometre views.
	UStaticMesh* MakePlantMesh(int32 Kind, UMaterialInterface* Leaves)
	{
		const FVector D=FVector::UpVector;
		FRandomStream Stream(1751+Kind);
		TArray<FVector> V,N;
		TArray<FLinearColor> C;
		TArray<int32> Indices;
		auto Crown = [&](FVector Offset, double Width, double HeightCm, FLinearColor Tint, bool bTaper)
		{
			const int32 Start=V.Num();
			constexpr int32 Sides=9;
			const double Turn = Stream.FRand()*2*UE_DOUBLE_PI;
			for (int32 Row=0; Row<3; ++Row)
			{
				const double T = Row*.42;
				const double Radius = Width*(bTaper ? 1-T : (Row==1 ? 1. : .58));
				for (int32 I=0; I<Sides; ++I)
				{
					const double A=Turn+2*UE_DOUBLE_PI*(I+.2*Row)/Sides;
					const FVector Side=FVector(FMath::Cos(A),FMath::Sin(A),0);
					const double Jitter=Stream.FRandRange(.75f,1.24f);
					V.Add((Offset+D*(HeightCm*(T+Stream.FRandRange(-.08f,.08f)))+Side*Radius*Jitter));
					N.Add((Side*.72+D*(.4+T)).GetSafeNormal());
					C.Add(Tint*float((.66+.53*T)*Jitter));
					const int32 A0=Start+Row*Sides+I, B0=Start+Row*Sides+(I+1)%Sides;
					if (Row<2) { Indices.Append({A0,A0+Sides,B0,B0,A0+Sides,B0+Sides}); }
					else { Indices.Append({A0,Start+3*Sides,B0}); }
				}
			}
			V.Add((Offset+D*HeightCm));
			N.Add(D);
			C.Add(Tint*1.22f);
		};

		// Low-poly canopy cluster used beyond the near 110 m footprint. Five
		// sides / two rows keeps a full forest ring under ~40 k triangles.
		auto LowCrown = [&](FVector Offset, double Width, double HeightCm, FLinearColor Tint,
			bool bTaper, int32 Sides = 5)
		{
			const int32 Start=V.Num();
			const double Turn = Stream.FRand()*2*UE_DOUBLE_PI;
			for (int32 Row=0; Row<2; ++Row)
			{
				const double T = Row*0.58;
				const double Radius = Width*(bTaper ? 1.0-T : 1.0);
				for (int32 I=0; I<Sides; ++I)
				{
					const double A=Turn+2*UE_DOUBLE_PI*(I+0.2*Row)/Sides;
					const FVector Side(FMath::Cos(A),FMath::Sin(A),0);
					const double Jitter=Stream.FRandRange(.80f,1.20f);
					V.Add(Offset+D*(HeightCm*T)+Side*Radius*Jitter);
					N.Add((Side*.75+D*(.35+T)).GetSafeNormal());
					C.Add(Tint*float((.72+.38*T)*Jitter));
					if (Row==0)
					{
						const int32 A0=Start+I, B0=Start+(I+1)%Sides;
						Indices.Append({A0,A0+Sides,B0,B0,A0+Sides,B0+Sides});
					}
				}
			}
			V.Add(Offset+D*HeightCm);
			N.Add(D);
			C.Add(Tint*1.18f);
			const int32 Apex=V.Num()-1;
			const int32 RowStart=Start+Sides;
			for (int32 I=0; I<Sides; ++I)
			{
				Indices.Append({RowStart+I,Apex,RowStart+(I+1)%Sides});
			}
		};
		const int32 ClusterKind = Kind>=HorizonPlantBase ? Kind-HorizonPlantBase
			: (Kind>=FarPlantBase ? Kind-FarPlantBase
			: (Kind>=NearPlantKinds ? Kind-NearPlantKinds : INDEX_NONE));
		const bool bHorizon = Kind>=HorizonPlantBase;
		if (ClusterKind!=INDEX_NONE)
		{
			// Coarse prototypes are stands of trees spanning most of their
			// lattice cell, so the whole landscape reads as forest mosaic
			// instead of isolated dots: mid 36 m pitch (~25 m stand), far
			// 128 m (~110 m), horizon 256 m (~280 m). Individual tree heights
			// remain metre-scale once the instance scale of each tier is applied.
			const bool bFar = Kind>=FarPlantBase;
			const int32 Sides = bHorizon ? 4 : 5;
			const double Spread = bHorizon ? 5200.0 : (bFar ? 2350.0 : 1050.0);
			const double TurnJ = 2.399963; // golden angle
			auto StandOffset = [&](int32 J, double Start, double MinR, double MaxR)
			{
				const double A = Start + J * TurnJ;
				const double R = MinR + (MaxR - MinR) * FMath::Frac(0.5 + J * 0.6180339887);
				return FVector(FMath::Cos(A) * R, FMath::Sin(A) * R, 0);
			};
			if (ClusterKind==0)
			{
				// Broadleaf grove: rounded crowns scattered across the stand.
				const int32 Count = bHorizon ? 8 : (bFar ? 12 : 7);
				const double BaseR = bHorizon ? 330.0 : (bFar ? 270.0 : 175.0);
				const double BaseH = bHorizon ? 780.0 : (bFar ? 740.0 : 620.0);
				const double MinR = Spread * 0.32, MaxR = Spread * 0.78;
				for (int32 J=0; J<Count; ++J)
				{
					const FVector P = StandOffset(J, 0.4, MinR, MaxR);
					const FLinearColor Leaf=(J&1) ? FLinearColor(.075f,.18f,.045f) : FLinearColor(.11f,.24f,.055f);
					LowCrown(P, BaseR*(0.85+0.30*FMath::Frac(J*0.37)),
						BaseH+55.0*(J%3), Leaf, false, Sides);
				}
			}
			else if (ClusterKind==1)
			{
				// Conifer stand: narrow overlapping spires.
				const int32 Count = bHorizon ? 8 : (bFar ? 12 : 8);
				const double BaseR = bHorizon ? 250.0 : (bFar ? 210.0 : 135.0);
				const double BaseH = bHorizon ? 1050.0 : (bFar ? 980.0 : 840.0);
				const double MinR = Spread * 0.30, MaxR = Spread * 0.78;
				for (int32 J=0; J<Count; ++J)
				{
					const FVector P = StandOffset(J, 1.1, MinR, MaxR);
					LowCrown(P, BaseR*(0.85+0.30*FMath::Frac(J*0.41)),
						BaseH+60.0*(J%2), FLinearColor(.04f,.145f,.075f), true, Sides);
				}
			}
			else if (ClusterKind==2)
			{
				// Scrub / grass stand: low wide cushions.
				const int32 Count = bHorizon ? 7 : (bFar ? 10 : 6);
				const double BaseR = bHorizon ? 310.0 : (bFar ? 250.0 : 165.0);
				const double BaseH = bHorizon ? 230.0 : (bFar ? 190.0 : 135.0);
				const double MinR = Spread * 0.28, MaxR = Spread * 0.74;
				for (int32 J=0; J<Count; ++J)
				{
					const FVector P = StandOffset(J, 2.0, MinR, MaxR);
					LowCrown(P, BaseR*(0.85+0.30*FMath::Frac(J*0.33)),
						BaseH+25.0*(J%2), FLinearColor(.16f,.23f,.075f), false, Sides);
				}
			}
			else
			{
				// Wetland reed / sedge stand.
				const int32 Count = bHorizon ? 7 : (bFar ? 10 : 8);
				const double BaseR = bHorizon ? 95.0 : (bFar ? 80.0 : 35.0);
				const double BaseH = bHorizon ? 360.0 : (bFar ? 330.0 : 240.0);
				const double MinR = Spread * 0.26, MaxR = Spread * 0.72;
				for (int32 J=0; J<Count; ++J)
				{
					const FVector P = StandOffset(J, 2.9, MinR, MaxR);
					LowCrown(P, BaseR, BaseH+40.0*(J%3),
						FLinearColor(.16f,.25f,.07f), true, Sides);
				}
			}
		}
		else if (Kind==Reed)
		{
			// Wetland reeds and cattails: thin stalks with darker seed heads.
			const FLinearColor Stem(.16f,.27f,.075f);
			const FLinearColor Head(.34f,.23f,.075f);
			for (int32 J=0; J<7; ++J)
			{
				const double A=J*0.9;
				const FVector Side(FMath::Cos(A),FMath::Sin(A),0);
				const double H=175.0+Stream.FRandRange(-25.0,55.0);
				Crown(Side*(12.0+J*3.0)-D*12,11.0,H,Stem,true);
				if ((J&1)==0) { Crown(D*(H-24.0)+Side*(20.0+J*3.0),9.0,42.0,Head,false); }
			}
		}
		else if (Kind==Palm)
		{
			// Warm riparian / oasis palm: single curved trunk and a fan crown.
			const FLinearColor Trunk(.22f,.14f,.065f);
			const FLinearColor Frond(.075f,.23f,.05f);
			Crown(-D*55,19,590,Trunk,true);
			for (int32 J=0; J<7; ++J)
			{
				const double A=J*0.9;
				const FVector Side(FMath::Cos(A),FMath::Sin(A),0);
				Crown(D*540+Side*(55.0+15.0*(J&1)),46.0,125.0+18.0*(J%3),Frond,false);
			}
		}
		else if (Kind==Alpine)
		{
			// Low cold-climate cushion / dwarf scrub.
			Crown(-8*D,96,52,FLinearColor(.17f,.22f,.12f),false);
			Crown(-4*D,54,68,FLinearColor(.25f,.28f,.14f),true);
		}
		else if (Kind!=Shrub)
		{
			Crown(-D*65,26,820,FLinearColor(.14f,.075f,.033f),true);
			const FLinearColor Leaf = Kind==Conifer ? FLinearColor(.046f,.16f,.082f) : FLinearColor(.113f,.25f,.05f);
			for (int32 J=0; J<5; ++J)
			{
				const double A=J*2.4;
				const FVector Side(FMath::Cos(A),FMath::Sin(A),0);
				if (Kind==Conifer) { Crown(D*(160+J*143)+Side*15,223-J*31,340-J*16,Leaf,true); }
				else { Crown(D*(370+J*64)+Side*(J==4 ? 0 : 158),184,405,Leaf,false); }
			}
		}
		else { Crown(-14*D,81,85,FLinearColor(.16f,.23f,.069f),false); }

		FMeshDescription Desc;
		FStaticMeshAttributes Attr(Desc);
		Desc.SetNumUVChannels(1);
		Attr.Register();
		auto Positions=Attr.GetVertexPositions();
		auto Normals=Attr.GetVertexInstanceNormals();
		auto Tangents=Attr.GetVertexInstanceTangents();
		auto Signs=Attr.GetVertexInstanceBinormalSigns();
		auto Colors=Attr.GetVertexInstanceColors();
		auto UVs=Attr.GetVertexInstanceUVs();
		const FPolygonGroupID Group=Desc.CreatePolygonGroup();
		Attr.GetPolygonGroupMaterialSlotNames()[Group]=TEXT("Leaves");
		TArray<FVertexID> Vertices;
		for (const FVector& P : V)
		{
			const FVertexID Id=Desc.CreateVertex();
			Positions[Id]=FVector3f(P);
			Vertices.Add(Id);
		}
		for (int32 I=0; I<Indices.Num(); I+=3)
		{
			FVertexInstanceID Corners[3];
			for (int32 J=0; J<3; ++J)
			{
				const int32 K=Indices[I+J];
				const FVertexInstanceID Id=Desc.CreateVertexInstance(Vertices[K]);
				Corners[J]=Id;
				Normals[Id]=FVector3f(N[K]);
				FVector Tangent, Bitangent;
				N[K].FindBestAxisVectors(Tangent,Bitangent);
				Tangents[Id]=FVector3f(Tangent);
				Signs[Id]=1;
				Colors[Id]=FVector4f(C[K].R,C[K].G,C[K].B,1);
				UVs[Id]=FVector2f::ZeroVector;
			}
			Desc.CreateTriangle(Group,TArrayView<const FVertexInstanceID>(Corners,3));
		}
		auto* Mesh=NewObject<UStaticMesh>(GetTransientPackage(),NAME_None,RF_Transient);
		Mesh->SetStaticMaterials({FStaticMaterial(Leaves,TEXT("Leaves"))});
		UStaticMesh::FBuildMeshDescriptionsParams Params;
		Params.bFastBuild=true;
		Params.bMarkPackageDirty=false;
		Params.bCommitMeshDescription=false;
		Params.bBuildSimpleCollision=false;
		return Mesh->BuildFromMeshDescriptions({&Desc},Params) ? Mesh : nullptr;
	}
}

struct FCosmPlantField
{
	struct FCell
	{
		int32 Kind=INDEX_NONE;
		FPrimitiveInstanceId Instance;
		uint32 Seen=0;
	};
	struct FTier
	{
		// Includes negative samples so deterministic cell streams stay stable.
		TMap<FIntVector,FCell> Cells;
		FVector LastCenterM=FVector::ZeroVector;
		uint32 Revision=0;
		bool bValid=false;
	};
	FTier Near;
	FTier Mid;
	FTier Far;
	FTier Horizon;
	FVector AnchorM=FVector::ZeroVector;
	uint32 Revision=0;
	int32 NextTier=0;
};

void ACosmPlanetActor::ResetPlantField()
{
	PlantField.Reset();
	for (const auto& Batch : PlantBatches)
	{
		if (Batch) { Batch->DestroyComponent(); }
	}
	PlantBatches.Reset();
	PlantPatch->SetVisibility(false,true);
	LastPlantCellsSampled=LastPlantCellsReused=0;
}

int32 ACosmPlanetActor::GetVisiblePlantCount() const
{
	int32 Count=0;
	for (const auto& Batch : PlantBatches)
	{
		if (Batch && Batch->IsVisible() && !IsHidden()) { Count+=Batch->GetInstanceCount(); }
	}
	return Count;
}

void ACosmPlanetActor::UpdateVegetation()
{
	if (CVarCosmVegetation.GetValueOnGameThread() == 0)
	{
		if (PlantField.IsValid() || PlantBatches.Num() > 0)
		{
			ResetPlantField();
		}
		else if (PlantPatch && PlantPatch->IsVisible())
		{
			PlantPatch->SetVisibility(false, true);
		}
		return;
	}
	if (bFarShellOnly || bMapPreviewActive || !bArbiterDetailAllowed || bNearTerrainSuppressed
		|| !Sampler || !Geography || !CosmEcology::Enabled(*PlanetDefinition)) { PlantPatch->SetVisibility(false,true); return; }
	LastPlantCellsSampled=LastPlantCellsReused=0;
	UWorld* World = GetWorld();
	const auto* Origin = World ? World->GetSubsystem<UCosmOriginSubsystem>() : nullptr;
	if (!Origin || !Origin->GetFocusActor()) { PlantPatch->SetVisibility(false,true); return; }
	const auto* Clock = World->GetSubsystem<UCosmTimeSubsystem>();
	FVector FocusUniM;
	if (!Origin->ResolveFocusUniverseAt(Clock ? Clock->GetUniverseTime() : -1.0, FocusUniM)) { PlantPatch->SetVisibility(false,true); return; }
	const FVector Fixed = GetActorQuat().UnrotateVector(FocusUniM - GetUniversePosMeters());
	const double R = GetRadiusMeters();
	if (FMath::Abs(Fixed.Size()-R)>30000) { PlantPatch->SetVisibility(false,true); return; }
	const FVector Up = Fixed.GetSafeNormal();
	const double H = GetHeightAtDirMeters(Up);
	const double Clearance = Fixed.Size()-R-H;
	const bool bShowNear = Clearance >= -10.0 && Clearance <= 300.0;
	const bool bShowMid = Clearance >= -10.0 && Clearance <= 1200.0;
	const bool bShowFar = Clearance >= -10.0 && Clearance <= 3000.0;
	const bool bShowHorizon = Clearance >= -10.0 && Clearance <= 2000.0;
	if (!bShowFar)
	{
		for (const auto& Batch : PlantBatches)
		{
			if (Batch) { Batch->SetVisibility(false, false); }
		}
		PlantPatch->SetVisibility(false,true);
		return;
	}
	auto* Leaves = Cast<UMaterialInstanceDynamic>(PlantPatch->GetMaterial(0));
	if (!Leaves)
	{
		auto* Foliage = LoadObject<UMaterialInterface>(nullptr, TEXT("/Game/Cosm/Materials/Planet/M_Cosm_Foliage.M_Cosm_Foliage"));
		if (!Foliage) { return; }
		Leaves = PlantPatch->CreateDynamicMaterialInstance(0,Foliage);
		if (!Leaves) { return; }
	}
	if (!PlantField)
	{
		for (int32 Kind=0; Kind<PlantKinds; ++Kind)
		{
			UStaticMesh* Mesh=MakePlantMesh(Kind,Leaves);
			if (!Mesh) { ResetPlantField(); return; }
			auto* Batch=NewObject<UInstancedStaticMeshComponent>(this,NAME_None,RF_Transient);
			Batch->SetupAttachment(PlantPatch);
			Batch->SetMobility(EComponentMobility::Movable);
			Batch->SetCollisionEnabled(ECollisionEnabled::NoCollision);
			Batch->SetCanEverAffectNavigation(false);
			Batch->SetGenerateOverlapEvents(false);
			Batch->SetStaticMesh(Mesh);
			Batch->SetMaterial(0,Leaves);
			Batch->SetCastShadow(Kind < NearPlantKinds);
			Batch->SetRemoveSwap();
			Batch->RegisterComponent();
			PlantBatches.Add(Batch);
		}
		PlantField=MakeShared<FCosmPlantField>();
	}

	const double Sun = Up | GetActorQuat().UnrotateVector(-GetUniversePosMeters().GetSafeNormal());
	Leaves->SetScalarParameterValue(TEXT("Sunlit"), FMath::SmoothStep(-.08,.4,Sun));
	if (!PlantPatch->IsVisible()) { PlantPatch->SetVisibility(true,true); }
	for (int32 Kind=0; Kind<PlantBatches.Num(); ++Kind)
	{
		auto* Batch=PlantBatches[Kind].Get();
		if (!Batch) { continue; }
		const bool bVisible = Kind < NearPlantKinds ? bShowNear
			: (Kind < FarPlantBase ? bShowMid
			: (Kind < HorizonPlantBase ? bShowFar : bShowHorizon));
		if (Batch->IsVisible() != bVisible) { Batch->SetVisibility(bVisible, false); }
	}
	const FVector Center = Up*R;
	const FVector SurfaceAnchor = Up*(R+H);
	FCosmPlantField& Field=*PlantField;
	// Re-anchor infrequently for float precision. A map rebase or a body spin
	// changes only the parent transform, never the local lattice coordinates.
	// The 8 km threshold keeps the 6 km horizon tier inside precise local space.
	const bool bAnchorReset = Field.Revision == 0
		|| FVector::DistSquared(SurfaceAnchor,Field.AnchorM) > 8000.0*8000.0;
	if (bAnchorReset)
	{
		for (const auto& Batch : PlantBatches)
		{
			if (Batch) { Batch->ClearInstances(); }
		}
		auto ResetTier = [](FCosmPlantField::FTier& Tier)
		{
			Tier.Cells.Reset();
			Tier.LastCenterM = FVector::ZeroVector;
			Tier.Revision = 0;
			Tier.bValid = false;
		};
		ResetTier(Field.Near);
		ResetTier(Field.Mid);
		ResetTier(Field.Far);
		ResetTier(Field.Horizon);
		Field.AnchorM = SurfaceAnchor;
		Field.Revision = 1;
		Field.NextTier = 0;
		PlantPatch->SetRelativeLocation(Field.AnchorM*100);
	}
	const bool bNearDue = bShowNear && (!Field.Near.bValid
		|| FVector::DistSquared(Center,Field.Near.LastCenterM) >= 25.0*25.0);
	const bool bMidDue = bShowMid && (!Field.Mid.bValid
		|| FVector::DistSquared(Center,Field.Mid.LastCenterM) >= 80.0*80.0);
	const bool bFarDue = bShowFar && (!Field.Far.bValid
		|| FVector::DistSquared(Center,Field.Far.LastCenterM) >= 250.0*250.0);
	const bool bHorizonDue = bShowHorizon && (!Field.Horizon.bValid
		|| FVector::DistSquared(Center,Field.Horizon.LastCenterM) >= 600.0*600.0);
	if (!bNearDue && !bMidDue && !bFarDue && !bHorizonDue)
	{
		return;
	}
	TRACE_CPUPROFILER_EVENT_SCOPE(CosmVegetationUpdate);
	const FCosmPlanetEcologyField* EcoField=Geography->GetEcologyField();
	if (!EcoField && Geography) { EcoField=Geography->EnsureEcologyField().Get(); }

	auto UpdateTier = [&](FCosmPlantField::FTier& Tier, uint32 Salt, double Pitch,
		double RangeMinM, double RangeMaxM, int32 HalfExtentOverride, int32 KindBase,
		bool bNearTier, bool bMidTier, double SizeMin, double SizeMax)
	{
		++Tier.Revision;
		Tier.LastCenterM = Center;
		Tier.bValid = true;
		TArray<FIntVector> Added[PlantKinds];
		TArray<FTransform> Poses[PlantKinds];
		TArray<FPrimitiveInstanceId> Removed[PlantKinds];
		const double RangeMinSq = RangeMinM * RangeMinM;
		CosmPlantGrid::VisitLattice(Center, R, Pitch, RangeMaxM,
			[&](const FIntVector& Id, const FVector& Anchor)
		{
			if ((Anchor - Center).SizeSquared() < RangeMinSq) { return; }
			if (auto* Existing = Tier.Cells.Find(Id))
			{
				Existing->Seen = Tier.Revision;
				++LastPlantCellsReused;
				return;
			}
			auto& Entry = Tier.Cells.Add(Id);
			Entry.Seen = Tier.Revision;
			++LastPlantCellsSampled;
			const uint32 MasterSeed = uint32(PlanetDefinition->Recipe.Resolve(0));
			const uint32 Seed = Salt == 0u ? MasterSeed : (MasterSeed ^ Salt);
			FRandomStream Stream(int32(CosmEcology::CellSeed(int32(Seed), Id)));
			const double Jitter = bNearTier ? 4.0 : (bMidTier ? Pitch * 0.35 : Pitch * 0.40);
			const FVector D = (Anchor + Stream.VRand() * Jitter).GetSafeNormal();
			if (!bNearTier)
			{
				FCosmEcologySample EcoSample;
				const bool bEco = EcoField && EcoField->SampleDir(D, EcoSample);
				const double Roll = Stream.FRand();
				if (bEco)
				{
					if (EcoSample.HeightM <= 0.0) { return; }
					const auto Habitat = CosmEcology::Evaluate(*PlanetDefinition,
						D * R, EcoSample.HeightM, EcoSample.TempC,
						EcoSample.Moisture01, EcoSample.Slope01, &EcoSample);
					// Coarse tiers represent stands; grazing cover alone does
					// not spawn them, so open grassland stays clean while
					// forest and wetland form continuous canopy mosaics.
					const double Presence = FMath::Clamp(
						Habitat.Trees + Habitat.Wetland * 0.65 + Habitat.Marsh * 0.35,
						0.0, 1.0);
					if (Roll > Presence) { return; }
					const double Height = GetHeightAtDirMeters(D);
					const double Alt = Height - PlanetDefinition->SeaLevelMeters;
					if (PlanetDefinition->bHasOcean && Alt <= 0.0) { return; }
					const double Size = Stream.FRandRange(float(SizeMin), float(SizeMax));
					const double Turn = Stream.FRand() * 2.0 * UE_DOUBLE_PI;
					int32 Kind = KindBase;
					if (Habitat.Wetland > 0.30f || Habitat.Marsh > 0.30f)
					{
						Kind = KindBase + 3;
					}
					else if (Habitat.Trees > 0.22f)
					{
						Kind = KindBase + (Habitat.Cold > 0.45f ? 1 : 0);
					}
					else
					{
						Kind = KindBase + 2;
					}
					Entry.Kind = Kind;
					const FVector Root = (D * (R + Height) - Field.AnchorM) * 100.0;
					const FQuat Orientation = FQuat::FindBetweenNormals(FVector::UpVector, D)
						* FQuat(FVector::UpVector, Turn);
					FVector Scale(Size, Size, Size);
					if (Kind == KindBase + 3)
					{
						Scale.Z *= 1.0 + 55.0 * FMath::Clamp(Habitat.Marsh, 0.0f, 1.0f) / 85.0;
					}
					Added[Kind].Add(Id);
					Poses[Kind].Emplace(Orientation, Root, Scale);
					return;
				}
			}
			// Near tier (or fallback when no field exists): exact per-plant
			// placement with the original random draw order.
			const double Height = GetHeightAtDirMeters(D);
			const double Alt = Height - PlanetDefinition->SeaLevelMeters;
			if (PlanetDefinition->bHasOcean && Alt <= 0.0) { return; }
			double Temp = 0.0, Moist = 0.0;
			Geography->EvalClimate(D, Alt, Temp, Moist);
			FCosmEcologySample EcoSample;
			const bool bEco = EcoField && EcoField->SampleDir(D, EcoSample);
			if (bEco && EcoSample.Lake01 > 0.35) { return; }
			const double Roll = Stream.FRand();
			const auto Habitat = CosmEcology::Evaluate(*PlanetDefinition, D * R, Alt, Temp, Moist,
				CosmPlanetVisual::ShellSlope(*PlanetDefinition, *Sampler, D, false),
				bEco ? &EcoSample : nullptr);
			const bool Tree = Roll < Habitat.Trees;
			if (!Tree && Roll > Habitat.Trees + Habitat.Grass + Habitat.Marsh) { return; }
			const double Size = bNearTier ? Stream.FRandRange(0.7f, 1.3f)
				: Stream.FRandRange(float(SizeMin), float(SizeMax));
			const double Turn = Stream.FRand() * 2.0 * UE_DOUBLE_PI;
			int32 Kind = Shrub;
			if (Tree)
			{
				// Preserve the pre-instancing tree choice after the old trunk's
				// 3 rings of 9 vertices, each of which consumed two random draws.
				for (int32 Draw = 0; Draw < 54; ++Draw) { Stream.FRand(); }
				const bool bWarmRiparian = bEco && EcoSample.TempC >= 12.0
					&& EcoSample.River01 >= 0.10 && Habitat.Arid >= 0.12f;
				if (bWarmRiparian) { Kind = Palm; }
				else { Kind = Stream.FRand() < Habitat.Cold ? Conifer : Broadleaf; }
			}
			else if (Habitat.Wetland > 0.20f || Habitat.Marsh > 0.20f)
			{
				Kind = Reed;
			}
			else if (Habitat.Cold > 0.50f && Habitat.Trees < 0.10f)
			{
				Kind = Alpine;
			}
			const FVector Root = (D * (R + Height) - Field.AnchorM) * 100.0;
			const FQuat Orientation = FQuat::FindBetweenNormals(FVector::UpVector, D)
				* FQuat(FVector::UpVector, Turn);
			FVector Scale(Size, Size, Size);
			if (!Tree)
			{
				if (Kind == Reed) { Scale = FVector(Size * 0.85, Size * 0.85, Size * (1.0 + 95.0 * Habitat.Marsh / 85.0)); }
				else if (Kind == Alpine) { Scale = FVector(Size * 1.25, Size * 1.25, Size * 0.45); }
				else { Scale = FVector(Size, Size, Size * (1.0 + 95.0 * Habitat.Marsh / 85.0)); }
			}
			if (!bNearTier)
			{
				// Collapse the six near species into the four cluster meshes:
				// broadleaf/palm, conifer/alpine, shrub, reed.
				Kind = KindBase + (Kind == Reed ? 3 : Kind == Conifer || Kind == Alpine ? 1
					: Kind == Broadleaf || Kind == Palm ? 0 : 2);
			}
			Entry.Kind = Kind;
			Added[Kind].Add(Id);
			Poses[Kind].Emplace(Orientation, Root, Scale);
		}, HalfExtentOverride);
		for (auto It = Tier.Cells.CreateIterator(); It; ++It)
		{
			const auto& Cell = It.Value();
			if (Cell.Seen == Tier.Revision) { continue; }
			if (Cell.Kind != INDEX_NONE) { Removed[Cell.Kind].Add(Cell.Instance); }
			It.RemoveCurrent();
		}
		for (int32 Kind = 0; Kind < PlantKinds; ++Kind)
		{
			if (!PlantBatches.IsValidIndex(Kind) || !PlantBatches[Kind]) { continue; }
			if (!Removed[Kind].IsEmpty()) { PlantBatches[Kind]->RemoveInstancesById(Removed[Kind], false); }
			if (Added[Kind].IsEmpty()) { continue; }
			const auto Ids = PlantBatches[Kind]->AddInstancesById(Poses[Kind], false, false);
			for (int32 I = 0; I < Ids.Num(); ++I)
			{
				Tier.Cells.FindChecked(Added[Kind][I]).Instance = Ids[I];
			}
		}
	};

	if (bNearDue)
	{
		UpdateTier(Field.Near, 0u, CosmPlantGrid::PitchM, 0.0, CosmPlantGrid::RangeM,
			CosmPlantGrid::HalfExtent, 0, true, false, 0.7, 1.3);
	}
	// Refresh at most one coarse tier per frame, round-robin, so first load and
	// fast travel spread the sampling cost instead of stalling a single frame.
	const bool bCoarseDue[3] = {bMidDue, bFarDue, bHorizonDue};
	for (int32 Pass = 0; Pass < 3; ++Pass)
	{
		const int32 Which = (Field.NextTier + Pass) % 3;
		if (!bCoarseDue[Which]) { continue; }
		if (Which == 0)
		{
			UpdateTier(Field.Mid, 0x51ed270bu, 36.0, 80.0, 520.0, 0, MidBroadleaf, false, true, 0.85, 1.25);
		}
		else if (Which == 1)
		{
			UpdateTier(Field.Far, 0x9e3779b9u, 128.0, 420.0, 1900.0, 0, FarBroadleaf, false, false, 1.45, 1.95);
		}
		else
		{
			UpdateTier(Field.Horizon, 0x85ebca6bu, 256.0, 1700.0, 6000.0, 0, HorizonBroadleaf, false, false, 1.55, 2.05);
		}
		Field.NextTier = (Which + 1) % 3;
		break;
	}
}
