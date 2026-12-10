/* 
SPDX-FileCopyrightText: 2025 Caleb Dawson
SPDX-License-Identifier: Apache-2.0
*/

#include <stdio.h>
#include <string.h>
#include <math.h>
#include <float.h>

#include <pixenals_alloc_utils.h>
#include <pixenals_thread_utils.h>
#include <pixenals_error_utils.h>

#include <io.h>
#include <attrib_utils.h>
#include <utils.h>
#include <interp_and_xform.h>
#include <merge_and_snap.h>

//TODO a lot of these funcs can be moved out of this file

I32 stucStageStructCountArr[STUC_STAGE_ENUM_COUNT] = {0};

static
void setDefaultStageReport(StucCtx *pCtx) {
	pCtx->stageReport.outOf = 50,
	pCtx->stageReport.fpBegin = stucStageBegin;
	pCtx->stageReport.fpProgress = stucStageProgress;
	pCtx->stageReport.fpEnd = stucStageEnd;
}

static
PixErr logStageInit(
	StucCark *pCark,
	const char *pName,
	const CarkStructInfoArr *pStructArr,
	StucStage stage,
	bool threadLocal
) {
	stucStageStructCountArr[stage] = pStructArr->size;
	return carkOutStageInit(
		&pCark->ctx,
		pName,
		pStructArr,
		threadLocal,
		pCark->stageHandleArr + stage
	);
}

static
StucErr initCarkOut(
	const StucAlloc *pAlloc,
	const PixioFPtrs *pIo,
	I32 threadCount,
	StucCark *pCark
) {
	StucErr err = PIX_ERR_SUCCESS;
	*pCark = (StucCark){.valid = true};
	err = carkOutInit(pAlloc, pIo, threadCount, &pCark->ctx);
	PIX_ERR_RETURN_IFNOT(err, "");
	carkOutEnableSet(&pCark->ctx, true);

	err = logStageInit(
		pCark,
		"island split",
		&STUC_STAGE_INFO_ISLAND_SPLIT,
		STUC_STAGE_ISLAND_SPLIT,
		false
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	err = logStageInit(
		pCark,
		"map",
		&STUC_STAGE_INFO_ISLAND_SPLIT,
		STUC_STAGE_MAP,
		false
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	err = logStageInit(
		pCark,
		"bufmesh init",
		&STUC_STAGE_INFO_BUFMESH_INIT,
		STUC_STAGE_BUFMESH_INIT,
		true
	);
	err = logStageInit(
		pCark,
		"outmesh",
		&STUC_STAGE_INFO_ISLAND_SPLIT,
		STUC_STAGE_OUTMESH,
		false
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	return err;
}

StucErr stucInit(
	StucCtx *pCtx,
	StucAlloc *pAlloc,
	StucThreadPool *pThreadPool,
	PixioFPtrs *pIo,
	StucTypeDefaultConfig *pTypeDefaultConfig,
	StucStageReport *pStageReport,
	bool threadLogging
) {
	//TODO fix inconsistent use of PixErr & StucErr typedef
	//TODO StucAlloc typedefs PixalcFPtrs, but no typedef for PixioFPtrs?
	//inconsistent
	StucErr err = PIX_ERR_SUCCESS;
	stucIoInit();
#ifndef NDEBUG
	stucIoDataTagValidate();
#endif
	StucAlloc alloc = {0};
	if (pAlloc) {
		stucAllocSetCustom(&alloc, pAlloc);
	}
	else {
		stucAllocSetDefault(&alloc);
	}
	pCtx->alloc = alloc;
	if (pThreadPool) {
		err = stucThreadPoolSetCustom(pCtx, pThreadPool);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}
	else {
		stucThreadPoolSetDefault(pCtx);
	}
	if (pIo) {
		stucIoSetCustom(pCtx, pIo);
	}
	else {
		stucIoSetDefault(pCtx);
	}
	pCtx->threadCount = 12;
	err = pCtx->threadPool.fpInit(
		&pCtx->threadPool.handle,
		&pCtx->threadCount,
		&pCtx->alloc,
		threadLogging
	);
	PIX_ERR_THROW_IFNOT(err, "", 0);
	if (pTypeDefaultConfig) {
		pCtx->typeDefaults = *pTypeDefaultConfig;
	}
	else {
		stucSetTypeDefaultConfig(pCtx);
	}
	if (pStageReport) {
		pCtx->stageReport = *pStageReport;
	}
	else {
		setDefaultStageReport(pCtx);
	}

	//TODO add ability to set custom specialAttrib names

	PIX_ERR_CATCH(0, err,
		stucCtxDestroy(pCtx);
	);
	return err;
}

//TODO rename to stucDestroy
StucErr stucCtxDestroy(StucCtx *pCtx) {
	if (pCtx->threadPool.fpDestroy) {
		pCtx->threadPool.fpDestroy(&pCtx->threadPool.handle);
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &pCtx->logPath);
	*pCtx = (StucCtx){0};
	return PIX_ERR_SUCCESS;
}

StucErr stucMapMeshGet(
	StucCtx *pCtx,
	StucMap *pMap,
	const StucMesh **ppMesh,
	StucAttribIndexedArr **ppIdxAttribs
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(
		err,
		pCtx && pMap && (ppMesh || ppIdxAttribs),
		"invalid args"
	);
	if (ppMesh) {
		*ppMesh = &pMap->pMesh->core;
	}
	if (ppIdxAttribs) {
		*ppIdxAttribs = &pMap->indexedAttribs;
	}
	return err;
}

StucErr stucMapNameGet(StucCtx *pCtx, StucMap *pMap, const char **ppName) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pMap && ppName, "");
	*ppName = pMap->pName;
	return err;
}

static
void initBlendOpt(
	StucCtx *pCtx,
	StucBlendOpt *pEntry,
	const StucAttrib *pAttrib,
	I32 attribIdx
) {
	const StucTypeDefault *pDefault = 
		stucGetTypeDefaultConfig(&pCtx->typeDefaults, pAttrib->core.type);
	pEntry->blendConfig = pDefault->blendConfig;
	pEntry->attrib = attribIdx;
}

static
StucErr getCommonAttribs(
	StucCtx *pCtx,
	const StucMesh *pMapMesh,
	const AttribArray *pMapAttribs,
	const StucMesh *pMesh,
	const AttribArray *pMeshAttribs,
	StucBlendOptArr *pOptArr
) {
	StucErr err = PIX_ERR_SUCCESS;
	//TODO ignore special attribs like StucTangent or StucTSign
	for (I32 i = 0; i < pMeshAttribs->count; ++i) {
		Attrib *pAttrib = pMeshAttribs->pArr + i;
		if (pAttrib->core.use == STUC_ATTRIB_USE_POS) {
			continue;
		}
		const Attrib *pMapAttrib = NULL;
		err = stucGetMatchingAttribConst(
			pCtx,
			pMapMesh, pMapAttribs,
			pMesh, pAttrib,
			true,
			true,
			&pMapAttrib
		);
		PIX_ERR_THROW_IFNOT(err, "", 0);
		if (!pMapAttrib) {
			continue;
		}
		PIX_ERR_THROW_IFNOT_COND(err, pOptArr->count < pOptArr->size, "", 0);
		initBlendOpt(pCtx, pOptArr->pArr + pOptArr->count, pAttrib, i);
		++pOptArr->count;
	}
	PIX_ERR_CATCH(0, err,
		*pOptArr = (StucBlendOptArr){0};
	);
	return err;
}

//TODO handle edge case, where attribute share the same name,
//but have incompatible types. Such as a F32 and a string.
StucErr stucQueryCommonAttribs(
	StucCtx *pCtx,
	const StucMap *pMap,
	const StucMesh *pMesh,
	StucBlendOptArr *pOptArr
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pMap && pMesh && pOptArr, "");
	const StucMesh *pMapMesh = &pMap->pMesh->core;
	StucMesh meshWrap = *pMesh;
	err = stucAttemptToSetMissingActiveDomains(&meshWrap);
	PIX_ERR_RETURN_IFNOT(err, "");
	for (I32 domain = STUC_DOMAIN_FACE; domain <= STUC_DOMAIN_MESH; ++domain) {
		err = getCommonAttribs(
			pCtx,
			pMapMesh,
			stucGetAttribArrFromDomainConst(pMapMesh, domain),
			&meshWrap,
			stucGetAttribArrFromDomainConst(&meshWrap, domain),
			pOptArr + domain
		);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}
	PIX_ERR_CATCH(0, err, ;);
	return err;
}

static
void collapseInPieceArr(
	const PixalcFPtrs *pAlloc,
	BufMeshArr *pDest,
	const MapMeshForIslandJobArgs *pJobArgs,
	I32 jobCount,
	bool clip
) {
	I32 count = pDest->count;
	for (I32 i = 1; i < jobCount; ++i) {
		count += clip ? pJobArgs[i].bufMeshClipArr.count : pJobArgs[i].bufMeshArr.count;
	}
	if (!count) {
		return;
	}
	PIXALC_DYN_ARR_RESIZE(pAlloc, pDest, count);
	for (I32 i = 1; i < jobCount; ++i) {
		const BufMeshArr *pSrc = clip ?
			&pJobArgs[i].bufMeshClipArr : &pJobArgs[i].bufMeshArr;
		if (!pSrc->count) {
			continue;
		}
		PIX_ERR_ASSERT("", pSrc->pArr);
		memcpy(pDest->pArr + pDest->count, pSrc->pArr, pSrc->count * sizeof(BufMesh));
		pDest->count += pSrc->count;
		pAlloc->fpFree(pSrc->pArr);
	}
	PIX_ERR_ASSERT("", pDest->count <= pDest->size);
}

static
I32 mapMeshForIslandJobsGetRange(
	const StucCtx *pCtx,
	const void *pShared,
	void *pInitInfo
) {
	return ((MapToMeshBasic *)pShared)->pInIslands->count;
}

static
void inIslandTbMagGetUniform(
	const Mesh *pInMesh,
	const StucInIslandArr *pIslandArr,
	StucInIsland *pIsland
) {
	pIsland->tbMag = (V2_F32){0};
	I32 weight = 0;
	for (I32 i = pIsland->core.faces.start; i < pIsland->core.faces.end; ++i) {
		FaceRange face = stucGetFaceRange(&pInMesh->core, pIslandArr->faces.pArr[i]);
		for (I32 j = 0; j < face.range.size; ++j) {
			I32 corner = face.range.start + j;
			V2_F32 mag = {
				pixmV3F32Len(pInMesh->pTangents[corner]),
				pixmV3F32Len(pInMesh->pBitangents[corner])
			};
			if (mag.d[0]) {
				_(&pIsland->tbMag V2ADDEQL mag);
				++weight;
			}
		}
	}
	if (weight) {
		_(&pIsland->tbMag V2DIVSEQL (F32)weight);
	}
}

static
StucErr mapToMeshInternal(
	StucCtx *pCtx,
	I32 threadId,
	StucCark *pCark,
	StucInIslandArr *pInIslands,
	const StucMap *pMap,
	Mesh *pMeshIn,
	PartInfoArr *pPartArr,
	V2_F32 *pUvScaleOut,
	I8 maskIdx,
	const StucBlendOptArr *pOptArr,
	InFaceTable *pInFaceTable,
	StucWMode wMode,
	F32 wScale,
	F32 receiveLen,
	bool scaleMapUv,
	bool splitParts
) {
	StucErr err = PIX_ERR_SUCCESS;
	if (stucCheckIfNoFacesHaveMaskIdx(pMeshIn, maskIdx)) {
		return err;
	}
	MapToMeshBasic basic = {
		.pCtx = pCtx,
		.pMap = pMap,
		.pInMesh = pMeshIn,
		.pInIslands = pInIslands,
		.pOptArr = pOptArr,
		.wMode = wMode,
		.wScale = wScale,
		.receiveLen = receiveLen,
		.scaleMapUv = scaleMapUv,
		.maskIdx = maskIdx,
		.pInFaceTable = pInFaceTable,
		.splitParts = splitParts
	};
	if (pInFaceTable) {
		pixalcLinAllocInit(
			&pCtx->alloc,
			&pInFaceTable->alloc,
			sizeof(I32),
			pMeshIn->core.faceCount,
			true
		);
	}
	I32 clustForIslandJobCount = 0;
	MapMeshForIslandJobArgs clustForIslandJobArgs[PIXTH_MAX_SUB_MAPPING_JOBS] = {0};
	stucMakeJobArgs(
		pCtx,
		pCark,
		&basic,
		&clustForIslandJobCount, &clustForIslandJobArgs, sizeof(MapMeshForIslandJobArgs),
		NULL,
		mapMeshForIslandJobsGetRange, NULL
	);
	err = stucDoJobInParallel(
		pCtx,
		threadId,
		clustForIslandJobCount, clustForIslandJobArgs, sizeof(MapMeshForIslandJobArgs),
		stucMapMeshForIsland
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	if (pCark->valid) {
		err = CARK_STAGE_END(*pCark, STUC_STAGE_BUFMESH_INIT);
		PIX_ERR_RETURN_IFNOT(err, "");
	}
	bool empty = true;
	for (I32 i = 0; i < clustForIslandJobCount; ++i) {
		if (!clustForIslandJobArgs[i].empty) {
			empty = false;
			break;
		}
	}
	if (empty) {
		return err;
	}
	BufMeshArr *pBufMeshArr = &clustForIslandJobArgs[0].bufMeshArr;
	BufMeshArr *pBufMeshClipArr = &clustForIslandJobArgs[0].bufMeshClipArr;
	collapseInPieceArr(
		&pCtx->alloc,
		pBufMeshArr,
		clustForIslandJobArgs,
		clustForIslandJobCount,
		false
	);
	collapseInPieceArr(
		&pCtx->alloc,
		pBufMeshClipArr,
		clustForIslandJobArgs,
		clustForIslandJobCount,
		true
	);

	PixuctHTable mergeTable = {0};
	stucVertMergeTableInit(&basic, pBufMeshArr, pBufMeshClipArr, &mergeTable);
	stucMergeVertsAndInitParts(&basic, pBufMeshArr, false, &mergeTable);
	stucMergeVertsAndInitParts(&basic, pBufMeshClipArr, true, &mergeTable);

	//TODO implement vert snapping
	//(also func doesn't currently account for InPieceArr->pNext)
	/*
	I32 snappedVerts = 0;
	err = stucSnapIntersectVerts(
		&basic,pEntry->key.part
		threadId,
		pInPieces, pInPiecesClip,
		&mergeTable,
		&snappedVerts
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	*/

	stucAllocOutMesh(&basic /*,snappedVerts*/);
	stucAddVertsToOutMesh(&basic, &mergeTable, 0);
	stucAddVertsToOutMesh(&basic, &mergeTable, 1);//intersect verts
	BufOutRangeTable bufOutTable = {.size = pBufMeshArr->count + pBufMeshClipArr->count};
	bufOutTable.pArr =
		pCtx->alloc.fpMalloc(bufOutTable.size * basic.partArr.count * sizeof(Range));
	bufOutTable.pTable = pCtx->alloc.fpMalloc(bufOutTable.size * sizeof(BufOutRange));
	OutBufIdxArr outBufIdxArr = {0};
	stucAddFacesAndCornersToOutMesh(
		&basic,
		pCark,
		pBufMeshArr,
		&mergeTable,
		&outBufIdxArr,
		&bufOutTable,
		false
	);
	stucAddFacesAndCornersToOutMesh(
		&basic,
		pCark,
		pBufMeshClipArr,
		&mergeTable,
		&outBufIdxArr,
		&bufOutTable,
		true
	);

	empty = true;
	for (I32 i = 0; i < basic.partArr.count; ++i) {
		if (basic.partArr.pArr[i].core.faceCount) {
			stucMeshSetLastFace(pCtx, basic.partArr.pArr + i);
			empty = false;
		}
	}
	if (empty) {
		goto cleanUp;
	}
	err = stucBuildTangentsForInPieces(
		pCtx,
		threadId,
		pMeshIn,
		pBufMeshArr, pBufMeshClipArr,
		&mergeTable
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	if (basic.wMode >= STUC_W_AVERAGE_UNIFORM || pUvScaleOut) {
		//if w mode is uniform, island bi/tangent mag will be used during xform,
		//so set that now
		for (I32 i = 0; i < pInIslands->count; ++i) {
			inIslandTbMagGetUniform(pMeshIn, pInIslands, pInIslands->pArr + i);
		}
		//preserve splits geo into islands,
		//which causes issues if bi/tangent magnitude is per island.
		//to fix this for now, average out and make mag uniform across islands.
		//TODO if preserve split is moved into buf-mesh init, remove this.
		//ideally uniform mag is per connected uv-island, irrespective of preserve
		V2_F32 tbMag = {0};
		for (I32 i = 0; i < pInIslands->count; ++i) {
			_(&tbMag V2ADDEQL pInIslands->pArr[i].tbMag);
		}
		_(&tbMag V2DIVSEQL (F32)pInIslands->count);
		if (basic.wMode >= STUC_W_AVERAGE_UNIFORM) {
			for (I32 i = 0; i < pInIslands->count; ++i) {
				pInIslands->pArr[i].tbMag = tbMag;
			}
		}
		if (pUvScaleOut) {
			*pUvScaleOut = tbMag;
		}
	}
	
	err = stucXFormAndInterpVerts(
		&basic,
		threadId,
		pCark,
		pBufMeshArr,
		pBufMeshClipArr,
		&mergeTable,
		0
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	//intersect verts
	err = stucXFormAndInterpVerts(
		&basic,
		threadId,
		pCark,
		pBufMeshArr,
		pBufMeshClipArr,
		&mergeTable,
		1
	);
	PIX_ERR_RETURN_IFNOT(err, "");
	for (I32 i = 0; i < basic.partArr.count; ++i) {
		Mesh *pOutMesh = basic.partArr.pArr + i;
		err = stucInterpAttribs(
			&basic,
			pOutMesh,
			i,
			threadId,
			pCark,
			pBufMeshArr, pBufMeshClipArr,
			&mergeTable,
			&bufOutTable,
			&outBufIdxArr,
			STUC_DOMAIN_FACE, stucInterpFaceAttribs
		);
		PIX_ERR_RETURN_IFNOT(err, "");
		//vert merge lin-idx is replaced with out-vert idx in corner-interp job,
		// so faces must be interpolated before corners
		err = stucInterpAttribs(
			&basic,
			pOutMesh,
			i,
			threadId,
			pCark,
			pBufMeshArr, pBufMeshClipArr,
			&mergeTable,
			&bufOutTable,
			&outBufIdxArr,
			STUC_DOMAIN_CORNER, stucInterpCornerAttribs
		);
		PIX_ERR_RETURN_IFNOT(err, "");
		if (pCark->valid) {
			err = CARK_STAGE_END(*pCark, STUC_STAGE_OUTMESH);
			PIX_ERR_RETURN_IFNOT(err, "")
		}
		//TODO is this really needed? should be close already.
		stucReallocMeshToFit(pCtx, pOutMesh);
	}
cleanUp:
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &outBufIdxArr);
	if (bufOutTable.pTable) {
		pCtx->alloc.fpFree(bufOutTable.pTable);
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &bufOutTable);
	pixuctHTableDestroy(&mergeTable);
	if (pBufMeshArr->pArr) {
		stucBufMeshArrDestroy(pCtx, pBufMeshArr);
	}
	if (pBufMeshClipArr->pArr) {
		stucBufMeshArrDestroy(pCtx, pBufMeshClipArr);
	}
	*pPartArr = basic.partArr;
	return err;
}

static
void addEntryToInFaceTable(
	const StucAlloc *pAlloc,
	UsgInFace **ppHashTable,
	StucMap *pMap,
	InFaceArr *pInFaceTable,
	I32 squareIdx,
	I32 inFaceIdx
) {
	U32 sum = pInFaceTable[squareIdx].usg + pInFaceTable[squareIdx].pArr[inFaceIdx];
	I32 hash = stucFnvHash((U8 *)&sum, sizeof(sum), pMap->usgArr.tableSize);
	UsgInFace *pEntry = *ppHashTable + hash;
	if (!pEntry->pEntry) {
		pEntry->pEntry = pInFaceTable + squareIdx;
		pEntry->face = pInFaceTable[squareIdx].pArr[inFaceIdx];
		return;
	}
	do {
		if (!pEntry->pNext) {
			pEntry = pEntry->pNext = pAlloc->fpCalloc(1, sizeof(UsgInFace));
			pEntry->pEntry = pInFaceTable + squareIdx;
			pEntry->face = pInFaceTable[squareIdx].pArr[inFaceIdx];
			break;
		}
		pEntry = pEntry->pNext;
	} while(true);
}

static
void InFaceTableToHashTable(
	const StucAlloc *pAlloc,
	StucMap *pMap,
	I32 count,
	InFaceArr *pInFaceTable
) {
	UsgInFace **ppHashTable = &pMap->usgArr.pInFaceTable;
	pMap->usgArr.tableSize = count * 2;
	*ppHashTable = pAlloc->fpCalloc(pMap->usgArr.tableSize, sizeof(UsgInFace));
	for (I32 i = 0; i < count; ++i) {
		for (I32 j = 0; j < pInFaceTable[i].count; ++j) {
			addEntryToInFaceTable(pAlloc, ppHashTable, pMap, pInFaceTable, i, j);
		}
	}
}

static
StucErr getOriginIndexedAttrib(
	StucCtx *pCtx,
	Attrib *pAttrib,
	I32 attribIdx,
	const StucMapArr *pMapArr,
	I32 mapIdx,
	const AttribIndexed *pMapIndexedAttrib,
	const AttribIndexed *pInIndexedAttrib,
	const AttribIndexed **ppMatsToAdd,
	StucDomain domain
) {
	StucErr err = PIX_ERR_SUCCESS;
	switch (pAttrib->origin) {
		case STUC_ATTRIB_ORIGIN_MAP:
			*ppMatsToAdd = pMapIndexedAttrib;
			break;
		case STUC_ATTRIB_ORIGIN_MESH_IN:
			*ppMatsToAdd = pInIndexedAttrib;
			break;
		case STUC_ATTRIB_ORIGIN_COMMON: {
			const BlendOptArr *pOptArr = pMapArr->pArr[mapIdx].blendOptArr;
			const BlendOpt *pOpts = stucGetBlendOpt(pOptArr, attribIdx, domain);
			BlendConfig config = {0};
			if (pOpts) {
				config = pOpts->blendConfig;
			}
			else {
				const StucTypeDefault *pDefaultConfig =
					stucGetTypeDefaultConfig(&pCtx->typeDefaults, STUC_ATTRIB_STRING);
				config = pDefaultConfig->blendConfig;
			}
			*ppMatsToAdd = config.order ? pInIndexedAttrib : pMapIndexedAttrib;
			break;
		}
		default:
			PIX_ERR_ASSERT("invalid attrib origin for this function", false);
	}
	return err;
}

static
StucErr iterFacesAndCorrectIdxAttrib(
	StucCtx *pCtx,
	Attrib *pAttrib,
	Mesh *pMesh,
	AttribIndexed *pOutIndexedAttrib,
	const AttribIndexed *pOriginIndexedAttrib,
	StucDomain domain
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pAttrib->core.type == STUC_ATTRIB_I8, "");

	typedef struct TableEntry {
		I8 idx;
		bool hasRef;
	} TableEntry;
	TableEntry *pTable =
		pCtx->alloc.fpCalloc(pOriginIndexedAttrib->count, sizeof(TableEntry));

	I8 *pIdx = pAttrib->core.pData;
	I32 domainCount = stucDomainCountGetIntern(&pMesh->core, domain);
	for (I32 i = 0; i < domainCount; ++i) {
		I32 idx = pIdx[i];
		PIX_ERR_THROW_IFNOT_COND(err, idx >= 0 && idx < pOriginIndexedAttrib->count, "", 0);
		TableEntry *pEntry = pTable + idx;
		if (!pEntry->hasRef) {
			pEntry->hasRef = true;
			I32 newIdx = stucGetIdxInIndexedAttrib(
				pOutIndexedAttrib,
				pOriginIndexedAttrib,
				idx
			);
			if (newIdx >= 0) {
				pEntry->idx = (I8)newIdx;
			}
			else {
				pEntry->idx = (I8)pOutIndexedAttrib->count;
				stucAppendToIndexedAttrib(
					pCtx,
					pOutIndexedAttrib,
					&pOriginIndexedAttrib->core,
					idx
				);
			}
		}
		pIdx[i] = pEntry->idx;
	}
	PIX_ERR_CATCH(0, err, ;);
	pCtx->alloc.fpFree(pTable);
	return err;
}

static
StucErr getIndexedAttribInMaps(
	StucCtx *pCtx,
	const Mesh *pMesh,
	const StucMapArr *pMapArr,
	const Attrib *pAttrib,
	StucDomain domain,
	const AttribIndexed ***pppOut
) {
	StucErr err = PIX_ERR_SUCCESS;
	const AttribIndexed **ppAttribs =
		pCtx->alloc.fpCalloc(pMapArr->count, sizeof(void *));
	bool found = false;
	bool same = true;
	StucMap *pMapCache = NULL;
	for (I32 i = 0; i < pMapArr->count; ++i) {
		const StucMap *pMap = pMapArr->pArr[i].map.ptr;
		const char *pName = NULL;
		switch (pAttrib->origin) {
			case STUC_ATTRIB_ORIGIN_MAP:
				pName = pAttrib->core.name;
				break;
			case STUC_ATTRIB_ORIGIN_COMMON: {
				const AttribArray *pMapAttribArr =
					stucGetAttribArrFromDomainConst(&pMap->pMesh->core, domain);
				const Attrib *pMapAttrib = NULL;
				err = stucGetMatchingAttribConst(
					pCtx,
					&pMap->pMesh->core, pMapAttribArr,
					&pMesh->core, pAttrib,
					true,
					false,
					&pMapAttrib
				);
				PIX_ERR_THROW_IFNOT_COND(err, pMapAttrib, "", 0);
				pName = pMapAttrib->core.name;
				break;
			}
			default:
				PIX_ERR_ASSERT("invalid attrib origin", false);
		}
		const AttribIndexed *pIndexedAttrib =
			stucGetAttribIndexedInternConst(&pMap->indexedAttribs, pName);
		if (pIndexedAttrib) {
			found = true;
			ppAttribs[i] = pIndexedAttrib;
			if (!pMapCache) {
				pMapCache = pMapArr->pArr[i].map.ptr;
			}
			else if (same) {
				same = pMapCache == pMapArr->pArr[i].map.ptr;
			}
		}
	}
	if (found) {
		*pppOut = ppAttribs;
		return err;
	}
	PIX_ERR_CATCH(0, err, ;);
	pCtx->alloc.fpFree(ppAttribs);
	*pppOut = NULL;
	return err;
}

static
StucErr correctIdxIndices(
	StucCtx *pCtx,
	const char *pName,
	StucObjArr *pObjArr,
	const StucMapArr *pMapArr,
	const AttribIndexedArr *pInIndexedAttribs,
	const AttribIndexed **ppMapAttribs,
	AttribIndexed *pOutIndexedAttrib,
	StucDomain domain
) {
	StucErr err = PIX_ERR_SUCCESS;
	const AttribIndexed *pInIndexedAttrib =
		stucGetAttribIndexedInternConst(pInIndexedAttribs, pName);
	for (I32 i = 0; i < pObjArr->count; ++i) {
		PIX_ERR_ASSERT("", pObjArr->pArr[i].pData->type == STUC_OBJECT_DATA_MESH_INTERN);
		Mesh *pMesh = (void *)pObjArr->pArr[i].pData;
		AttribArray *pAttribArr = stucGetAttribArrFromDomain(&pMesh->core, domain);
		I32 attribIdx = 0;
		Attrib *pAttrib =
			stucGetAttribIntern(pName, pAttribArr, false, NULL, NULL, &attribIdx);
		if (!ppMapAttribs[i] || !pAttrib) {
			continue;
		}
		const AttribIndexed *pOriginIndexedAttrib = NULL;
		err = getOriginIndexedAttrib(
			pCtx,
			pAttrib,
			attribIdx,
			pMapArr,
			i,
			ppMapAttribs[i],
			pInIndexedAttrib,
			&pOriginIndexedAttrib,
			domain
		);
		PIX_ERR_RETURN_IFNOT(err, "");
		PIX_ERR_RETURN_IFNOT_COND(
			err,
			pOriginIndexedAttrib,
			"no indexed attrib found for idx attrib in mesh"
		);
		err = iterFacesAndCorrectIdxAttrib(
			pCtx,
			pAttrib,
			pMesh,
			pOutIndexedAttrib,
			pOriginIndexedAttrib,
			domain
		);
		PIX_ERR_RETURN_IFNOT(err, "");
	}
	return err;
}

static
StucErr appendOutIndexedAttrib(
	StucCtx *pCtx,
	const StucMapArr *pMapArr,
	const AttribIndexed **ppMapAttribs,
	const Attrib *pAttrib,
	const AttribIndexedArr *pInIndexedAttribs,
	AttribIndexedArr *pOutIndexedAttribs,
	AttribIndexed **ppIndexedAttrib,
	bool keepExisting
) {
	StucErr err = PIX_ERR_SUCCESS;
	const AttribIndexed *pRefAttrib = NULL;
	switch (pAttrib->origin) {
		case STUC_ATTRIB_ORIGIN_MAP:
			for (I32 l = 0; l < pMapArr->count; ++l) {
				if (ppMapAttribs[l]) {
					pRefAttrib = ppMapAttribs[l];
					break;
				}
			}
			PIX_ERR_ASSERT("", pRefAttrib);
			*ppIndexedAttrib = stucAppendIndexedAttrib(
				pCtx,
				pOutIndexedAttribs,
				pRefAttrib->core.name,
				0, //dont allocate pData
				pRefAttrib->core.type,
				pRefAttrib->core.use
			);
			break;
		case STUC_ATTRIB_ORIGIN_COMMON:
			pRefAttrib = stucGetAttribIndexedInternConst(
				pInIndexedAttribs,
				pAttrib->core.name
			);
			if (keepExisting) {
				err = stucAppendAndCopyIdxAttrib(
					pCtx,
					pRefAttrib,
					pOutIndexedAttribs
				);
				PIX_ERR_RETURN_IFNOT(err, "");
				*ppIndexedAttrib = pOutIndexedAttribs->pArr + pOutIndexedAttribs->count - 1;
			}
			else {
				*ppIndexedAttrib = stucAppendIndexedAttrib(
					pCtx,
					pOutIndexedAttribs,
					pRefAttrib->core.name,
					0, //dont allocate pData
					pRefAttrib->core.type,
					pRefAttrib->core.use
				);
			}
			break;
		default:
			PIX_ERR_ASSERT("invalid attrib origin", false);
	}
	return err;
}


static
StucErr mergeIndexedAttribs(
	StucCtx *pCtx,
	StucObjArr *pObjArr,
	const StucMapArr *pMapArr,
	const AttribIndexedArr *pInIndexedAttribs,
	AttribIndexedArr *pOutIndexedAttribs,
	bool keepExisting
) {
	StucErr err = PIX_ERR_SUCCESS;
	const StucAlloc *pAlloc = &pCtx->alloc;
	pOutIndexedAttribs->size = pInIndexedAttribs->count;
	pOutIndexedAttribs->pArr =
		pAlloc->fpCalloc(pOutIndexedAttribs->size, sizeof(AttribIndexed));
	/*
	if (keepExisting) {
		for (I32 i = 0; i < pInIndexedAttribs->count; ++i) {
			err = stucAppendAndCopyIdxAttrib(
				pCtx,
				pInIndexedAttribs->pArr + i,
				pOutIndexedAttribs
			);
			PIX_ERR_THROW_IFNOT(err, "", 0);
		}
	}
	*/
	for (I32 i = 0; i < pObjArr->count; ++i) {
		PIX_ERR_ASSERT("", pObjArr->pArr[i].pData->type == STUC_OBJECT_DATA_MESH_INTERN);
		Mesh *pMesh = (void *)pObjArr->pArr[i].pData;
		for (I32 j = STUC_DOMAIN_FACE; j <= STUC_DOMAIN_VERT; ++j) {
			AttribArray *pAttribArr = stucGetAttribArrFromDomain(&pMesh->core, j);
			for (I32 k = 0; k < pAttribArr->count; ++k) {
				Attrib *pAttrib = pAttribArr->pArr + k;
				if (pAttrib->core.use != STUC_ATTRIB_USE_IDX ||
					pAttrib->origin == STUC_ATTRIB_ORIGIN_MESH_OUT) {
					continue;
				}
				AttribIndexed *pIndexedAttrib = NULL;
				if (pAttrib->origin == STUC_ATTRIB_ORIGIN_MESH_IN) {
					if (!keepExisting) {
						err = stucAppendAndCopyIdxAttribFromName(
							pCtx,
							pAttrib->core.name,
							pInIndexedAttribs,
							pOutIndexedAttribs
						);
						PIX_ERR_THROW_IFNOT(err, "", 0);
					}
					continue;
				}
				stucGetAttribIndexed(pAttrib->core.name, pOutIndexedAttribs, &pIndexedAttrib);
				if (!pIndexedAttrib) {
					const AttribIndexed **ppMapAttribs = NULL;
					err = getIndexedAttribInMaps(
						pCtx,
						pMesh,
						pMapArr,
						pAttrib,
						j,
						&ppMapAttribs
					);
					PIX_ERR_THROW_IFNOT_COND(err, ppMapAttribs, "", 1);
					err = appendOutIndexedAttrib(
						pCtx,
						pMapArr,
						ppMapAttribs,
						pAttrib,
						pInIndexedAttribs,
						pOutIndexedAttribs,
						&pIndexedAttrib,
						keepExisting
					);
					PIX_ERR_THROW_IFNOT(err, "", 1);
					err = correctIdxIndices(
						pCtx,
						pAttrib->core.name,
						pObjArr,
						pMapArr,
						pInIndexedAttribs,
						ppMapAttribs,
						pIndexedAttrib,
						j
					);
					PIX_ERR_THROW_IFNOT(err, "", 1);
					PIX_ERR_CATCH(1, err, ;);
					if (ppMapAttribs){
						pAlloc->fpFree(ppMapAttribs);
					}
					PIX_ERR_THROW_IFNOT(err, "", 0);
				}
			}
		}
	}
	PIX_ERR_CATCH(0, err, ;)
	return err;
}

typedef struct StucMapToMeshArgs {
	StucCtx *pCtx;
	StucMapArr *pMapArr;
	StucMesh *pMeshIn;
	StucAttribIndexedArr *pInIndexedAttribs;
	StucOutArr *pOutArr;
	V2_F32 *pUvScaleOut;
	bool triangulate;
	bool splitParts;
} StucMapToMeshArgs;

static
StucErr mapToMeshFromJob(void *pArgsVoid, I32 threadId) {
	StucMapToMeshArgs *pArgs = pArgsVoid;
	StucErr err = stucMapToMesh(
		pArgs->pCtx,
		threadId,
		pArgs->pMapArr,
		pArgs->pMeshIn,
		pArgs->pInIndexedAttribs,
		pArgs->pOutArr,
		pArgs->pUvScaleOut,
		false,
		pArgs->triangulate,
		pArgs->splitParts
	);
	pArgs->pCtx->alloc.fpFree(pArgs);
	return err;
}

StucErr stucQueueMapToMesh(
	StucCtx *pCtx,
	PixthJob *pJobHandle,
	StucMapArr *pMapArr,
	StucMesh *pMeshIn,
	StucAttribIndexedArr *pInIndexedAttribs,
	StucOutArr *pOutArr,
	V2_F32 *pUvScaleOut,
	bool triangulate,
	bool splitParts
) {
	StucMapToMeshArgs *pArgs = pCtx->alloc.fpMalloc(sizeof(StucMapToMeshArgs));
	*pArgs = (StucMapToMeshArgs) {
		.pCtx = pCtx,
		.pMapArr = pMapArr,
		.pMeshIn = pMeshIn,
		.pInIndexedAttribs = pInIndexedAttribs,
		.pOutArr = pOutArr,
		.pUvScaleOut = pUvScaleOut,
		.triangulate = triangulate,
		.splitParts = splitParts
	};
	pixthJobsInit(pJobHandle, 1, mapToMeshFromJob, (void **)&pArgs);
	pCtx->threadPool.pJobStackPushJobs(
		&pCtx->threadPool.handle,
		0,
		1,
		pJobHandle
	);
	return PIX_ERR_SUCCESS;
}

static
StucErr logInMesh(StucCark *pCark, Mesh *pMesh) {
	StucErr err = PIX_ERR_SUCCESS;
	StucStage stage = STUC_STAGE_ISLAND_SPLIT;
	for (I32 i = 0; i < pMesh->core.cornerCount; ++i) {
		CarkLog log = {0};
		err = CARK_LOG_START(*pCark, 0, stage, 1, 0, i, log);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 0, NULL, pMesh->core.pCorners + i);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogEnd(&log);
		PIX_ERR_RETURN_IFNOT(err, "");

		err = CARK_LOG_START(*pCark, 0, stage, 3, 0, i, log);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 0, NULL, pMesh->pUvs[i].d + 0);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 1, NULL, pMesh->pUvs[i].d + 1);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogEnd(&log);
		PIX_ERR_RETURN_IFNOT(err, "");
	}
	for (I32 i = 0; i < pMesh->core.vertCount; ++i) {
		CarkLog log = {0};
		err = CARK_LOG_START(*pCark, 0, stage, 2, 0, i, log);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 0, NULL, pMesh->pPos[i].d + 0);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 1, NULL, pMesh->pPos[i].d + 1);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 2, NULL, pMesh->pPos[i].d + 2);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogEnd(&log);
		PIX_ERR_RETURN_IFNOT(err, "");
	}
	return err;
}

static
PixErr logMapArr(StucCark *pCark, const StucMapArr *pMapArr) {
	PixErr err = PIX_ERR_SUCCESS;
	StucStage stage = STUC_STAGE_MAP;
	for (I32 i = 0; i  < pMapArr->count; ++i) {
		const StucMap *pMap = pMapArr->pArr[i].map.ptr;
		const Mesh *pMesh = pMap->pMesh;
		for (I32 j = 0; j < pMesh->core.faceCount; ++j) {
			CarkLog log = {0};
			err = CARK_LOG_START(*pCark, 0, stage, 0, i, j, log);
			PIX_ERR_RETURN_IFNOT(err, "");
			I32 face = pMesh->core.pFaces[j];
			err = carkOutLogComp(&log, 0, NULL, &face);
			PIX_ERR_RETURN_IFNOT(err, "");
			err = carkOutLogComp(&log, 1, NULL, &(I32){pMesh->core.pFaces[j + 1] - face});
			PIX_ERR_RETURN_IFNOT(err, "");
			err = carkOutLogComp(&log, 2, NULL, &(I32){0});
			PIX_ERR_RETURN_IFNOT(err, "");
			err = carkOutLogEnd(&log);
			PIX_ERR_RETURN_IFNOT(err, "");
		}
		for (I32 j = 0; j < pMesh->core.cornerCount; ++j) {
			CarkLog log = {0};
			err = CARK_LOG_START(*pCark, 0, stage, 1, i, j, log);
			PIX_ERR_RETURN_IFNOT(err, "");
			err = carkOutLogComp(&log, 0, NULL, pMesh->core.pCorners + j);
			PIX_ERR_RETURN_IFNOT(err, "");
			err = carkOutLogEnd(&log);
			PIX_ERR_RETURN_IFNOT(err, "");
		}
		for (I32 j = 0; j < pMesh->core.vertCount; ++j) {
			CarkLog log = {0};
			err = CARK_LOG_START(*pCark, 0, stage, 2, i, j, log);
			PIX_ERR_RETURN_IFNOT(err, "");
			for (I32 k = 0; k < 3; ++k) {
				err = carkOutLogComp(&log, k, NULL, pMesh->pPos[j].d + k);
				PIX_ERR_RETURN_IFNOT(err, "");
			}
			err = carkOutLogEnd(&log);
			PIX_ERR_RETURN_IFNOT(err, "");
		}
	}
	err = CARK_STAGE_END(*pCark, stage);
	PIX_ERR_RETURN_IFNOT(err, "");
	return err;
}

static
StucErr mapMapArrToMesh(
	StucCtx *pCtx,
	I32 threadId,
	StucCark *pCark,
	const StucMapArr *pMapArr,
	Mesh *pMeshIn,
	const StucAttribIndexedArr *pInIndexedAttribs,
	StucOutArr *pOutArr,
	V2_F32 *pUvScaleOut,//TODO move this into out-mesh mesh attribs
	bool keepExistingIdxAttribs,
	bool splitParts
) {
	StucErr err = PIX_ERR_SUCCESS;
	StucInIslandArr inIslands = {0};
	PartInfoArr *pOutBufArr = NULL;
	StucObjArr outObjArr = {0};
	if (pCark->valid) {
		err = logMapArr(pCark, pMapArr);
		PIX_ERR_THROW_IFNOT(err, "", 0);
		err = logInMesh(pCark, pMeshIn);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}
	err = StucSplitMeshToIslands(pCtx, pCark, pMeshIn, &inIslands);
	PIX_ERR_RETURN_IFNOT(err, "");
	if (pCark->valid) {
		err = CARK_STAGE_END(*pCark, STUC_STAGE_ISLAND_SPLIT);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}

	pOutBufArr = pCtx->alloc.fpCalloc(pMapArr->count, sizeof(PartInfoArr));
	PixtyValidIdx8 partRedirArr[INT8_MAX + 1] = {0};
	I8 partIdArr[INT8_MAX + 1] = {0};
	I32 partCount = !splitParts;
	for (I32 i = 0; i < pMapArr->count; ++i) {
		const StucMap *pMap = pMapArr->pArr[i].map.ptr;
		I8 matIdx = pMapArr->pArr[i].matIdx;
		InFaceTable inFaceTable = {0};
		//TODO uncomment when usg are reimplemented
		/*
		if (pMap->usgArr.count) {
			//set preserve to null to prevent usg squares from being split
			if (pMeshIn->pEdgePreserve || pMeshIn->pVertPreserve) {
				pMeshIn->pEdgePreserve = NULL;
				pMeshIn->pVertPreserve = NULL;
			}
			StucMap squares = { .pMesh = pMap->usgArr.pSquares };
			buildFaceBBoxes(&pCtx->alloc, &squares);
			ClutreMesh clustMesh = {
				.pUserData = squares.pMesh,
				.faceCount = squares.pMesh->core.faceCount,
				.fpFaceRange = stucClustFaceRange,
				.fpVert = stucClustVert,
				.fpPos = stucClustPos
			};
			err = clutreTreeInit(&pCtx->alloc, &clustMesh, &squares.clustTree, STUC_CLUTRE_MIN_FACES);
			PIX_ERR_THROW_IFNOT(err, "", 0);

			StucMesh squaresOut = { 0 };
			err = mapToMeshInternal(
				pCtx,
				threadId,
				&inIslands,
				&squares,
				pMeshIn,
				&squaresOut,
				matIdx,
				pMapArr->pArr[i].blendOptArr,
				&inFaceTable,
				1.0f,
				-1.0f
			);
			PIX_ERR_THROW_IFNOT(err, "map to mesh usg failed", 1);
			err = stucSampleInAttribsAtUsgOrigins(
				pCtx,
				pMap,
				pMeshIn,
				&squaresOut,
				inFaceTable.pArr
			);
			PIX_ERR_THROW_IFNOT(err, "", 1);
			InFaceTableToHashTable(&pCtx->alloc, pMap, squaresOut.faceCount, inFaceTable.pArr);
			stucMeshDestroy(pCtx, &squaresOut);
			stucAssignActiveAliases(
				pCtx,
				(Mesh *)pMeshIn,
				STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) { //reassign preserve if present
					STUC_ATTRIB_USE_PRESERVE_EDGE,
					STUC_ATTRIB_USE_PRESERVE_VERT
				})),
				STUC_DOMAIN_NONE
			);
		}
		*/
		StucWMode wMode = pMapArr->pArr[i].wMode;
		PIX_ERR_RETURN_IFNOT_COND(
			err,
			wMode >= 0 && wMode < STUC_W_ENUM_COUNT,
			"invalid w mode"
		);
		err = mapToMeshInternal(
			pCtx,
			threadId,
			pCark,
			&inIslands,
			pMap,
			pMeshIn,
			pOutBufArr + i,
			pUvScaleOut,
			matIdx,
			pMapArr->pArr[i].blendOptArr,
			NULL,
			wMode,
			pMapArr->pArr[i].wScale,
			pMapArr->pArr[i].receiveLen,
			pMapArr->pArr[i].scaleMapUv,
			splitParts
		);
		PIX_ERR_THROW_IFNOT(err, "map to mesh failed", 1);
		PIX_ERR_CATCH(1, err, ;);//TODO probably don't need a separate catch anymore
		PIX_ERR_THROW_IFNOT(err, "", 0);
		if (!splitParts) {
			continue;
		}
		for (I32 j = 0; j < INT8_MAX; ++j) {
			if (pOutBufArr[i].redirArr[j].valid && !partRedirArr[j].valid) {
				partIdArr[partCount] = j;
				++partCount;
			}
		}
	}

	PIX_ERR_ASSERT("", splitParts || partCount == 1);
	PIXALC_DYN_ARR_RESIZE_ZERO(&pCtx->alloc, pOutArr, partCount);
	pOutArr->count = pOutArr->size;
	for (I32 i = 0; i < partCount; ++i) {
		outObjArr.count = 0;
		I32 part = partIdArr[i];
		for (I32 j = 0; j < pMapArr->count; ++j) {
			PixtyValidIdx8 meshIdx = pOutBufArr[j].redirArr[part];
			if (!meshIdx.valid) {
				continue;
			}
			I32 newIdx = 0;
			PIXALC_DYN_ARR_ADD(&pCtx->alloc, &outObjArr, newIdx);
			outObjArr.pArr[newIdx].pData = (void *)&pOutBufArr[j].pArr[meshIdx.idx].core;
		}
		StucMesh *pMeshOut = &pOutArr->pArr[i].mesh;
		pMeshOut->type.type = STUC_OBJECT_DATA_MESH;
		Mesh meshOutWrap = {.core = *pMeshOut};
		err = mergeIndexedAttribs(
			pCtx,
			&outObjArr,
			pMapArr,
			pInIndexedAttribs,
			&pOutArr->pArr[i].idxAttribs,
			keepExistingIdxAttribs
		);
		PIX_ERR_THROW_IFNOT(err, "", 0);
		err = stucMergeObjArr(pCtx, &meshOutWrap, &outObjArr, false);
		PIX_ERR_THROW_IFNOT(err, "", 0);
		pOutArr->pArr[i].mesh = meshOutWrap.core;
	}
	PIX_ERR_CATCH(0, err,
		for (I32 i = 0; i < partCount; ++i) {
			stucMeshDestroy(pCtx, &pOutArr->pArr[i].mesh);
			stucAttribIndexedArrDestroy(pCtx, &pOutArr->pArr[i].idxAttribs);
		}
		pOutArr->count = 0;
	);
	stucInIslandsDestroy(pCtx, &inIslands);
	if (pOutBufArr) {
		for (I32 i = 0; i < pMapArr->count; ++i) {
			for (I32 j = 0; j < pOutBufArr[i].count; ++j) {
				stucMeshDestroy(pCtx, &pOutBufArr[i].pArr[j].core);
			}
			PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, pOutBufArr + i);
		}
		pCtx->alloc.fpFree(pOutBufArr);
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &outObjArr);
	return err;
}

static
StucErr appendSpAttribsToInMesh(
	const StucCtx *pCtx,
	Mesh *pWrap,
	const StucMesh *pMeshIn,
	UBitField32 flags
) {
	StucErr err = PIX_ERR_SUCCESS;
	UBitField32 has = 0;
	stucQuerySpAttribs(pCtx, pMeshIn, flags, &has);
	if (has) {
		PIX_ERR_RETURN(err, "in-mesh contains attribs it shouldn't");
	}
	Mesh meshInCpy = {.core = *pMeshIn};
	const Mesh *const pMeshInCpyPtr = &meshInCpy;
	stucAllocAttribsFromMeshArr(
		pCtx,
		pWrap,
		1, &pMeshInCpyPtr,
		0,
		false,
		false, //dont allocate data
		true, //alias pMeshIn's data instead
		false
	);
	stucAppendSpAttribsToMesh(
		pCtx,
		pWrap,
		flags, 
		STUC_ATTRIB_ORIGIN_MESH_IN
	);
	return err;
}

static
void destroyAppendedSpAttribs(StucCtx *pCtx, StucMesh *pMesh, UBitField32 flags) {
	for (I32 i = 1; i < STUC_ATTRIB_USE_SP_ENUM_COUNT; ++i) {
		if (!(flags >> i & 0x1)) {
			continue;
		}
		Attrib *pAttrib = stucGetActiveAttrib(pMesh, i, NULL);
		if (pAttrib) {
			if (pAttrib->core.pData) {
				pCtx->alloc.fpFree(pAttrib->core.pData);
				pAttrib->core.pData = NULL;
			}
		}
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &pMesh->faceAttribs);
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &pMesh->cornerAttribs);
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &pMesh->edgeAttribs);
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, &pMesh->vertAttribs);
}

static
StucErr initMeshInWrap(
	StucCtx *pCtx,
	Mesh *pWrap,
	StucMesh meshIn, //passed by value so we can set active attrib domains if missing
	UBitField32 spAttribsToAppend,
	bool *pBuildEdges
) {
	StucErr err = PIX_ERR_SUCCESS;
	err = stucAttemptToSetMissingActiveDomains(&meshIn);
	PIX_ERR_RETURN_IFNOT(err, "");
	stucAliasMeshCoreNoAttribs(&pWrap->core, &meshIn);
	*pBuildEdges = !meshIn.edgeCount;
	if (*pBuildEdges) {
		printf("no edge list found, building one\n");
		PIX_ERR_RETURN_IFNOT_COND(
			err,
			!meshIn.edgeAttribs.count,
			"in-mesh has edge attribs, yet no edge list"
		);
		pWrap->core.pEdges = pCtx->alloc.fpMalloc(sizeof(I32) * pWrap->core.cornerCount);
		err = stucBuildEdgeList(
			pCtx,
			&pWrap->core,
			pWrap->core.pEdges,
			&pWrap->core.edgeCount
		);
		PIX_ERR_RETURN_IFNOT(err, "failed to build edge list");
		printf("finished building edge list\n");
	}
	err = appendSpAttribsToInMesh(pCtx, pWrap, &meshIn, spAttribsToAppend);
	PIX_ERR_RETURN_IFNOT(err, "");
	stucSetAttribOrigins(&pWrap->core.meshAttribs, STUC_ATTRIB_ORIGIN_MESH_IN);
	stucSetAttribOrigins(&pWrap->core.faceAttribs, STUC_ATTRIB_ORIGIN_MESH_IN);
	stucSetAttribOrigins(&pWrap->core.cornerAttribs, STUC_ATTRIB_ORIGIN_MESH_IN);
	stucSetAttribOrigins(&pWrap->core.edgeAttribs, STUC_ATTRIB_ORIGIN_MESH_IN);
	stucSetAttribOrigins(&pWrap->core.vertAttribs, STUC_ATTRIB_ORIGIN_MESH_IN);

	err = stucAssignActiveAliases(
		pCtx,
		pWrap,
		~STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) { //all except for
			STUC_ATTRIB_USE_PART,
			STUC_ATTRIB_USE_USG,
			STUC_ATTRIB_USE_EDGE_LEN
		})),
		STUC_DOMAIN_NONE
	);
	PIX_ERR_RETURN_IFNOT(err, "");

	stucBuildEdgeAdj(pWrap);
	stucBuildSeamAndPreserveTables(pWrap);

	//set sp
	stucSetAttribCopyOpt(
		pCtx,
		&pWrap->core, 
		STUC_ATTRIB_DONT_COPY,
		spAttribsToAppend | STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) {
			STUC_ATTRIB_USE_WSCALE,
			STUC_ATTRIB_USE_NORMALS_VERT
		}))
	);
	//set required
	stucSetAttribCopyOpt(
		pCtx,
		&pWrap->core,
		STUC_ATTRIB_COPY,
		STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) {
			STUC_ATTRIB_USE_POS,
			STUC_ATTRIB_USE_UV,
			STUC_ATTRIB_USE_NORMAL,
			STUC_ATTRIB_USE_IDX
		}))
	);

	return err;
}

StucErr stucMapToMesh(
	StucCtx *pCtx,
	I32 threadId,
	const StucMapArr *pMapArr,
	const StucMesh *pMeshIn,
	const StucAttribIndexedArr *pInIndexedAttribs,
	StucOutArr *pOutArr,
	V2_F32 *pUvScaleOut,
	bool keepExistingIdxAttribs,
	bool triangulate,
	bool splitParts
) {
	StucErr err = PIX_ERR_SUCCESS;
	StucCark cark = {0};
	if (pCtx->logEnabled) {
		err = initCarkOut(&pCtx->alloc, &pCtx->io, pCtx->threadCount, &cark);
		PIX_ERR_RETURN_IFNOT(err, "");
	}

	Mesh meshInWrap = {0};
	bool builtEdges = false;
	PIX_ERR_THROW_IFNOT_COND(err, pMeshIn, "", 0);
	err = stucValidateMesh(&pCtx->alloc, pMeshIn, false, false);
	PIX_ERR_THROW_IFNOT(err, "invalid in-mesh", 0);
	UBitField32 spAttribsToAppend = STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) {
		STUC_ATTRIB_USE_TANGENT,
		STUC_ATTRIB_USE_BITANGENT,
		STUC_ATTRIB_USE_SEAM_EDGE,
		STUC_ATTRIB_USE_SEAM_VERT,
		STUC_ATTRIB_USE_NUM_ADJ_PRESERVE,
		STUC_ATTRIB_USE_EDGE_FACES,
		STUC_ATTRIB_USE_EDGE_CORNERS
	}));
	err = initMeshInWrap(
		pCtx,
		&meshInWrap,
		*(StucMesh *)pMeshIn,
		spAttribsToAppend,
		&builtEdges
	);
	PIX_ERR_THROW_IFNOT(err, "", 0);
	PIX_ERR_THROW_IFNOT_COND(
		err,
		pMapArr && pMapArr->count && pMapArr->pArr,
		"", 0
	);
	err = mapMapArrToMesh(
		pCtx,
		threadId,
		&cark,
		pMapArr,
		&meshInWrap,
		pInIndexedAttribs,
		pOutArr,
		pUvScaleOut,
		keepExistingIdxAttribs,
		splitParts
	);
	PIX_ERR_THROW_IFNOT(err, "", 0);
	if (cark.valid) {
		PIX_ERR_THROW_IFNOT_COND(err, pCtx->logPath.pArr, "log path not set", 0);
		err = carkOutFileSave(&cark.ctx, pCtx->logPath.pArr, true);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}
	if (triangulate) {
		for (I32 i = 0; i < pOutArr->count; ++i) {
			err = stucMeshTriangulate(pCtx, &pOutArr->pArr[i].mesh);
			PIX_ERR_THROW_IFNOT(err, "", 0);
		}
	}
	PIX_ERR_CATCH(0, err, ;);
	if (builtEdges && meshInWrap.core.pEdges) {
		if (meshInWrap.core.pEdges) {
			pCtx->alloc.fpFree(meshInWrap.core.pEdges);
			meshInWrap.core.pEdges = NULL;
		}
	}
	destroyAppendedSpAttribs(pCtx, &meshInWrap.core, spAttribsToAppend);
	if (cark.valid) {
		carkOutDestroy(&cark.ctx);
	}
	return err;
}

StucErr stucUsgArrDestroy(const StucCtx *pCtx, I32 count, StucUsg *pUsgArr) {
	StucErr err = PIX_ERR_NOT_SET;
	for (I32 i = 0; i < count; ++i) {
		err = stucMeshDestroy(pCtx, (StucMesh *)pUsgArr[i].obj.pData);
		PIX_ERR_THROW_IFNOT(err, "", 0);
	}
	pCtx->alloc.fpFree(pUsgArr);
	PIX_ERR_CATCH(0, err, ;)
	return err;
}

StucErr stucAttribArrDestroy(const StucCtx *pCtx, StucAttribArray *pArr) {
	//TODO put this check in more destroy funcs
	PIX_ERR_ASSERT("", !(!pArr->pArr ^ !pArr->count));
	for (I32 i = 0; i < pArr->count; ++i) {
		if (pArr->pArr[i].core.pData) {
			pCtx->alloc.fpFree(pArr->pArr[i].core.pData);
		}
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, pArr);
	return PIX_ERR_SUCCESS;
}

StucErr stucMeshDestroy(const StucCtx *pCtx, StucMesh *pMesh) {
	stucAttribArrDestroy(pCtx, &pMesh->meshAttribs);
	stucAttribArrDestroy(pCtx, &pMesh->faceAttribs);
	stucAttribArrDestroy(pCtx, &pMesh->cornerAttribs);
	stucAttribArrDestroy(pCtx, &pMesh->edgeAttribs);
	stucAttribArrDestroy(pCtx, &pMesh->vertAttribs);
	if(pMesh->pFaces) {
		pCtx->alloc.fpFree(pMesh->pFaces);
	}
	if (pMesh->pCorners) {
		pCtx->alloc.fpFree(pMesh->pCorners);
	}
	if (pMesh->pEdges) {
		pCtx->alloc.fpFree(pMesh->pEdges);
	}
	return PIX_ERR_SUCCESS;
}

StucErr stucGetAttribSize(const StucAttribCore *pAttrib, I32 *pSize) {
	*pSize = stucGetAttribSizeIntern(pAttrib->type);
	return PIX_ERR_SUCCESS;
}

StucErr stucGetAttrib(const char *pName, StucAttribArray *pAttribs, StucAttrib **ppAttrib) {
	*ppAttrib = stucGetAttribIntern(pName, pAttribs, false, NULL, NULL, NULL);
	return PIX_ERR_SUCCESS;
}

StucErr stucAttribGetAsVoid(StucAttribCore *pAttrib, int32_t idx, void **ppOut) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pAttrib && ppOut && idx >= 0, "");
	*ppOut = stucAttribAsVoid(pAttrib, idx);
	return PIX_ERR_SUCCESS;
}

StucErr stucAttribActiveGet(
	StucCtx *pCtx,
	StucMesh *pMesh,
	StucAttribUse use,
	Attrib **ppAttrib
) {
	*ppAttrib = stucGetActiveAttrib(pMesh, use, NULL);
	return PIX_ERR_SUCCESS;
}

StucErr stucGetAttribIndexed(
	const char *pName,
	StucAttribIndexedArr *pAttribs,
	StucAttribIndexed **ppAttrib
) {
	*ppAttrib = stucGetAttribIndexedIntern(pAttribs, pName);
	return PIX_ERR_SUCCESS;
}

void stucMapIndexedAttribsGet(
	StucCtx *pCtx,
	StucMap *pMap,
	StucAttribIndexedArr *pIndexedAttribs
) {
	*pIndexedAttribs = pMap->indexedAttribs;
}

//this should not be called by a callback called from uv-stucco
StucErr stucWaitForJobs(
	StucCtx *pCtx,
	I32 count,
	PixthJob *pHandles,
	bool wait,
	bool *pDone
) {
	return pCtx->threadPool.fpWaitForJobs(
		&pCtx->threadPool.handle,
		count,
		pHandles,
		0,
		wait,
		pDone
	);
}

StucErr stucJobGetErrs(
	StucCtx *pCtx,
	I32 jobCount,
	PixthJob *pJobHandles
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_ASSERT("", pCtx && pJobHandles);
	PIX_ERR_ASSERT("", jobCount > 0);
	for (I32 i = 0; i < jobCount; ++i) {
		StucErr jobErr = PIX_ERR_NOT_SET;
		err = pCtx->threadPool.fpGetJobErr(
			&pCtx->threadPool.handle,
			pJobHandles + i,
			&jobErr
		);
		PIX_ERR_THROW_IFNOT_COND(err, jobErr == PIX_ERR_SUCCESS, "", 0);
	}
	PIX_ERR_CATCH(0, err, ;);
	return err;
}

StucErr stucAttribSpIsValid(
	StucCtx *pCtx,
	const AttribCore *pCore,
	StucDomain domain
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pCore, "");
	return 
		stucAttribSpTypeGet(pCtx, pCore->use) == pCore->type &&
		stucAttribSpDomainGet(pCtx, pCore->use) == domain;
}

//TODO move funcs like these out of uv-stucco.c. eg move this one into attrib_utils.c
StucErr stucAttribGetAllDomains(
	StucCtx *pCtx,
	StucMesh *pMesh,
	const char *pName,
	StucAttrib **ppAttrib,
	I32 *pIdx,
	StucDomain *pDomain
) {
	for (I32 i = STUC_DOMAIN_FACE; i <= STUC_DOMAIN_VERT; ++i) {
		AttribArray *pArr = stucGetAttribArrFromDomain(pMesh, i);
		I32 idx = 0;
		Attrib *pAttrib = stucGetAttribIntern(pName, pArr, false, NULL, NULL, &idx);
		if (pAttrib) {
			if (ppAttrib) {
				*ppAttrib = pAttrib;
			}
			if (pIdx) {
				*pIdx = idx;
			}
			if (pDomain) {
				*pDomain = i;
			}
			break;
		}
	}
	return PIX_ERR_SUCCESS;
}

StucErr stucAttribGetAllDomainsConst(
	StucCtx *pCtx,
	const StucMesh *pMesh,
	const char *pName,
	const StucAttrib **ppAttrib,
	I32 *pIdx,
	StucDomain *pDomain
) {
	return stucAttribGetAllDomains(
		pCtx,
		(StucMesh *)pMesh,
		pName,
		(StucAttrib **)ppAttrib,
		pIdx,
		pDomain
	);
}

StucErr stucAttribArrGet(
	StucCtx *pCtx,
	StucMesh *pMesh,
	StucDomain domain,
	StucAttribArray **ppArr
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pMesh && ppArr, "");
	*ppArr = stucGetAttribArrFromDomain(pMesh, domain);
	return err;
}

StucErr stucAttribArrGetConst(
	StucCtx *pCtx,
	const StucMesh *pMesh,
	StucDomain domain,
	const StucAttribArray **ppArr
) {
	return stucAttribArrGet(
		pCtx,
		(StucMesh *)pMesh,
		domain,
		(AttribArray **)ppArr
	);
}

StucErr stucAttribGetCompType(
	StucCtx *pCtx,
	StucAttribType type,
	StucAttribType *pCompType
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pCompType, "");
	*pCompType = stucAttribGetCompTypeIntern(type);
	return err;
}

StucErr stucAttribTypeGetVecSize(
	StucCtx *pCtx,
	StucAttribType type,
	I32 *pSize
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pSize, "");
	*pSize = stucAttribTypeGetVecSizeIntern(type);
	return err;
}

StucErr stucDomainCountGet(
	StucCtx *pCtx,
	const StucMesh *pMesh,
	StucDomain domain,
	int32_t *pCount
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pMesh && pCount, "");
	*pCount = stucDomainCountGetIntern(pMesh, domain);
	return err;
}

StucErr stucAttribIndexedArrDestroy(StucCtx *pCtx, StucAttribIndexedArr *pArr) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pArr, "");
	PIX_ERR_ASSERT("", !(!pArr->pArr ^ !pArr->count));
	for (I32 i = 0; i < pArr->count; ++i) {
		if (pArr->pArr[i].core.pData) {
			pCtx->alloc.fpFree(pArr->pArr[i].core.pData);
		}
	}
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, pArr);
	return err;
}

StucErr stucMapArrDestroy(StucCtx *pCtx, StucMapArr *pMapArr) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pMapArr, "");
	PIXALC_DYN_ARR_DESTROY(&pCtx->alloc, pMapArr);
	return err;
}

StucErr stucObjectInit(
	StucCtx *pCtx,
	StucObject *pObj,
	StucMesh *pMesh,
	const Stuc_M4x4 *pTransform
) {
	StucErr err = PIX_ERR_SUCCESS;
	PIX_ERR_RETURN_IFNOT_COND(err, pCtx && pObj, "");
	pObj->pData = (StucObjectData *)pMesh;
	if (pTransform) {
		pObj->transform = *pTransform;
	}
	else {
		pObj->transform = PIX_MATH_IDENT_MAT4X4;
	}
	return err;
}

void stucLogEnableSet(StucCtx *pCtx, bool value) {
	pCtx->logEnabled = value;
}

StucErr stucLogPathSet(StucCtx *pCtx, const char *pPath) {
	StucErr err = PIX_ERR_SUCCESS;
	I32 lenMax = pixioPathMaxGet();
	I32 len = (I32)strnlen(pPath, lenMax);
	PIX_ERR_RETURN_IFNOT_COND(err, len > 0 && len < lenMax, "invalid path")
	PIXALC_DYN_ARR_RESIZE(&pCtx->alloc, &pCtx->logPath, len + 1);
	memcpy(pCtx->logPath.pArr, pPath, len + 1);
	return err;
}
