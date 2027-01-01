#pragma once

#include "CoreMinimal.h"

/**
 * Runtime articulation table for the F/A-18D Hornet.
 *
 * The descriptors are generated from Art/CF25R/fa18d/fa18d_articulation.json
 * by Tools/PartStudio/generate_fa18d_articulation_table.py.  Each entry maps
 * one imported local-pivot mesh (SM_fa18d_p_*) onto the animated source group
 * and a channel value produced by AVessel:
 *   relative transform = RestLocal * Delta(channel value)
 * Rotations turn about the component-local Axis by Gain*value degrees;
 * translations move by TransCm*value along the component-local direction
 * (rest orientation is applied by the caller).
 */
namespace CosmFA18DArticulation
{
	enum EChannel : uint8
	{
		AileronL = 0, AileronR, FlapL, FlapR, Slat, StabilatorL, StabilatorR,
		RudderL, RudderR, SpeedBrake, Retract, DoorMain, DoorNose, PreDoorMain,
		PreDoorNose, Truck, Oleo, Steer, Canopy, Ladder, Hook, WingFold, Nozzle,
		Rotor, WheelSpin, LaunchBarRetract, Count
	};

	struct FComponentDesc
	{
		const TCHAR* Id;
		const TCHAR* Asset;
		int32 Parent;             // previous descriptor index, -1 = body root
		double RestLocCm[3];
		double RestQuat[4];       // x, y, z, w (UE component-local rest rotation)
		uint8 Channel;            // EChannel
		uint8 bTrans;             // 0 = local rotation, 1 = local translation
		double Axis[3];           // local rotation axis when bTrans == 0
		double Gain;              // degrees per channel unit when bTrans == 0
		double TransCm[3];        // local cm per channel unit when bTrans == 1
	};
}
