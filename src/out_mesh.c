/* 
SPDX-FileCopyrightText: 2025 Caleb Dawson
SPDX-License-Identifier: Apache-2.0
*/

#include <uv_stucco_intern.h>
#include <utils.h>
#include <attrib_utils.h>
#include <merge_and_snap.h>

StucErr stucAllocOutMesh(
	MapToMeshBasic *pBasic
	//, I32 snappedVerts
) {
	StucErr err = PIX_ERR_SUCCESS;
	const StucAlloc *pAlloc = &pBasic->pCtx->alloc;
	for (I32 i = 0; i < pBasic->partArr.count; ++i) {
		Mesh *pMesh = pBasic->partArr.pArr + i;
		pMesh->core.type.type = STUC_OBJECT_DATA_MESH_INTERN;
		//bufVertTotal -= snappedVerts;
		//pMesh->edgeBufSize = pMesh->cornerBufSize;
		pMesh->core.pFaces = pAlloc->fpMalloc(sizeof(I32) * pMesh->faceBufSize);
		pMesh->core.pCorners = pAlloc->fpMalloc(sizeof(I32) * pMesh->cornerBufSize);
		//pMesh->core.pEdges = pAlloc->fpMalloc(sizeof(I32) * pMesh->edgeBufSize);

		//in-mesh is the active src,
		// unmatched active map attribs will not be marked active
		const Mesh *srcs[2] = {pBasic->pInMesh, pBasic->pMap->pMesh};
		err = stucAllocAttribsFromMeshArr(
			pBasic->pCtx,
			pMesh,
			2,
			srcs,
			0,
			true, true, false, false
		);
		PIX_ERR_THROW_IFNOT(err, "", 0);
		err = stucAssignActiveAliases(
			pBasic->pCtx,
			pMesh,
			STUC_ATTRIB_USE_FIELD(((StucAttribUse[]) {
				STUC_ATTRIB_USE_POS,
				STUC_ATTRIB_USE_UV,
				STUC_ATTRIB_USE_NORMAL
			})),
			STUC_DOMAIN_NONE
		);
	}
	PIX_ERR_CATCH(0, err,
		for (I32 i = 0; i < pBasic->partArr.count; ++i) {
			stucMeshDestroy(pBasic->pCtx, &pBasic->partArr.pArr[i].core);
		}
	;);
	return err;
}

void stucAddVertsToOutMesh(
	MapToMeshBasic *pBasic,
	PixuctHTable *pMergeTable,
	I32 vertAllocIdx
) {
	PixalcLinAlloc *pVertAlloc = pixuctHTableAllocGet(pMergeTable, vertAllocIdx);
	PixalcLinAllocIter iter = {0};
	pixalcLinAllocIterInit(pVertAlloc, (Range) {0, INT32_MAX}, &iter);
	for (; !pixalcLinAllocIterAtEnd(&iter); pixalcLinAllocIterInc(&iter)) {
		VertMerge *pEntry = pixalcLinAllocGetItem(&iter);
		if (vertAllocIdx == 1) { //TODO make an enum for vert alloc types
			VertMergeIntersect *pIntersect = (VertMergeIntersect *)pEntry;
			if (pIntersect->pSnapTo) {
				continue; //vert has been snapped to another - skip
			}
		}
		Mesh *pOutMesh = stucOutMeshFromPart(pBasic, pEntry->key.part);
		I32 vert = stucMeshAddVert(pBasic->pCtx, pOutMesh, NULL);
		pEntry->outVert = vert;
	}
}

typedef struct OutCornerBufCorner {
	I32 mergedVert;
	FaceCorner bufCorner;
	bool intersect;
} OutCornerBufCorner;

typedef struct OutCornerBufArr {
	OutCornerBufCorner *pArr;
	I32 size;
	I32 count;
} OutCornerBufArr;

typedef struct OutCornerBuf {
	OutCornerBufArr buf;
	OutCornerBufArr final;
} OutCornerBuf;

static
PixErr addBufFaceToOutMesh(
	MapToMeshBasic *pBasic,
	StucCark *pCark,
	OutCornerBuf *pOutBuf,
	const BufMesh *pBufMesh,
	PixuctHTable *pMergeTable,
	OutBufIdxArr *pOutBufIdxArr,
	I32 faceIdx
) {
	PixErr err = PIX_ERR_SUCCESS;
	const StucAlloc *pAlloc = &pBasic->pCtx->alloc;
	pOutBuf->buf.count = 0;
	BufFace bufFace = pBufMesh->faces.pArr[faceIdx];
	bool inFaceOnly = true;

	I32 part = stucPartGet(pBasic, bufFace.mapFace);
	PixtyValidIdx8 outMeshIdx = pBasic->partArr.redirArr[part];
	PIX_ERR_ASSERT("", outMeshIdx.valid);
	Mesh *pOutMesh = pBasic->partArr.pArr + outMeshIdx.idx;

	for (I32 i = 0; i < bufFace.size; ++i) {
		FaceCorner bufCorner = {.face = faceIdx, .corner = i};
		MergeTableKey key = {0};
		stucMergeTableGetVertKey(
			pBasic,
			bufFace.tile,
			pBufMesh,
			bufFace.mapFace,
			bufCorner,
			&key
		);
		VertMerge *pEntry = NULL;
		SearchResult result = pixuctHTableGet(
			pMergeTable,
			0,
			&key,
			(void **)&pEntry,
			false,
			NULL,
			NULL,
			mergeTableMakeKey, NULL, NULL, mergeTableEntryCmp
		);
		PIX_ERR_ASSERT("", pEntry && result == PIX_SEARCH_FOUND);
		BufVertType type = bufMeshGetType(pBufMesh, bufCorner);
		if (pEntry->removed) {
			continue;
		}
		if (type == STUC_BUF_VERT_INTERSECT) {
			while (
				pEntry->key.type == STUC_BUF_VERT_INTERSECT &&
				((VertMergeIntersect *)pEntry)->pSnapTo
			) {
				pEntry = ((VertMergeIntersect *)pEntry)->pSnapTo;
			}
		}
		PIX_ERR_ASSERT("", pOutBuf->buf.count <= pOutBuf->buf.size);
		if (pOutBuf->buf.count == pOutBuf->buf.size) {
			pOutBuf->buf.size *= 2;
			pOutBuf->buf.pArr = pAlloc->fpRealloc(
				pOutBuf->buf.pArr,
				pOutBuf->buf.size * sizeof(OutCornerBufCorner)
			);
		}
		inFaceOnly &=
			key.type == STUC_BUF_VERT_SUB_TYPE_IN ||
			key.type == STUC_BUF_VERT_SUB_TYPE_EDGE_IN;
		OutCornerBufCorner *pBufEntry = pOutBuf->buf.pArr + pOutBuf->buf.count;
		pBufEntry->mergedVert = pEntry->linIdx;
		pBufEntry->intersect = pEntry->key.type == STUC_BUF_VERT_INTERSECT;
		pBufEntry->bufCorner = bufCorner;
		pOutBuf->buf.count++;
	}
	pOutBuf->final.count = 0;
	for (I32 i = 0; i < pOutBuf->buf.count; ++i) {
		OutCornerBufCorner vert = pOutBuf->buf.pArr[i];
		I32 iPrev = i ? i - 1 : pOutBuf->buf.count - 1;
		if (vert.intersect == pOutBuf->buf.pArr[iPrev].intersect &&
			vert.mergedVert == pOutBuf->buf.pArr[iPrev].mergedVert
		) {
			continue;
		}
		//not a dup, add
		PIX_ERR_ASSERT("", pOutBuf->final.count <= pOutBuf->final.size);
		if (pOutBuf->final.count == pOutBuf->final.size) {
			pOutBuf->final.size *= 2;
			pOutBuf->final.pArr = pAlloc->fpRealloc(
				pOutBuf->final.pArr,
				pOutBuf->final.size * sizeof(OutCornerBufCorner)
			);
		}
		pOutBuf->final.pArr[pOutBuf->final.count] = vert;
		pOutBuf->final.count++;
	}
	if (pOutBuf->final.count < 3) {
		return err; //skip face
	}
	bool reverseWind = !bufFace.wind && !inFaceOnly;
	I32 outFace = stucMeshAddFace(pBasic->pCtx, pOutMesh, NULL);
	pOutMesh->core.pFaces[outFace] = pOutMesh->core.cornerCount;

	if (pCark->valid) {
		CarkLog log = {0};
		StucStage stage = STUC_STAGE_OUTMESH;
		err = CARK_LOG_START(*pCark, 0, stage, 0, 0, outFace, log);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 0, NULL, &pOutMesh->core.cornerCount);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 1, NULL, &pOutBuf->final.count);
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogComp(&log, 2, NULL, &(I32){0});
		PIX_ERR_RETURN_IFNOT(err, "");
		err = carkOutLogEnd(&log);
		PIX_ERR_RETURN_IFNOT(err, "");
	}

	for (I32 i = 0; i < pOutBuf->final.count; ++i) {
		I32 idx = reverseWind ? pOutBuf->final.count - i - 1 : i;
		I32 outCorner = stucMeshAddCorner(pBasic->pCtx, pOutMesh, NULL);
		I32 newIdx = -1;
		PIXALC_DYN_ARR_ADD(pAlloc, pOutBufIdxArr, newIdx);
		PIX_ERR_ASSERT("", newIdx != -1);
		pOutBufIdxArr->pArr[newIdx] = (OutBufIdx){
			.corner = pOutBuf->final.pArr[idx].bufCorner,
			.mergedVert = pOutBuf->final.pArr[idx].mergedVert,
		};
		pOutMesh->core.pCorners[outCorner] = newIdx;
	}
	return err;
}

void stucAddFacesAndCornersToOutMesh(
	MapToMeshBasic *pBasic,
	StucCark *pCark,
	const BufMeshArr *pBufMeshArr,
	PixuctHTable *pMergeTable,
	OutBufIdxArr *pOutBufIdxArr,
	BufOutRangeTable *pBufOutTable,
	bool clip
) {
	const StucAlloc *pAlloc = &pBasic->pCtx->alloc;
	OutCornerBuf outBuf = {.buf.size = 16, .final.size = 16};
	outBuf.buf.pArr = pAlloc->fpMalloc(outBuf.buf.size * sizeof(OutCornerBufCorner));
	outBuf.final.pArr = pAlloc->fpMalloc(outBuf.final.size * sizeof(OutCornerBufCorner));
	for (I32 i = 0; i < pBufMeshArr->count; ++i) {
		BufOutRange *pRange = pBufOutTable->pTable + pBufOutTable->count;
		*pRange = (BufOutRange){
			.bufMesh = i,
			.clip = clip,
			.rangeIdx = pBufOutTable->count * pBasic->partArr.count
		};
		for (I32 j = 0; j < pBasic->partArr.count; ++j) {
			pBufOutTable->pArr[pRange->rangeIdx + j] = (Range){
				.start = pBasic->partArr.pArr[j].core.cornerCount,
			};
		}
		const BufMesh *pBufMesh = pBufMeshArr->pArr + i;
		for (I32 j = 0; j < pBufMesh->faces.count; ++j) {
			addBufFaceToOutMesh(
				pBasic,
				pCark,
				&outBuf,
				pBufMesh,
				pMergeTable,
				pOutBufIdxArr,
				j
			);
		}
		bool empty = true;
		for (I32 j = 0; j < pBasic->partArr.count; ++j) {
			Range *pPartRange = pBufOutTable->pArr + pRange->rangeIdx + j;
			StucMesh *pPartMesh = &pBasic->partArr.pArr[j].core;
			pPartRange->end = pPartMesh->cornerCount;
			if (pPartRange->start == pPartRange->end) {
				continue;
			}
			empty = false;
		}
		if (!empty) {
			++pBufOutTable->count;
		}
	}
	PIXALC_DYN_ARR_DESTROY(&pBasic->pCtx->alloc, &outBuf.buf);
	PIXALC_DYN_ARR_DESTROY(&pBasic->pCtx->alloc, &outBuf.final);
}

