/* 
SPDX-FileCopyrightText: 2025 Caleb Dawson
SPDX-License-Identifier: Apache-2.0
*/

#pragma once

#include <stdint.h>

#include <pixenals_alloc_utils.h>
#include <pixenals_math_utils.h>
#include <pixenals_mesh_utils.h>
#include <cluster_tree_2d.h>

#include <uv_stucco.h>
#include <types.h>

//is it worth just putting pData at the start of Attrib,
//so you can just have pNormalAttrib and remove pNormal.
//or would having to cast all the time be too annoying?
//probably
//TODO maybe combine I8 flags into a single 'StucEdgeFlags' or 'StucVertFlags' attrib?
//Like you could have edge preserve, edge receive and seam edge in a
//single attrib. Is it worth it? They don't take up much atm. If more flags were added
//it'd might be worth considering
typedef struct Mesh {
	StucMesh core;
	//aliases to special attribs
	Stuc_V3_F32 *pPos;
	Stuc_V3_F32 *pNormals;
	Stuc_V3_F32 *pTangents;
	Stuc_V3_F32 *pBitangents;
	F32 *pWScale;
	Stuc_V2_F32 *pUvs;
	I8 *pEdgePreserve;
	I8 *pVertPreserve;
	I8 *pPart;
	I32 *pUsg;
	//it'd be ideal if this were unsigned, do dcc's usually store mats unsigned though?
	//probably not worth it tbh, i've never see an object with 128 mat slots let alone 256
	I8 *pMatIdx;
	F32 *pEdgeLen;
	I8 *pSeamEdge;
	I8 *pSeamVert;
	I8 *pNumAdjPreserve;
	Stuc_V2_I32 *pEdgeFaces;
	Stuc_V2_I8 *pEdgeCorners;
	Stuc_V3_F32 *pVertNormals;
	I32 faceBufSize;
	I32 cornerBufSize;
	I32 edgeBufSize;
	I32 vertBufSize;
} Mesh;

typedef struct MeshArr {
	Mesh *pArr;
	I32 size;
	I32 count;
} MeshArr;

typedef struct MeshCounts {
	I32 faces;
	I32 corners;
	I32 edges;
	I32 verts;
} MeshCounts;

//TODO replace start and end with PixtyRange
typedef struct FaceRange {
	PixmshFaceRange range;
	I32 idx;
} FaceRange;

typedef PixmshFaceCorner FaceCorner;

typedef struct FaceTriangulated {
	I32 idx;
	I32 count;
} FaceTriangulated;

typedef struct TriCache {
	FaceTriangulated *pArr;
	PixalcLinAlloc alloc;
} TriCache;

//TODO add separator comments between unrelated types/ funcs/ etc

typedef struct BorderEdge {
	FaceCorner corner;
} BorderEdge;

typedef struct BorderEdgeArr {
	BorderEdge *pArr;
	I32 size;
	I32 count;
} BorderEdgeArr;

typedef struct Border {
	BorderEdgeArr arr;
	//I32 len;
} Border;

typedef struct BorderArr {
	Border *pArr;
	I32 size;
	I32 count;
	I32 outer;
} BorderArr;

typedef struct StucIsland {
	BorderArr borders;
	PixtyRange faces;
} StucIsland;

typedef struct StucSubIsland {
	StucIsland core;
} StucSubIsland;

typedef struct StucSubIslandArr {
	StucSubIsland *pArr;
	I32 *pFaces;
	I32 size;
	I32 count;
	I32 faceCount;
} StucSubIslandArr;

typedef struct StucInIsland {
	StucIsland core;
	StucSubIslandArr sub;
	PixuctHTable borderTable;
	ClutreBb bb;
	I32 wind;
	V2_F32 tbMag;
} StucInIsland;

typedef struct StucInIslandArr {
	StucInIsland *pArr;
	PixuctHTableMem tableMem;
	I32Arr faces;
	I32 *pFaceIsland;
	I32 size;
	I32 count;
	I32 faceCount;
} StucInIslandArr;

static inline
const I8 *stucTriGet(const TriCache *pCache, I32 face, I32 idx) {
	if (!pCache->pArr || idx >= pCache->pArr[face].count) {
		return NULL;
	}
	return (I8 *)pixalcLinAllocIdxConst(&pCache->alloc, pCache->pArr[face].idx) + idx * 3;
}

void stucCreateMesh(const StucCtx *pCtx, StucObject *pObj, StucObjectType type);
I32 stucMeshAddFace(const StucCtx *pCtx, Mesh *pMesh, bool *pRealloced);
I32 stucMeshAddCorner(const StucCtx *pCtx, Mesh *pMesh, bool *pRealloced);
I32 stucMeshAddEdge(const StucCtx *pCtx, Mesh *pMesh, bool *pRealloced);
I32 stucMeshAddVert(const StucCtx *pCtx, Mesh *pMesh, bool *pRealloced);
void stucReallocMeshToFit(const StucCtx *pCtx, Mesh *pMesh);
void stucMeshSetLastFace(const StucCtx *pCtx, Mesh *pMesh);
bool stucCheckIfMesh(const StucObjectData type);
void stucAddToMeshCounts(
	MeshCounts *pCounts,
	const Mesh *pMeshSrc
);
void stucApplyObjTransform(StucObject *pObj);
StucErr stucMergeObjArr(
	StucCtx *pCtx,
	Mesh *pMesh,
	const StucObjArr *pObjArr,
	bool setCommon
);
static inline
FaceRange stucGetFaceRange(const StucMesh *pMesh, I32 idx) {
	PIX_ERR_ASSERT("", idx >= 0 && idx < pMesh->faceCount);
	FaceRange face = {.idx = idx, .range.start = pMesh->pFaces[idx]};
	I32 end = pMesh->pFaces[idx + 1];
	PIX_ERR_ASSERT("", face.range.start >= 0 && end <= pMesh->cornerCount);
	PIX_ERR_ASSERT("", face.range.start < end);
	face.range.size = end - face.range.start;
	PIX_ERR_ASSERT("", face.range.size >= 3);
	return face;
}
StucErr stucValidateMesh(
	const StucAlloc *pAlloc,
	const StucMesh *pMesh,
	bool checkEdges,
	bool posOnly
);
void stucAliasMeshCoreNoAttribs(StucMesh *pDest, StucMesh *pSrc);
I32 stucGetDomainSize(const Mesh *pMesh, StucDomain domain);
I32 stucDomainCountGetIntern(const StucMesh *pMesh, StucDomain domain);
static inline
I32 stucGetCornerPrev(I32 corner, const FaceRange *pFace) {
	I32 prev = corner ? corner - 1 : pFace->range.size - 1;
	PIX_ERR_ASSERT("", prev >= 0 && prev < pFace->range.size);
	return prev;
}
static inline
I32 stucGetCornerNext(I32 corner, const FaceRange *pFace) {
	PIX_ERR_ASSERT("", corner < pFace->range.size);
	I32 next = (corner + 1) % pFace->range.size;
	PIX_ERR_ASSERT("", next >= 0);
	return next;
}
bool stucGetIfSeamEdge(const Mesh *pMesh, I32 edge);
bool stucGetIfMatBorderEdge(const Mesh *pMesh, I32 edge);
void stucGetAdjCorner(const Mesh *pMesh, FaceCorner corner, FaceCorner *pAdjCorner);
static inline
V3_F32 stucGetVertPos(const void *pMeshRaw, PixmshFaceRange face, I32 corner) {
	PIX_ERR_ASSERT("", corner >= 0 && corner < face.size);
	const Mesh *pMesh = pMeshRaw;
	return pMesh->pPos[pMesh->core.pCorners[face.start + corner]];
}
//TODO replace FaceRange with PixtyRange in these callbacks, for compatability with pixmsh
static inline
V2_F32 stucGetVertPosAsV2(const void *pMeshRaw, PixmshFaceRange face, I32 corner) {
	PIX_ERR_ASSERT("", corner >= 0 && corner < face.size);
	const Mesh *pMesh = pMeshRaw;
	return *(V2_F32 *)&pMesh->pPos[pMesh->core.pCorners[face.start + corner]];
}
static inline
V2_F32 stucGetUvPos(const void *pMeshRaw, PixmshFaceRange face, I32 corner) {
	PIX_ERR_ASSERT("", corner >= 0 && corner < face.size);
	const Mesh *pMesh = pMeshRaw;
	return pMesh->pUvs[face.start + corner];
}
static inline
V3_F32 stucGetUvPosAsV3(const void *pMeshRaw, PixmshFaceRange face, I32 corner) {
	PIX_ERR_ASSERT("", corner >= 0 && corner < face.size);
	const Mesh *pMesh = pMeshRaw;
	V2_F32 uv =  pMesh->pUvs[face.start + corner];
	return (V3_F32){.d = {uv.d[0], uv.d[1]}};
}
I32 stucGetMeshVert(const StucMesh *pMesh, FaceCorner corner);
I32 stucGetMeshEdge(const StucMesh *pMesh, FaceCorner corner);
bool checkForNgonsInMesh(const StucMesh *pMesh);
bool stucQuickCmpMesh(StucCtx *pCtx, const StucMesh *pA, const StucMesh *pB);
bool stucQuickCmpObj(StucCtx *pCtx, const StucObject *pA, const StucObject *pB);
