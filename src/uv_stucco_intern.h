/* 
SPDX-FileCopyrightText: 2025 Caleb Dawson
SPDX-License-Identifier: Apache-2.0
*/

#pragma once

#include <stdint.h>
#include <stdbool.h>

#include <pixenals_alloc_utils.h>
#include <pixenals_error_utils.h>

#include <mesh.h>
#include <usg.h>
#include <types.h>
#include <map.h>
#include <pixenals_structs.h>
#include <in_piece.h>
#include <cark_stages.h>


#ifdef NDEBUG
#ifdef WIN32
#define STUC_FORCE_INLINE __forceinline
#else
#define STUC_FORCE_INLINE __attribute__((always_inline)) static inline
#endif
#else
#define STUC_FORCE_INLINE static inline
#endif

//#define STUC_USE_SUB_ISLANDS
#define CARK_STAGE_END(cark, stage) \
	carkOutStageEnd(&(cark).ctx, (cark).stageHandleArr[stage], true)
#define CARK_LOG_START(cark, thread, stage, structIdx, inst, idx, logHandle) \
	carkOutLogStart(\
		&(cark).ctx,\
		thread,\
		(cark).stageHandleArr[stage],\
		structIdx,\
		inst,\
		idx,\
		&(logHandle)\
	)
#define CARK_INST_ADD(cark, thread, stage, structIdx) \
	carkOutInstAdd(\
		&(cark).ctx,\
		thread,\
		(cark).stageHandleArr[stage],\
		structIdx\
	)

extern I32 stucStageStructCountArr[STUC_STAGE_ENUM_COUNT];

typedef struct PartInfoArr {
	PixtyValidIdx8 redirArr[INT8_MAX + 1];
	Mesh *pArr;
	I32 size;
	I32 count;
} PartInfoArr;

typedef struct MapToMeshBasic {
	PartInfoArr partArr;
	StucCtx *pCtx;
	const Mesh *pInMesh;
	const StucInIslandArr *pInIslands;
	const StucMap *pMap;
	InFaceTable *pInFaceTable;
	const StucBlendOptArr *pOptArr;
	I32 inFaceSize;
	StucWMode wMode;
	const F32 wScale;
	const F32 receiveLen;
	const bool scaleMapUv;
	const bool splitParts;
	const I8 maskIdx;
} MapToMeshBasic;

typedef struct OutBufIdx {
	FaceCorner corner;
	I32 mergedVert;
} OutBufIdx;

typedef struct OutBufIdxArr {
	OutBufIdx *pArr;
	I32 size;
	I32 count;
} OutBufIdxArr;

typedef struct BufOutRange {
	I32 rangeIdx;
	I32 bufMesh;
	bool clip;
} BufOutRange;

typedef struct BufOutRangeTable {
	BufOutRange *pTable;
	Range *pArr;
	I32 size;
	I32 count;
} BufOutRangeTable;

typedef struct RangeArr {
	PixtyRange *pArr;
	I32 size;
	I32 count;
} RangeArr;

StucErr stucBuildTangentsForInPieces(
	StucCtx *pCtx,
	I32 threadId,
	Mesh *pInMesh,
	const BufMeshArr *pBufMeshArr, const BufMeshArr *pBufMeshClipArr,
	PixuctHTable *pMergeTable
);
StucErr stucBuildTangents(void *pArgs);
StucErr stucBuildTangentsForTris(StucCtx *pCtx, Mesh *pMesh);

StucErr stucAllocOutMesh(
	MapToMeshBasic *pBasic
	//, I32 snappedVerts
);
void stucAddVertsToOutMesh(
	MapToMeshBasic *pBasic,
	PixuctHTable *pMergeTable,
	I32 vertAllocIdx
);
void stucAddFacesAndCornersToOutMesh(
	MapToMeshBasic *pBasic,
	StucCark *pCark,
	const BufMeshArr *pBufMeshArr,
	PixuctHTable *pMergeTable,
	OutBufIdxArr *pOutBufIdxArr,
	BufOutRangeTable *pBufOutTable,
	bool clip
);
