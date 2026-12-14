#include "CosmResources.h"

namespace
{
	FCosmResourceType MakeType(FName Id, const TCHAR* Name, ECosmResourceUnit Unit, double DensityKgPerUnit)
	{
		FCosmResourceType Type;
		Type.Id = Id;
		Type.DisplayName = FText::FromString(Name);
		Type.Unit = Unit;
		Type.DensityKgPerUnit = DensityKgPerUnit;
		return Type;
	}

	TArray<FCosmResourceType>& Types()
	{
		static TArray<FCosmResourceType> Registry;
		if (Registry.IsEmpty())
		{
			Registry.Add(MakeType(TEXT("LFO"), TEXT("Liquid Fuel/Oxidizer"), ECosmResourceUnit::Kilogram, 1.0));
			Registry.Add(MakeType(TEXT("MONO"), TEXT("Monopropellant"), ECosmResourceUnit::Kilogram, 1.0));
			Registry.Add(MakeType(TEXT("EC"), TEXT("Electric Charge"), ECosmResourceUnit::ElectricCharge, 1.0));
		}
		return Registry;
	}

	bool IsPositiveFinite(double Value)
	{
		return FMath::IsFinite(Value) && Value > 0.0;
	}
}

double FCosmResourceContainer::Add(double Requested)
{
	if (!IsPositiveFinite(Requested) || !FMath::IsFinite(Capacity))
	{
		return 0.0;
	}
	const double Added = FMath::Min(Requested, GetFree());
	Amount = FMath::Clamp(Amount + Added, 0.0, FMath::Max(0.0, Capacity));
	return Added;
}

double FCosmResourceContainer::Remove(double Requested)
{
	if (!IsPositiveFinite(Requested) || !FMath::IsFinite(Amount))
	{
		return 0.0;
	}
	const double Removed = FMath::Min(Requested, FMath::Max(0.0, Amount));
	Amount = FMath::Clamp(Amount - Removed, 0.0, FMath::Max(0.0, Capacity));
	return Removed;
}

double FCosmResourceContainer::TransferTo(FCosmResourceContainer& To, double Requested)
{
	if (this == &To || TypeId != To.TypeId)
	{
		return 0.0;
	}
	// Limiting by both sides in one step keeps the total constant even when the
	// request exceeds either the donor supply or the receiver's free space.
	const double Movable = FMath::Min(FMath::Max(0.0, Amount), To.GetFree());
	const double Moved = FMath::Min(FMath::Max(0.0, Requested), Movable);
	if (!IsPositiveFinite(Moved))
	{
		return 0.0;
	}
	Amount -= Moved;
	To.Amount += Moved;
	return Moved;
}

const FCosmResourceType* CosmResources::FindType(FName Id)
{
	return Types().FindByPredicate([Id](const FCosmResourceType& Type)
	{
		return Type.Id == Id;
	});
}

const TArray<FCosmResourceType>& CosmResources::GetTypes()
{
	return Types();
}

bool CosmResources::RegisterType(const FCosmResourceType& Type)
{
	if (!Type.IsValid() || FindType(Type.Id))
	{
		return false;
	}
	Types().Add(Type);
	return true;
}

FName CosmResources::LFO()
{
	return FName(TEXT("LFO"));
}

FName CosmResources::Mono()
{
	return FName(TEXT("MONO"));
}

FName CosmResources::EC()
{
	return FName(TEXT("EC"));
}

double CosmResources::TransferAmount(
	double FromAmount, double ToAmount, double ToCapacity, double Requested,
	double& OutFromAmount, double& OutToAmount)
{
	OutFromAmount = FromAmount;
	OutToAmount = ToAmount;
	if (!IsPositiveFinite(Requested) || !FMath::IsFinite(FromAmount) || !FMath::IsFinite(ToAmount)
		|| !FMath::IsFinite(ToCapacity) || ToCapacity < 0.0 || ToAmount < 0.0)
	{
		return 0.0;
	}
	FCosmResourceContainer From;
	From.TypeId = FName(TEXT("Transfer"));
	From.Amount = FMath::Max(0.0, FromAmount);
	From.Capacity = FMath::Max(From.Amount, 0.0);
	FCosmResourceContainer To;
	To.TypeId = From.TypeId;
	To.Amount = FMath::Clamp(ToAmount, 0.0, ToCapacity);
	To.Capacity = ToCapacity;
	const double Moved = From.TransferTo(To, Requested);
	OutFromAmount = From.Amount;
	OutToAmount = To.Amount;
	return Moved;
}

FCosmResourceContainer CosmResources::MakeContainer(FName TypeId, double Capacity, double Amount)
{
	FCosmResourceContainer Container;
	Container.TypeId = TypeId;
	Container.Capacity = FMath::Max(0.0, Capacity);
	Container.Amount = FMath::Clamp(Amount, 0.0, Container.Capacity);
	return Container;
}

void CosmResources::SumAmount(
	TConstArrayView<FCosmResourceContainer> Containers, FName TypeId,
	double& OutAmount, double& OutCapacity)
{
	OutAmount = 0.0;
	OutCapacity = 0.0;
	for (const FCosmResourceContainer& Container : Containers)
	{
		if (Container.TypeId != TypeId || !FMath::IsFinite(Container.Amount) || !FMath::IsFinite(Container.Capacity))
		{
			continue;
		}
		OutAmount += Container.Amount;
		OutCapacity += Container.Capacity;
	}
}

bool CosmResources::AreConsistent(TConstArrayView<FCosmResourceContainer> Containers)
{
	for (const FCosmResourceContainer& Container : Containers)
	{
		const bool bFinite = FMath::IsFinite(Container.Amount) && FMath::IsFinite(Container.Capacity);
		const bool bInRange = Container.Amount >= 0.0 && Container.Capacity >= 0.0
			&& Container.Amount <= Container.Capacity + 1.0e-6;
		if (!bFinite || !bInRange || !Container.IsValid())
		{
			return false;
		}
	}
	return true;
}
