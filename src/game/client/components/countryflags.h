/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#ifndef GAME_CLIENT_COMPONENTS_COUNTRYFLAGS_H
#define GAME_CLIENT_COMPONENTS_COUNTRYFLAGS_H
#include <base/tl/array.h>
#include <base/tl/sorted_array.h>
#include <base/vmath.h>
#include <game/client/component.h>

class CCountryFlags : public CComponent
{
public:
	struct CCountryFlag
	{
		int m_CountryCode;
		char m_aCountryCodeString[8];
		bool m_Blocked;
		// index into m_lTextureArrays; -1 when the graphic could not be loaded
		int m_TextureIndex;
		int m_Layer;

		bool operator<(const CCountryFlag &Other) const { return str_comp(m_aCountryCodeString, Other.m_aCountryCodeString) < 0; }
	};

	virtual int GetInitAmount() const override;
	virtual void OnInit() override;

	int Num() const;
	const CCountryFlag *GetByCountryCode(int CountryCode) const;
	const CCountryFlag *GetByIndex(int Index, bool SkipBlocked = false) const;
	IGraphics::CTextureHandle Texture(int TextureIndex) const;
	void Render(int CountryCode, const vec4 *pColor, float x, float y, float w, float h, bool AllowBlocked = false);

private:
	enum
	{
		CODE_LB = -1,
		CODE_UB = 999,
		CODE_RANGE = CODE_UB - CODE_LB + 1,

		// all flags share one size; larger custom sets are split into chunks
		FLAG_WIDTH = 128,
		FLAG_HEIGHT = 64,
		FLAGS_PER_TEXTURE = 128,
	};
	sorted_array<CCountryFlag> m_aCountryFlags;
	array<IGraphics::CTextureHandle> m_lTextureArrays;
	int m_CodeIndexLUT[CODE_RANGE];

	void LoadCountryflagsIndexfile();
	void UnloadTextures();
	int AddTexture(int Width, int Height, const void *pData, int Layers);
	void FlushTexture(const unsigned char *pData, int Layers, array<int> &PendingFlags);
};
#endif
