/* (c) Teeworlds Archive Project Contributors. See license.txt. */
#include <base/system/mem.h>

#include "texture_array.h"

CTextureArray::CTextureArray() :
	m_Width(0),
	m_Height(0),
	m_Layers(0),
	m_Format(CImageInfo::FORMAT_RGBA)
{
}

int CTextureArray::LayerSize() const
{
	return m_Width * m_Height * CImageInfo::GetPixelSize(m_Format);
}

bool CTextureArray::Create(IGraphics *pGraphics, int Width, int Height, int Layers, int Format, const void *pData)
{
	m_Width = Width;
	m_Height = Height;
	m_Layers = Layers;
	m_Format = Format;
	m_Texture = pGraphics->LoadTextureRaw(Width, Height, Layers, Format, pData, Format, 0);
	return m_Texture.IsValid();
}

void CTextureArray::UploadLayer(IGraphics *pGraphics, int Layer, const void *pData)
{
	if(!m_Texture.IsValid() || Layer < 0 || Layer >= m_Layers)
		return;
	pGraphics->LoadTextureRawSub(m_Texture, 0, 0, Layer, m_Width, m_Height, m_Format, pData);
	pGraphics->GenerateMipmaps(m_Texture);
}

void CTextureArray::Unload(IGraphics *pGraphics)
{
	if(m_Texture.IsValid())
		pGraphics->UnloadTexture(&m_Texture);
	m_Width = 0;
	m_Height = 0;
	m_Layers = 0;
}

CTextureArrayPacker::CTextureArrayPacker()
{
}

void CTextureArrayPacker::Reset()
{
	m_lImages.clear();
}

int CTextureArrayPacker::Add(int Width, int Height, int Format, const void *pData)
{
	CImage Image;
	Image.m_Width = Width;
	Image.m_Height = Height;
	Image.m_Format = Format;
	Image.m_pData = pData;
	return m_lImages.add(Image);
}

bool CTextureArrayPacker::Pack(IGraphics *pGraphics, int MaxLayers, array<CTextureArray> *pArrays, array<CPlacement> *pPlacements) const
{
	pArrays->clear();
	pPlacements->clear();
	// Placements stay aligned with image indices even when packing fails.
	for(int i = 0; i < m_lImages.size(); i++)
		pPlacements->add(CPlacement());
	if(MaxLayers <= 0)
		MaxLayers = 1;
	bool AllValid = true;
	for(int i = 0; i < m_lImages.size(); i++)
	{
		if((*pPlacements)[i].m_Array != -1)
			continue;
		const CImage &First = m_lImages[i];
		const int PixelSize = First.m_Width > 0 && First.m_Height > 0 ? CImageInfo::GetPixelSize(First.m_Format) : 0;
		if(PixelSize <= 0 || !First.m_pData)
		{
			(*pPlacements)[i].m_Array = -2;
			AllValid = false;
			continue;
		}
		// Only images with identical size and format share a texture array.
		array<int> lGroup;
		for(int j = i; j < m_lImages.size(); j++)
		{
			const CImage &Image = m_lImages[j];
			if((*pPlacements)[j].m_Array == -1 && Image.m_Width == First.m_Width && Image.m_Height == First.m_Height && Image.m_Format == First.m_Format)
				lGroup.add(j);
		}
		const size_t LayerSize = (size_t) First.m_Width * First.m_Height * PixelSize;
		// Split oversized groups so every array stays within MaxLayers.
		for(int ChunkStart = 0; ChunkStart < lGroup.size(); ChunkStart += MaxLayers)
		{
			const int NumLayers = minimum(MaxLayers, lGroup.size() - ChunkStart);
			unsigned char *pData = (unsigned char *) mem_alloc(LayerSize * NumLayers);
			// A failed upload leaves the placement invalid instead of dropping the image.
			if(!pData)
			{
				for(int Layer = 0; Layer < NumLayers; Layer++)
					(*pPlacements)[lGroup[ChunkStart + Layer]].m_Array = -2;
				AllValid = false;
				continue;
			}
			for(int Layer = 0; Layer < NumLayers; Layer++)
				mem_copy(pData + LayerSize * Layer, m_lImages[lGroup[ChunkStart + Layer]].m_pData, LayerSize);
			const int ArrayIndex = pArrays->add(CTextureArray());
			if(!(*pArrays)[ArrayIndex].Create(pGraphics, First.m_Width, First.m_Height, NumLayers, First.m_Format, pData))
				AllValid = false;
			mem_free(pData);
			for(int Layer = 0; Layer < NumLayers; Layer++)
			{
				CPlacement &Placement = (*pPlacements)[lGroup[ChunkStart + Layer]];
				Placement.m_Array = ArrayIndex;
				Placement.m_Layer = Layer;
			}
		}
	}
	return AllValid;
}
