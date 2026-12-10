/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#include <base/math.h>

#include <engine/console.h>
#include <engine/graphics.h>
#include <engine/shared/config.h>
#include <engine/shared/jsonparser.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include "countryflags.h"
#include "menus.h"

void CCountryFlags::UnloadTextures()
{
	for(int i = 0; i < m_lTextureArrays.size(); i++)
	{
		if(m_lTextureArrays[i].IsValid())
			Graphics()->UnloadTexture(&m_lTextureArrays[i]);
	}
	m_lTextureArrays.clear();
}

int CCountryFlags::AddTexture(int Width, int Height, const void *pData, int Layers)
{
	IGraphics::CTextureHandle Texture = Graphics()->LoadTextureRaw(Width, Height, Layers, CImageInfo::FORMAT_RGBA, pData, CImageInfo::FORMAT_RGBA, 0);
	m_lTextureArrays.add(Texture);
	return m_lTextureArrays.size() - 1;
}

void CCountryFlags::FlushTexture(const unsigned char *pData, int Layers, array<int> &PendingFlags)
{
	if(Layers <= 0)
		return;

	const int TextureIndex = AddTexture(FLAG_WIDTH, FLAG_HEIGHT, pData, Layers);
	for(int i = 0; i < PendingFlags.size(); i++)
	{
		m_aCountryFlags[PendingFlags[i]].m_TextureIndex = TextureIndex;
		m_aCountryFlags[PendingFlags[i]].m_Layer = i;
	}
	PendingFlags.clear();
}

void CCountryFlags::LoadCountryflagsIndexfile()
{
	CJsonParser JsonParser;
	const json_value *pJsonData = JsonParser.ParseFile("countryflags/index.json", Storage());
	if(pJsonData == 0)
	{
		Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "countryflags", JsonParser.Error());
		return;
	}

	// extract data
	const json_value &rInit = (*pJsonData)["country codes"];
	const size_t LayerSize = (size_t) FLAG_WIDTH * FLAG_HEIGHT * CImageInfo::GetPixelSize(CImageInfo::FORMAT_RGBA);
	unsigned char *pLayerData = (unsigned char *) mem_alloc(LayerSize * FLAGS_PER_TEXTURE);
	if(!pLayerData)
	{
		Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "countryflags", "failed to allocate the flag texture buffer");
		return;
	}
	int NumLayers = 0;
	array<int> PendingFlags;

	if(rInit.type == json_object)
	{
		enum
		{
			NUM_INDICES = 2,
		};
		const char *paIndices[NUM_INDICES] = {"custom", "ISO 3166-1"};
		for(int Index = 0; Index < NUM_INDICES; ++Index)
		{
			const json_value &rStart = rInit[(const char *) paIndices[Index]];
			if(rStart.type == json_array)
			{
				for(unsigned i = 0; i < rStart.u.array.length; ++i)
				{
					char aBuf[64];

					// validate country code
					int CountryCode = (json_int_t) rStart[i]["code"];
					if(CountryCode < CODE_LB || CountryCode > CODE_UB)
					{
						str_format(aBuf, sizeof(aBuf), "country code '%i' not within valid code range [%i..%i]", CountryCode, CODE_LB, CODE_UB);
						Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "countryflags", aBuf);
						continue;
					}

					// add entry
					const char *pCountryName = rStart[i]["id"];
					CCountryFlag CountryFlag;
					CountryFlag.m_CountryCode = CountryCode;
					str_copy(CountryFlag.m_aCountryCodeString, pCountryName, sizeof(CountryFlag.m_aCountryCodeString));
					CountryFlag.m_TextureIndex = -1;
					CountryFlag.m_Layer = 0;
					CountryFlag.m_Blocked = false;
					const json_value Check = rStart[i]["blocked"];
					if(Check.type == json_boolean && Check)
						CountryFlag.m_Blocked = true;
					if(Config()->m_ClLoadCountryFlags)
					{
						// load the graphic file
						CImageInfo Info;
						str_format(aBuf, sizeof(aBuf), "countryflags/%s.png", pCountryName);
						if(!Graphics()->LoadPNG(&Info, aBuf, IStorage::TYPE_ALL))
						{
							char aMsg[64];
							str_format(aMsg, sizeof(aMsg), "failed to load '%s'", aBuf);
							Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "countryflags", aMsg);
							continue;
						}

						void *pData = Info.m_pData;
						if(Info.m_Format == CImageInfo::FORMAT_RGB)
						{
							// flags that are stored without alpha still join the RGBA array
							const int NumPixels = Info.m_Width * Info.m_Height;
							unsigned char *pRgba = (unsigned char *) mem_alloc((size_t) NumPixels * 4);
							if(!pRgba)
							{
								mem_free(Info.m_pData);
								continue;
							}
							const unsigned char *pSrc = (const unsigned char *) Info.m_pData;
							for(int p = 0; p < NumPixels; p++)
							{
								pRgba[p * 4 + 0] = pSrc[p * 3 + 0];
								pRgba[p * 4 + 1] = pSrc[p * 3 + 1];
								pRgba[p * 4 + 2] = pSrc[p * 3 + 2];
								pRgba[p * 4 + 3] = 255;
							}
							mem_free(Info.m_pData);
							pData = pRgba;
						}
						else if(Info.m_Format != CImageInfo::FORMAT_RGBA)
						{
							mem_free(Info.m_pData);
							continue;
						}

						if(Info.m_Width == FLAG_WIDTH && Info.m_Height == FLAG_HEIGHT)
						{
							mem_copy(pLayerData + (size_t) NumLayers * LayerSize, pData, LayerSize);
							PendingFlags.add(m_aCountryFlags.size());
							m_aCountryFlags.add_unsorted(CountryFlag);
							NumLayers++;
							if(NumLayers == FLAGS_PER_TEXTURE)
							{
								FlushTexture(pLayerData, NumLayers, PendingFlags);
								NumLayers = 0;
							}
						}
						else
						{
							// custom flags with another size keep their own texture
							CountryFlag.m_TextureIndex = AddTexture(Info.m_Width, Info.m_Height, pData, 1);
							m_aCountryFlags.add_unsorted(CountryFlag);
						}
						mem_free(pData);
					}
					else
						m_aCountryFlags.add_unsorted(CountryFlag);

					// print message
					if(Config()->m_Debug)
					{
						str_format(aBuf, sizeof(aBuf), "loaded country flag '%s'", pCountryName);
						Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "countryflags", aBuf);
					}
				}
			}
		}
	}

	FlushTexture(pLayerData, NumLayers, PendingFlags);
	mem_free(pLayerData);

	// clean up
	m_aCountryFlags.sort_range();

	// find index of default item
	int DefaultIndex = 0, Index = 0;
	for(sorted_array<CCountryFlag>::range r = m_aCountryFlags.all(); !r.empty(); r.pop_front(), ++Index)
		if(r.front().m_CountryCode == -1)
		{
			DefaultIndex = Index;
			break;
		}

	// init LUT
	if(DefaultIndex != 0)
		for(int i = 0; i < CODE_RANGE; ++i)
			m_CodeIndexLUT[i] = DefaultIndex;
	else
		mem_zero(m_CodeIndexLUT, sizeof(m_CodeIndexLUT));
	for(int i = 0; i < m_aCountryFlags.size(); ++i)
		m_CodeIndexLUT[maximum(0, (m_aCountryFlags[i].m_CountryCode - CODE_LB) % CODE_RANGE)] = i;
}

int CCountryFlags::GetInitAmount() const
{
	return 10;
}

void CCountryFlags::OnInit()
{
	// load country flags
	UnloadTextures();
	m_aCountryFlags.clear();
	LoadCountryflagsIndexfile();
	if(!m_aCountryFlags.size())
	{
		Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "countryflags", "failed to load country flags. folder='countryflags/'");
		CCountryFlag DummyEntry;
		DummyEntry.m_CountryCode = -1;
		DummyEntry.m_Blocked = false;
		DummyEntry.m_TextureIndex = -1;
		DummyEntry.m_Layer = 0;
		mem_zero(DummyEntry.m_aCountryCodeString, sizeof(DummyEntry.m_aCountryCodeString));
		m_aCountryFlags.add(DummyEntry);
	}
	m_pClient->m_pMenus->RenderLoading(10);
}

int CCountryFlags::Num() const
{
	return m_aCountryFlags.size();
}

const CCountryFlags::CCountryFlag *CCountryFlags::GetByCountryCode(int CountryCode) const
{
	return GetByIndex(m_CodeIndexLUT[maximum(0, (CountryCode - CODE_LB) % CODE_RANGE)]);
}

const CCountryFlags::CCountryFlag *CCountryFlags::GetByIndex(int Index, bool SkipBlocked) const
{
	if(SkipBlocked)
	{
		for(int i = 0; i < m_aCountryFlags.size(); i++)
			if(!m_aCountryFlags[i].m_Blocked)
				if(!Index--)
					return &m_aCountryFlags[i];
	}
	return &m_aCountryFlags[maximum(0, Index % m_aCountryFlags.size())];
}

IGraphics::CTextureHandle CCountryFlags::Texture(int TextureIndex) const
{
	if(TextureIndex < 0 || TextureIndex >= m_lTextureArrays.size())
		return IGraphics::CTextureHandle();
	return m_lTextureArrays[TextureIndex];
}

void CCountryFlags::Render(int CountryCode, const vec4 *pColor, float x, float y, float w, float h, bool AllowBlocked)
{
	const CCountryFlag *pFlag = GetByCountryCode(CountryCode);
	if(!AllowBlocked && pFlag->m_Blocked)
		pFlag = GetByCountryCode(-1);
	if(pFlag->m_TextureIndex >= 0 && pFlag->m_TextureIndex < m_lTextureArrays.size() && m_lTextureArrays[pFlag->m_TextureIndex].IsValid())
	{
		Graphics()->TextureSet(m_lTextureArrays[pFlag->m_TextureIndex]);
		Graphics()->QuadsBegin();
		Graphics()->QuadsSetSubset(0.0f, 0.0f, 1.0f, 1.0f, pFlag->m_Layer);
		Graphics()->SetColor(pColor->r * pColor->a, pColor->g * pColor->a, pColor->b * pColor->a, pColor->a);
		IGraphics::CQuadItem QuadItem(x, y, w, h);
		Graphics()->SingleQuadDrawTL(&QuadItem);
		Graphics()->QuadsEnd();
	}
	else
	{
		static CTextCursor s_Cursor(10.0f);
		s_Cursor.Reset();
		s_Cursor.MoveTo(x + w / 2, y + h / 2);
		s_Cursor.m_MaxLines = w;
		s_Cursor.m_Align = TEXTALIGN_MC;
		TextRender()->TextOutlined(&s_Cursor, pFlag->m_aCountryCodeString, -1);
	}
}
