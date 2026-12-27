#pragma once

#include "CoreMinimal.h"

class UPartDefinition;

/**
 * Code-defined KSP-style part catalog for a 2000 km home world.
 *
 * The catalog is the data seam: the assembler places catalog parts by id,
 * the aero solver reads their dimensions and wing data, and a future VAB UI
 * can list GetPartIds() without hard-coding any numbers.
 */
namespace CosmPartCatalog
{
	/** Creates a new transient part definition for this id (null if unknown). */
	COSMVESSEL_API UPartDefinition* CreatePart(UObject* Outer, FName PartId);

	/** Seed unconfigured stock and demo hardware after its physical and functional specs are set. */
	COSMVESSEL_API void ConfigureThermalDefaults(UPartDefinition& Part);

	/** Bind a named stock mesh to a code-generated definition, retaining its own ID and physics. */
	COSMVESSEL_API void BindGeneratedVisual(UPartDefinition& Part, FName MeshId);

	/** All catalog part ids, grouped roughly by category. */
	COSMVESSEL_API const TArray<FName>& GetPartIds();

	/** One-line spec for logs / the VAB catalog list. */
	COSMVESSEL_API FString Describe(const UPartDefinition& Part);
}
