/* 
SPDX-FileCopyrightText: 2025 Caleb Dawson
SPDX-License-Identifier: Apache-2.0
*/

#include <merge_and_snap.h>
#include <map.h>
#include <job.h>
#include <utils.h>
#include <attrib_utils.h>

static
I32 bufMeshArrGetVertCount(const BufMeshArr *pBufMeshes) {
	I32 total = 0;
	for (I32 i = 0; i < pBufMeshes->count; ++i) {
		total += pBufMeshes->pArr[i].inOrMapVerts.count;
		total += pBufMeshes->pArr[i].onEdgeVerts.count;
		total += pBufMeshes->pArr[i].overlapVerts.count;
		total += pBufMeshes->pArr[i].intersectVerts.count;
	}
	return total;
}

void stucVertMergeTableInit(
	const MapToMeshBasic *pBasic,
	const BufMeshArr *pBufMeshArr,
	const BufMeshArr *pBufMeshClipArr,
	PixuctHTable *pTable
) {
	I32 vertTotal = bufMeshArrGetVertCount(pBufMeshArr);
	vertTotal += bufMeshArrGetVertCount(pBufMeshClipArr);
	PIX_ERR_ASSERT(
		"mapToMesh should have returned before this func if empty",
		vertTotal > 0
	);
	pixuctHTableInit(
		&pBasic->pCtx->alloc,
		pTable,
		vertTotal / 4 + 1,
		(I32Arr){
			.pArr = (I32[]) {sizeof(VertMerge), sizeof(VertMergeIntersect)},
			.count = 2
		},
		NULL,
		NULL,
		true
	);
}

static
void mergeTableEntryInit(
	void *pUserData,
	PixuctHTableEntryCore *pEntryCore,
	const void *pKeyData,
	void *pInitInfo,
	I32 linIdx
) {
	VertMerge *pEntry = (VertMerge *)pEntryCore;
	const MergeTableKey *pKey = pKeyData;
	pEntry->key = *pKey;
	pEntry->linIdx = linIdx;
	pEntry->cornerCount = 1;
	VertMergeCorner *pBufCorner = pInitInfo;
	pEntry->bufCorner = *pBufCorner;
}

static
void initInOrMapKey(
	const MapToMeshBasic *pBasic,
	I32 mapFace,
	const MergeTableInitInfoVert *pInitInfoVert,
	MergeTableKey *pKey
) {
	switch (pInitInfoVert->inOrMap.in.type) {
		case STUC_BUF_VERT_SUB_TYPE_IN: {
			pKey->type = STUC_BUF_VERT_SUB_TYPE_IN;
			const InVert *pVert = &pInitInfoVert->inOrMap.in;
			FaceCorner inCorner = {.face = pVert->inFace, .corner = pVert->inCorner};
			pKey->key.inOrMap.in.inVert =
				stucGetMeshVert(&pBasic->pInMesh->core, inCorner);
			pKey->key.inOrMap.in.mapFace = mapFace;
			break;
		}
		case STUC_BUF_VERT_SUB_TYPE_MAP: {
			pKey->type = STUC_BUF_VERT_SUB_TYPE_MAP;
			const MapVert *pVert = &pInitInfoVert->inOrMap.map;
			FaceCorner mapCorner = {.face = mapFace, .corner = pVert->mapCorner};
			pKey->key.inOrMap.map.mapVert =
				stucGetMeshVert(&pBasic->pMap->pMesh->core, mapCorner);
			pKey->key.inOrMap.map.inFace = pVert->inFace;
			break;
		}
		default:
			PIX_ERR_ASSERT("invalid in-or-map buf vert type", false);
	}
}

static
void initOnEdgeKey(
	const MapToMeshBasic *pBasic,
	I32 mapFace,
	const MergeTableInitInfoVert *pInitInfoVert,
	MergeTableKey *pKey
) {
	switch (pInitInfoVert->onEdge.in.type) {
		case STUC_BUF_VERT_SUB_TYPE_EDGE_IN: {
			pKey->type = STUC_BUF_VERT_SUB_TYPE_EDGE_IN;
			const EdgeInVert *pVert = &pInitInfoVert->onEdge.in;
			FaceCorner inCorner = {.face = pVert->inFace, .corner = pVert->inCorner};
			pKey->key.onEdge.in.inVert =
				stucGetMeshVert(&pBasic->pInMesh->core, inCorner);
			FaceCorner mapCorner = {.face = mapFace, .corner = pVert->mapCorner};
			pKey->key.onEdge.in.mapEdge =
				(U64)stucGetMeshEdge(&pBasic->pMap->pMesh->core, mapCorner);
			break;
		}
		case STUC_BUF_VERT_SUB_TYPE_EDGE_MAP: {
			pKey->type = STUC_BUF_VERT_SUB_TYPE_EDGE_MAP;
			const EdgeMapVert *pVert = &pInitInfoVert->onEdge.map;
			FaceCorner mapCorner = {.face = mapFace, .corner = pVert->mapCorner};
			pKey->key.onEdge.map.mapVert =
				stucGetMeshVert(&pBasic->pMap->pMesh->core, mapCorner);
			FaceCorner inCorner = {.face = pVert->inFace, .corner = pVert->inCorner};
			pKey->key.onEdge.map.inEdge =
				(U64)stucGetMeshEdge(&pBasic->pInMesh->core, inCorner);
			break;
		}
		default:
			PIX_ERR_ASSERT("invalid edge buf vert type", false);
	}
}

static
void mergeTableInitKey(
	const MapToMeshBasic *pBasic,
	V2_I16 tile,
	I32 mapFace,
	BufVertType type,
	const MergeTableInitInfoVert *pInitInfoVert,
	MergeTableKey *pKey
) {
	*pKey = (MergeTableKey) {
		.type = type,
		.tile = tile
	};
	switch (type) {
		case STUC_BUF_VERT_IN_OR_MAP:
			initInOrMapKey(pBasic, mapFace, pInitInfoVert, pKey);
			break;
		case STUC_BUF_VERT_ON_EDGE:
			initOnEdgeKey(pBasic, mapFace, pInitInfoVert, pKey);
			break;
		case STUC_BUF_VERT_OVERLAP: {
			const OverlapVert *pVert = &pInitInfoVert->overlap;
			FaceCorner inCorner = {.face = pVert->inFace, .corner = pVert->inCorner};
			FaceCorner mapCorner = {.face = mapFace, .corner = pVert->mapCorner};
			pKey->key.overlap.inVert = stucGetMeshVert(&pBasic->pInMesh->core, inCorner);
			pKey->key.overlap.mapVert = stucGetMeshVert(&pBasic->pMap->pMesh->core, mapCorner);
			break;
		}
		case STUC_BUF_VERT_INTERSECT: {
			const IntersectVert *pVert = &pInitInfoVert->intersect;
			FaceCorner inCorner = {.face = pVert->inFace, .corner = pVert->inCorner};
			FaceCorner mapCorner = {.face = mapFace, .corner = pVert->mapCorner};
			pKey->key.intersect.inEdge = stucGetMeshEdge(&pBasic->pInMesh->core, inCorner);
			pKey->key.intersect.mapEdge = stucGetMeshEdge(&pBasic->pMap->pMesh->core, mapCorner);
			break;
		}
		default:
			PIX_ERR_ASSERT("invalid vert type", false);
	}
}

static
MergeTableInitInfoVert mergeTableGetBufVert(const BufMesh *pBufMesh, FaceCorner corner) {
	BufFace bufFace = pBufMesh->faces.pArr[corner.face];
	BufCorner bufCorner = pBufMesh->corners.pArr[bufFace.start + corner.corner];
	switch (bufCorner.type) {
		case STUC_BUF_VERT_IN_OR_MAP:
			return (MergeTableInitInfoVert) {
				.inOrMap = pBufMesh->inOrMapVerts.pArr[bufCorner.vert]
			};
		case STUC_BUF_VERT_ON_EDGE:
			return (MergeTableInitInfoVert) {
				.onEdge = pBufMesh->onEdgeVerts.pArr[bufCorner.vert]
			};
		case STUC_BUF_VERT_OVERLAP:
			return (MergeTableInitInfoVert) {
				.overlap = pBufMesh->overlapVerts.pArr[bufCorner.vert]
			};
		case STUC_BUF_VERT_INTERSECT:
			return (MergeTableInitInfoVert) {
				.intersect = pBufMesh->intersectVerts.pArr[bufCorner.vert]
			};
		default:
			PIX_ERR_ASSERT("invalid buf vert type", false);
			return (MergeTableInitInfoVert) {0};
	}
}

static
void mergeTableAddVert(
	PixuctHTable *pTable,
	const MergeTableKey *pKey,
	VertMergeCorner *pInitInfo,
	Mesh *pOutMesh
) {
	VertMerge *pEntry = NULL;
	SearchResult result = pixuctHTableGet(
		pTable,
		pKey->type == STUC_BUF_VERT_INTERSECT,
		pKey,
		(void **)&pEntry,
		true,
		pInitInfo,
		NULL,
		mergeTableMakeKey, NULL, mergeTableEntryInit, mergeTableEntryCmp
	);
	PIX_ERR_ASSERT("", result == PIX_SEARCH_ADDED || result == PIX_SEARCH_FOUND);
	if (result == PIX_SEARCH_FOUND) {
		pEntry->cornerCount++;
	}
	else {
		++pOutMesh->vertBufSize;
	}
}

void stucMergeTableGetVertKey(
	const MapToMeshBasic *pBasic,
	V2_I16 tile,
	const BufMesh *pBufMesh,
	I32 mapFace,
	FaceCorner bufCorner,
	MergeTableKey *pKey
) {
	MergeTableInitInfoVert vertInfo = mergeTableGetBufVert(pBufMesh, bufCorner);
	mergeTableInitKey(
		pBasic,
		tile,
		mapFace,
		bufMeshGetType(pBufMesh, bufCorner),
		&vertInfo,
		pKey
	);
	pKey->part = stucPartGet(pBasic, mapFace);
}

static
void mergeTableAddVerts(
	const MapToMeshBasic *pBasic,
	const BufMeshArr *pBufMeshArr,
	bool clipped,
	I32 bufMeshIdx,
	FaceCorner bufCorner,
	PixuctHTable *pTable,
	Mesh *pOutMesh
) {
	const BufMesh *pBufMesh = pBufMeshArr->pArr + bufMeshIdx;
	I32 bufCornerIdx = pBufMesh->faces.pArr[bufCorner.face].start + bufCorner.corner;
	VertMergeCorner initInfo = {
		.pBufCorner = pBufMesh->corners.pArr + bufCornerIdx,
		.corner = bufCorner,
		.bufMesh = bufMeshIdx,
		.clipped = clipped
	};
	MergeTableKey key = {0};
	I32 mapFace = pBufMesh->faces.pArr[bufCorner.face].mapFace;
	V2_I16 tile = pBufMesh->faces.pArr[bufCorner.face].tile;
	stucMergeTableGetVertKey(pBasic, tile, pBufMesh, mapFace, bufCorner, &key);
	mergeTableAddVert(pTable, &key, &initInfo, pOutMesh);
}

void stucMergeVertsAndInitParts(
	MapToMeshBasic *pBasic,
	const BufMeshArr *pBufMeshArr,
	bool clipped,
	PixuctHTable *pTable
) {
	for (I32 i = 0; i < pBufMeshArr->count; ++i) {
		const BufMesh *pBufMesh = pBufMeshArr->pArr + i;
		for (I32 j = 0; j < pBufMesh->faces.count; ++j) {
			BufFace *pBufFace = pBufMesh->faces.pArr + j;
			I32 part = stucPartGet(pBasic, pBufFace->mapFace);
			PixtyValidIdx8 *pInfoIdx = pBasic->partArr.redirArr + part;
			if (!pInfoIdx->valid) {
				I32 newIdx = 0;
				PIXALC_DYN_ARR_ADD_ZERO(&pBasic->pCtx->alloc, &pBasic->partArr, newIdx);
				PIX_ERR_ASSERT("", pInfoIdx->idx <= INT8_MAX);
				pInfoIdx->idx = newIdx;
				pInfoIdx->valid = true;
			}
			Mesh *pOutMesh = pBasic->partArr.pArr + pInfoIdx->idx;
			++pOutMesh->faceBufSize;
			pOutMesh->cornerBufSize += pBufFace->size;
			for (I32 k = 0; k < pBufFace->size; ++k) {
				mergeTableAddVerts(
					pBasic,
					pBufMeshArr,
					clipped,
					i,
					(FaceCorner) {.face = j, .corner = k},
					pTable,
					pOutMesh
				);
			}
		}
	}
}

typedef struct SnapJobArgs {
	JobArgs core;
	PixalcLinAlloc *pIntersectAlloc;
	const InPieceArr *pInPieces;
	const InPieceArr *pInPiecesClip;
	I32 snappedCount;
	JobArgsFoot foot;
} SnapJobArgs;

typedef struct SnapJobInitInfo {
	const InPieceArr *pInPieces;
	const InPieceArr *pInPiecesClip;
	PixuctHTable *pMergeTable;
} SnapJobInitInfo;

static
I32 snapJobsGetRange(const StucCtx *pCtx, const void *pShared, void *pInitInfoVoid) {
	SnapJobInitInfo *pInitInfo = pInitInfoVoid;
	const PixalcLinAlloc *pIntersectAlloc = pixuctHTableAllocGet(pInitInfo->pMergeTable, 1);
	return pixalcLinAllocGetCount(pIntersectAlloc);
}

static
void snapJobInit(
	const StucCtx *pCtx,
	const void *pShared,
	void *pInitInfoVoid,
	void *pEntryVoid
) {
	SnapJobArgs *pEntry = pEntryVoid;
	SnapJobInitInfo *pInitInfo = pInitInfoVoid;
	pEntry->pIntersectAlloc = pixuctHTableAllocGet(pInitInfo->pMergeTable, 1);
	pEntry->pInPieces = pInitInfo->pInPieces;
	pEntry->pInPiecesClip = pInitInfo->pInPiecesClip;
}

static
void snapIntersectVert(const SnapJobArgs *pArgs, VertMergeIntersect *pVert) {
	//TODO snap
}

static
StucErr snapIntersectVertsInRange(void *pArgsVoid) {
	StucErr err = PIX_ERR_SUCCESS;
	SnapJobArgs *pArgs = pArgsVoid;
	PixalcLinAllocIter iter = {0};
	pixalcLinAllocIterInit(pArgs->pIntersectAlloc, pArgs->core.range, &iter);
	for (; !pixalcLinAllocIterAtEnd(&iter); pixalcLinAllocIterInc(&iter)) {
		VertMergeIntersect *pVert = pixalcLinAllocGetItem(&iter);
		snapIntersectVert(pArgs, pVert);
	}
	return err;
}

StucErr stucSnapIntersectVerts(
	MapToMeshBasic *pBasic,
	I32 threadId,
	const InPieceArr *pInPieces,
	const InPieceArr *pInPiecesClip,
	PixuctHTable *pMergeTable,
	I32 *pSnappedVerts
) {
	StucErr err = PIX_ERR_SUCCESS;
	I32 jobCount = 0;
	SnapJobArgs jobArgs[PIXTH_MAX_SUB_MAPPING_JOBS] = {0};
	stucMakeJobArgs(
		pBasic->pCtx,
		NULL,
		pBasic,
		&jobCount, jobArgs, sizeof(SnapJobArgs),
		&(SnapJobInitInfo) {
			.pInPieces = pInPieces,
			.pInPiecesClip = pInPiecesClip,
			.pMergeTable = pMergeTable
		},
		snapJobsGetRange, snapJobInit
	);
	err = stucDoJobInParallel(
		pBasic->pCtx,
		threadId,
		jobCount, jobArgs, sizeof(SnapJobArgs),
		snapIntersectVertsInRange
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	*pSnappedVerts = 0;
	for (I32 i = 0; i < jobCount; ++i) {
		*pSnappedVerts += jobArgs[i].snappedCount;
	}
	return err;
}

