#include "sithRenderSky.h"

#include "General/stdMath.h"
#include "Engine/sithCamera.h"
#include "Engine/sithIntersect.h"
#include "World/sithSector.h"
#include "World/sithSurface.h"
#include "jk.h"

// Added: what sithRenderSky_WorldToLastWorld has to know about the picture before
static struct
{
    rdMatrix34 view;
    rdVector2 roll; // cosine, sine
    rdVector2 horizon;
    rdVector2 ceiling;
} sithRenderSky_last;

int sithRenderSky_Open(flex_t horizontalPixelsPerRev, flex_t horizontalDist, flex_t ceilingSkyHeight)
{
    sithSector_horizontalPixelsPerRev_idk = horizontalPixelsPerRev * 0.0027777778;
    sithSector_horizontalDist = horizontalDist;
    sithSector_ceilingSky = ceilingSkyHeight;
    sithSector_zMaxVec.x = 0.0;
    sithSector_zMaxVec.y = 0.0;
    sithSector_zMaxVec.z = ceilingSkyHeight;
    sithSector_horizontalPixelsPerRev = horizontalPixelsPerRev;
    sithSector_zMinVec.x = 0.0;
    sithSector_zMinVec.y = 0.0;
    sithSector_zMinVec.z = -ceilingSkyHeight;
    return 1;
}

// Added: both skies measure their picture in texels. Infernal Machine's coordinates count whole pictures.
static rdVector2 sithRenderSky_PictureScale(const sithSurfaceInfo* pSurfaceInfo)
{
    rdVector2 scale = {1.0, 1.0};
    if (Main_bIndy)
    {
        const rdMaterial* pMaterial = pSurfaceInfo->face.material;
        const rdTexinfo* pTexinfo = pMaterial ? pMaterial->texinfos[0] : NULL;
        if (pTexinfo && pTexinfo->texture_ptr)
        {
            scale.x = 1.0 / (flex_t)(pTexinfo->texture_ptr->width_minus_1 + 1);
            scale.y = 1.0 / (flex_t)(pTexinfo->texture_ptr->height_minus_1 + 1);
        }
    }
    return scale;
}

void sithRenderSky_Close()
{
}

void sithRenderSky_Update()
{
    sithSector_flt_8553C0 = sithSector_horizontalDist / rdCamera_g_pCurCamera->focalLength;
    stdMath_SinCos(sithCamera_g_pCurCamera->lookPYR.z, &sithSector_flt_8553F4, &sithSector_flt_8553C8);
    sithSector_flt_8553B8 = -(sithCamera_g_pCurCamera->lookPYR.y * sithSector_horizontalPixelsPerRev_idk);
    sithSector_flt_8553C4 = -(sithCamera_g_pCurCamera->lookPYR.x * sithSector_horizontalPixelsPerRev_idk);
}

// As seen in: Return Home to Sulon
void sithRenderSky_HorizonFaceToPlane(rdProcEntry *pProcEntry, sithSurfaceInfo *pSurfaceInfo, uint32_t num_vertices)
{
    rdVector2 *pVertUV;
    rdVector3 *pVertXYZ;
    flex_d_t tmp1;
    flex_d_t tmp2;

    pProcEntry->geometryMode = sithRender_geoMode > RD_GEOMETRY_FULL ? RD_GEOMETRY_FULL : sithRender_geoMode;
    pProcEntry->lightingMode = sithRender_lightMode > RD_LIGHTMODE_FULLYLIT ? RD_LIGHTMODE_FULLYLIT : sithRender_lightMode;
    pProcEntry->textureMode = sithRender_texMode > RD_TEXTUREMODE_AFFINE ? RD_TEXTUREMODE_AFFINE : sithRender_texMode;
    
    pVertUV = pProcEntry->aTexVerticies;
    pVertXYZ = pProcEntry->aVertices;
    const rdVector2 pictureScale = sithRenderSky_PictureScale(pSurfaceInfo); // Added

    while ( num_vertices )
    {
#ifdef TARGET_TWL
        rdVector3 proj;
        rdCamera_g_pCurCamera->fnProjectLstClip(&proj, pVertXYZ, 1);
        tmp1 = (proj.x - rdCamera_g_pCurCamera->pCanvas->half_screen_width) * sithSector_flt_8553C0;
        tmp2 = (proj.y - rdCamera_g_pCurCamera->pCanvas->half_screen_height) * sithSector_flt_8553C0;

        flex_t prev_z = pVertXYZ->y;
        pVertXYZ->y = rdCamera_g_pCurCamera->pClipFrustum->farPlane - 0.1;

        pVertXYZ->x /= prev_z;
        pVertXYZ->x *= pVertXYZ->y;
        pVertXYZ->z /= prev_z;
        pVertXYZ->z *= pVertXYZ->y;
#else
        pVertXYZ->z = rdCamera_g_pCurCamera->pClipFrustum->farPlane; // farPlane
        tmp1 = (pVertXYZ->x - rdCamera_g_pCurCamera->pCanvas->half_screen_width) * sithSector_flt_8553C0;
        tmp2 = (pVertXYZ->y - rdCamera_g_pCurCamera->pCanvas->half_screen_height) * sithSector_flt_8553C0;
#endif

        pVertUV->x = tmp1 * sithSector_flt_8553C8 - tmp2 * sithSector_flt_8553F4 + sithSector_flt_8553B8;
        pVertUV->y = tmp2 * sithSector_flt_8553C8 + tmp1 * sithSector_flt_8553F4 + sithSector_flt_8553C4;
        pVertUV->x *= pictureScale.x;
        pVertUV->y *= pictureScale.y;
        rdVector_Add2Acc(pVertUV, &sithWorld_g_pCurrentWorld->horizonSkyOffset);
        rdVector_Add2Acc(pVertUV, &pSurfaceInfo->face.texVertOffset);

        ++pVertXYZ;
        ++pVertUV;
        --num_vertices;
    }
}

// As seen in: Canyon Oasis, Droidworks' `Pulley`
void sithRenderSky_CeilingFaceToPlane(rdProcEntry *pProcEntry, sithSurfaceInfo *pSurfaceInfo, rdVector3 *pUntransformedVerts, uint32_t num_vertices)
{
    rdVector2 *pVertUV;
    rdVector3 a1a;
    rdVector3 a2a;
    rdVector3 vertex_out;

    pProcEntry->geometryMode = sithRender_geoMode > RD_GEOMETRY_FULL ? RD_GEOMETRY_FULL : sithRender_geoMode;
    pProcEntry->lightingMode = sithRender_lightMode > RD_LIGHTMODE_FULLYLIT ? RD_LIGHTMODE_FULLYLIT : sithRender_lightMode;
    // Weird, no texture mode, though idk if the affine mode even worked
#ifdef TARGET_TWL
    pProcEntry->textureMode = sithRender_texMode > RD_TEXTUREMODE_AFFINE ? RD_TEXTUREMODE_AFFINE : sithRender_texMode;
#endif

    const rdVector2 pictureScale = sithRenderSky_PictureScale(pSurfaceInfo); // Added

    // TODO: Clamp aVertices to horizon? Would be easier to just have a skybox tbh
#ifdef QOL_IMPROVEMENTS
    //BOOL bHitTestFailed = false;
#endif

    for (uint32_t i = 0; i < num_vertices; i++)
    {
        rdMatrix_TransformPoint34(&a2a, &pUntransformedVerts[i], &rdCamera_g_camMatrix);
        rdVector_Sub3Acc(&a2a, &sithCamera_g_pCurCamera->lookPos);

        // This seems to bug out when a2a.z < 0.0 (not sure how that's even happening)
        rdVector_Normalize3(&a1a, &a2a);

        const flex_t hitTestMaxZ = 1000.0;
        flex_t tmp = 0.0;
        if (!sithIntersect_CheckSphereHit(&sithCamera_g_pCurCamera->lookPos, &a1a, hitTestMaxZ, 0.0, &sithSector_surfaceNormal, &sithSector_zMaxVec, &tmp, 0)) {
            tmp = hitTestMaxZ;
#ifdef QOL_IMPROVEMENTS
            /*bHitTestFailed = true;
            break;*/
#endif
        }
        rdVector_Scale3Acc(&a1a, tmp);
        pVertUV = &pProcEntry->aTexVerticies[i];
        rdVector_Add3Acc(&a1a, &sithCamera_g_pCurCamera->lookPos);
        rdVector_Scale2(pVertUV, (rdVector2*)&a1a, 16.0);

        pVertUV->x *= pictureScale.x; // Altered: was commented out
        pVertUV->y *= pictureScale.y;

        rdVector_Add2Acc(pVertUV, &sithWorld_g_pCurrentWorld->ceilingSkyOffset);
        rdVector_Add2Acc(pVertUV, &pSurfaceInfo->face.texVertOffset);
        rdMatrix_TransformPoint34(&vertex_out, &a1a, &sithCamera_g_pCurCamera->rdCamera.orient);

#ifdef TARGET_TWL
        flex_t prev_z = pProcEntry->aVertices[i].y;
        vertex_out.y *= 0.15;
        pProcEntry->aVertices[i].y = vertex_out.y;
        pProcEntry->aVertices[i].y = stdMath_Clamp(pProcEntry->aVertices[i].y, 0.0f, rdCamera_g_pCurCamera->pClipFrustum->farPlane - 0.1);
        pProcEntry->aVertices[i].x /= prev_z;
        pProcEntry->aVertices[i].x *= pProcEntry->aVertices[i].y;
        pProcEntry->aVertices[i].z /= prev_z;
        pProcEntry->aVertices[i].z *= pProcEntry->aVertices[i].y;
#else
        pProcEntry->aVertices[i].z = vertex_out.y;
#endif
        // TODO: There's a bug where facing a vertical wall of sky starts dividing strangely
    }

#ifdef QOL_IMPROVEMENTS
    /*if (bHitTestFailed) {
        pProcEntry->geometryMode = RD_GEOMETRY_SOLID;
    }*/
#endif
}

// Added: the same skies for a renderer that draws whole faces in the world. The picture hangs on the view instead of the
// face, so a corner gets three numbers. They are linear in space and may be interpolated along the face. The picture's
// coordinates are (x / z, y / z) everywhere on it. z isn't above 0 where a ceiling sky is out of reach.
void sithRenderSky_WorldToPicture(rdVector3* pOut, const SithSurface* pSurface, const rdVector3* pPos)
{
    const rdVector3* pEye = &sithCamera_g_pCurCamera->lookPos;
    const rdVector2 pictureScale = sithRenderSky_PictureScale(&pSurface->surfaceInfo);
    const rdVector2* pSkyOffset;
    rdVector3 ray;

    rdVector_Sub3(&ray, pPos, pEye);
    if (pSurface->flags & SITH_SURFACE_HORIZON_SKY)
    {
        rdVector3 seen;
        rdMatrix_TransformVector34(&seen, &ray, &rdCamera_g_pCurCamera->orient);
        pOut->x = (seen.x * sithSector_flt_8553C8 + seen.z * sithSector_flt_8553F4) * sithSector_horizontalDist + sithSector_flt_8553B8 * seen.y;
        pOut->y = (seen.x * sithSector_flt_8553F4 - seen.z * sithSector_flt_8553C8) * sithSector_horizontalDist + sithSector_flt_8553C4 * seen.y;
        pOut->z = seen.y;
        pSkyOffset = &sithWorld_g_pCurrentWorld->horizonSkyOffset;
    }
    else
    {
        const flex_t height = sithSector_ceilingSky - pEye->z;
        pOut->z = height > 0.0 ? ray.z / height : 0.0;
        pOut->x = (pEye->x * pOut->z + ray.x) * 16.0;
        pOut->y = (pEye->y * pOut->z + ray.y) * 16.0;
        pSkyOffset = &sithWorld_g_pCurrentWorld->ceilingSkyOffset;
    }
    pOut->x = pOut->x * pictureScale.x + (pSkyOffset->x + pSurface->surfaceInfo.face.texVertOffset.x) * pOut->z;
    pOut->y = pOut->y * pictureScale.y + (pSkyOffset->y + pSurface->surfaceInfo.face.texVertOffset.y) * pOut->z;
}

// Added: a renderer that smooths over time looks for a point where it was in the last picture. A sky's face hasn't moved,
// but what is seen on it has. This gives the place that showed the same spot of the sky, as it was seen by the last camera.
// It is linear in space too.
void sithRenderSky_WorldToLastWorld(rdVector3* pOut, const SithSurface* pSurface, const rdVector3* pPos)
{
    const rdVector3* pEye = &sithCamera_g_pCurCamera->lookPos;
    const rdVector3* pLastEye = &sithRenderSky_last.view.scale;
    rdVector3 ray, step;

    rdVector_Sub3(&ray, pPos, pEye);
    if (pSurface->flags & SITH_SURFACE_HORIZON_SKY)
    {
        const flex_t c = sithRenderSky_last.roll.x, s = sithRenderSky_last.roll.y;
        const flex_t perTexel = sithSector_horizontalDist != 0.0 ? 1.0 / sithSector_horizontalDist : 0.0;
        rdVector3 seen;
        rdVector2 spot;

        // A turn past 180 degrees jumps by a whole revolution of the picture.
        spot.x = sithSector_flt_8553B8 + sithWorld_g_pCurrentWorld->horizonSkyOffset.x - sithRenderSky_last.horizon.x;
        spot.y = sithSector_flt_8553C4 + sithWorld_g_pCurrentWorld->horizonSkyOffset.y - sithRenderSky_last.horizon.y;
        if (spot.x > sithSector_horizontalPixelsPerRev * 0.5)
            spot.x -= sithSector_horizontalPixelsPerRev;
        else if (spot.x < sithSector_horizontalPixelsPerRev * -0.5)
            spot.x += sithSector_horizontalPixelsPerRev;

        rdMatrix_TransformVector34(&seen, &ray, &rdCamera_g_pCurCamera->orient);
        spot.x = seen.x * sithSector_flt_8553C8 + seen.z * sithSector_flt_8553F4 + spot.x * seen.y * perTexel;
        spot.y = seen.x * sithSector_flt_8553F4 - seen.z * sithSector_flt_8553C8 + spot.y * seen.y * perTexel;
        step.x = spot.x * c + spot.y * s;
        step.y = seen.y;
        step.z = spot.x * s - spot.y * c;
        rdMatrix_TransformPoint34(pOut, &step, &sithRenderSky_last.view);
        return;
    }

    const flex_t height = sithSector_ceilingSky - pEye->z;
    const flex_t reach = height > 0.0 ? ray.z / height : 0.0;
    rdVector_Sub3(&step, pEye, pLastEye);
    step.x += (sithWorld_g_pCurrentWorld->ceilingSkyOffset.x - sithRenderSky_last.ceiling.x) / 16.0;
    step.y += (sithWorld_g_pCurrentWorld->ceilingSkyOffset.y - sithRenderSky_last.ceiling.y) / 16.0;
    rdVector_Add3(pOut, pLastEye, &ray);
    rdVector_ScaleAdd3Acc(pOut, &step, reach);
}

// Added: called when a picture is done, for the next one
void sithRenderSky_KeepView()
{
    const SithWorld* pWorld = sithWorld_g_pCurrentWorld;
    sithRenderSky_last.view = rdCamera_g_camMatrix;
    rdVector_Copy3(&sithRenderSky_last.view.scale, &sithCamera_g_pCurCamera->lookPos);
    rdVector_Set2(&sithRenderSky_last.roll, sithSector_flt_8553C8, sithSector_flt_8553F4);
    rdVector_Set2(&sithRenderSky_last.horizon, sithSector_flt_8553B8 + pWorld->horizonSkyOffset.x, sithSector_flt_8553C4 + pWorld->horizonSkyOffset.y);
    sithRenderSky_last.ceiling = pWorld->ceilingSkyOffset;
}
