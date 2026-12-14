/* (c) Teeworlds Archive Project Contributors. See license.txt. */
#ifndef GAME_CLIENT_TEXTURE_ARRAY_H
#define GAME_CLIENT_TEXTURE_ARRAY_H

#include <base/tl/array.h>
#include <engine/graphics.h>

// A texture array with a fixed layer count, image size and pixel format.
class CTextureArray
{
	IGraphics::CTextureHandle m_Texture;
	int m_Width;
	int m_Height;
	int m_Layers;
	int m_Format;

public:
	CTextureArray();
	// Creates the array and uploads all layers in one call.
	bool Create(IGraphics *pGraphics, int Width, int Height, int Layers, int Format, const void *pData);
	// Replaces one layer and refreshes its mipmaps.
	void UploadLayer(IGraphics *pGraphics, int Layer, const void *pData);
	// Releases the GPU texture and clears the stored dimensions.
	void Unload(IGraphics *pGraphics);
	bool IsValid() const { return m_Texture.IsValid(); }
	IGraphics::CTextureHandle Texture() const { return m_Texture; }
	int Width() const { return m_Width; }
	int Height() const { return m_Height; }
	int Layers() const { return m_Layers; }
	int Format() const { return m_Format; }
	int LayerSize() const;
};

// Groups images of equal size and format into one or more texture arrays.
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
	// Placement of an added image in the packed arrays.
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
	// Adds an image and returns its index for placement lookup.
	int Add(int Width, int Height, int Format, const void *pData);
	int NumImages() const { return m_lImages.size(); }
	// Packs all images and fills the caller-owned arrays and placements.
	bool Pack(IGraphics *pGraphics, int MaxLayers, array<CTextureArray> *pArrays, array<CPlacement> *pPlacements) const;
};

#endif
