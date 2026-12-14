/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#ifndef GAME_CLIENT_TEXTURE_ARRAY_H
#define GAME_CLIENT_TEXTURE_ARRAY_H

#include <base/tl/array.h>
#include <engine/graphics.h>

class CTextureArray
{
	IGraphics::CTextureHandle m_Texture;
	int m_Width;
	int m_Height;
	int m_Layers;
	int m_Format;

public:
	CTextureArray();
	bool Create(IGraphics *pGraphics, int Width, int Height, int Layers, int Format, const void *pData);
	void UploadLayer(IGraphics *pGraphics, int Layer, const void *pData);
	void Unload(IGraphics *pGraphics);
	bool IsValid() const { return m_Texture.IsValid(); }
	IGraphics::CTextureHandle Texture() const { return m_Texture; }
	int Width() const { return m_Width; }
	int Height() const { return m_Height; }
	int Layers() const { return m_Layers; }
	int Format() const { return m_Format; }
	int LayerSize() const;
};

class CTextureArrayPacker
{
public:
	struct CImage
	{
		int m_Width;
		int m_Height;
		int m_Format;
		const void *m_pData;
	};
	struct CPlacement
	{
		int m_Array;
		int m_Layer;
		CPlacement() : m_Array(-1), m_Layer(0) {}
		bool IsValid() const { return m_Array >= 0; }
	};

private:
	array<CImage> m_lImages;

public:
	CTextureArrayPacker();
	void Reset();
	int Add(int Width, int Height, int Format, const void *pData);
	int NumImages() const { return m_lImages.size(); }
	bool Pack(IGraphics *pGraphics, int MaxLayers, array<CTextureArray> *pArrays, array<CPlacement> *pPlacements) const;
};

#endif
