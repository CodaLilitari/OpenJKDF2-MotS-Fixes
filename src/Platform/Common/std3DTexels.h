#ifndef _STD3D_TEXELS_H
#define _STD3D_TEXELS_H

#include <stddef.h>
#include <stdint.h>

/* Infernal Machine has pictures with four bits each for red, green, blue and how solid a texel is. Rows
 * may be padded. Red and blue trade places on the way, because the shader swaps them back for every
 * 16-bit picture. */
static inline void std3D_Expand4444(const uint8_t* pSrc, size_t srcStride, uint32_t width, uint32_t height, uint8_t* pDst)
{
    for (uint32_t y = 0; y < height; y++, pSrc += srcStride)
    {
        for (uint32_t x = 0; x < width; x++, pDst += 4)
        {
            const unsigned int low = pSrc[x * 2], high = pSrc[x * 2 + 1];
            pDst[0] = (uint8_t)((low >> 4) * 17);
            pDst[1] = (uint8_t)((high & 15) * 17);
            pDst[2] = (uint8_t)((high >> 4) * 17);
            pDst[3] = (uint8_t)((low & 15) * 17);
        }
    }
}

#endif // _STD3D_TEXELS_H
