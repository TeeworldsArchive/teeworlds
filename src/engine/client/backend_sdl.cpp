/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#include <base/detect.h>
#include <base/system/thread.h>
#include <base/tl/threading.h>

#include <engine/storage.h>

#include <engine/external/glad/gl.h>

#include "backend_sdl.h"
#include "graphics_threaded.h"

// ------------ CGraphicsBackend_Threaded

void CGraphicsBackend_Threaded::ThreadFunc(void *pUser)
{
	CGraphicsBackend_Threaded *pThis = (CGraphicsBackend_Threaded *) pUser;

	while(!pThis->m_Shutdown)
	{
		pThis->m_Activity.wait();
		if(pThis->m_pBuffer)
		{
#ifdef CONF_PLATFORM_MACOS
			CAutoreleasePool AutoreleasePool;
#endif
			const int64 RenderStart = time_get();
			pThis->m_pProcessor->RunBuffer(pThis->m_pBuffer);
			sync_barrier();
			pThis->m_RenderThreadTime += time_get() - RenderStart;
			pThis->m_pBuffer = 0x0;
			pThis->m_BufferDone.signal();
		}
	}
}

CGraphicsBackend_Threaded::CGraphicsBackend_Threaded()
{
	m_pBuffer = 0x0;
	m_pProcessor = 0x0;
	m_pThread = 0x0;
	m_RenderThreadTime = 0;
}

void CGraphicsBackend_Threaded::StartProcessor(ICommandProcessor *pProcessor)
{
	m_Shutdown = false;
	m_pProcessor = pProcessor;
	m_pThread = thread_init(ThreadFunc, this);
	m_BufferDone.signal();
}

void CGraphicsBackend_Threaded::StopProcessor()
{
	m_Shutdown = true;
	m_Activity.signal();
	thread_wait(m_pThread);
}

void CGraphicsBackend_Threaded::RunBuffer(CCommandBuffer *pBuffer)
{
	WaitForIdle();
	m_pBuffer = pBuffer;
	m_Activity.signal();
}

bool CGraphicsBackend_Threaded::IsIdle() const
{
	return m_pBuffer == 0x0;
}

void CGraphicsBackend_Threaded::WaitForIdle()
{
	while(m_pBuffer != 0x0)
		m_BufferDone.wait();
}

// ------------ CCommandProcessorFragment_General

void CCommandProcessorFragment_General::Cmd_Signal(const CCommandBuffer::CSignalCommand *pCommand)
{
	pCommand->m_pSemaphore->signal();
}

bool CCommandProcessorFragment_General::RunCommand(const CCommandBuffer::CCommand *pBaseCommand)
{
	switch(pBaseCommand->m_Cmd)
	{
		case CCommandBuffer::CMD_NOP: break;
		case CCommandBuffer::CMD_SIGNAL: Cmd_Signal(static_cast<const CCommandBuffer::CSignalCommand *>(pBaseCommand)); break;
		default: return false;
	}

	return true;
}

// ------------ CCommandProcessorFragment_Texture

CCommandProcessorFragment_Texture::CCommandProcessorFragment_Texture()
{
	m_pTextureMemoryUsage = 0;
	m_MaxTexSize = 0;
}

int CCommandProcessorFragment_Texture::GetPixelSize(int TexFormat)
{
	switch(TexFormat)
	{
		case CCommandBuffer::TEXFORMAT_RGB:
			return 3;
		case CCommandBuffer::TEXFORMAT_ALPHA:
			return 1;
		case CCommandBuffer::TEXFORMAT_RG:
			return 2;
		case CCommandBuffer::TEXFORMAT_RGBA:
			return 4;
		default:
			return 4;
	}
}

int CCommandProcessorFragment_Texture::NumMipLevels(int Width, int Height)
{
	int Levels = 1;
	while(Width > 1 || Height > 1)
	{
		Width = maximum(1, Width >> 1);
		Height = maximum(1, Height >> 1);
		Levels++;
	}
	return Levels;
}

int CCommandProcessorFragment_Texture::WrapModeToSamplerType(int WrapModeU, int WrapModeV)
{
	int WrapSamplerType = SAMPLER2D_REPEAT_REPEAT;
	switch(WrapModeU)
	{
		case IGraphics::WRAP_REPEAT:
			switch(WrapModeV)
			{
				case IGraphics::WRAP_REPEAT: WrapSamplerType = SAMPLER2D_REPEAT_REPEAT; break;
				case IGraphics::WRAP_CLAMP: WrapSamplerType = SAMPLER2D_REPEAT_CLAMP; break;
				default: dbg_msg("render", "unknown wrapmode v %d", WrapModeV);
			};
			break;
		case IGraphics::WRAP_CLAMP:
			switch(WrapModeV)
			{
				case IGraphics::WRAP_REPEAT: WrapSamplerType = SAMPLER2D_CLAMP_REPEAT; break;
				case IGraphics::WRAP_CLAMP: WrapSamplerType = SAMPLER2D_CLAMP_CLAMP; break;
				default: dbg_msg("render", "unknown wrapmode v %d", WrapModeV);
			};
			break;
		default: dbg_msg("render", "unknown wrapmode u %d", WrapModeU);
	};
	return WrapSamplerType;
}

void CCommandProcessorFragment_Texture::PremultiplyAlpha(unsigned char *pTexels, int NumPixels)
{
	for(int i = 0; i < NumPixels; ++i)
	{
		const float a = (pTexels[i * 4 + 3] / 255.0f);
		pTexels[i * 4 + 0] = (unsigned char) (pTexels[i * 4 + 0] * a);
		pTexels[i * 4 + 1] = (unsigned char) (pTexels[i * 4 + 1] * a);
		pTexels[i * 4 + 2] = (unsigned char) (pTexels[i * 4 + 2] * a);
	}
}

void CCommandProcessorFragment_Texture::ComputeOrthoMatrix(const CCommandBuffer::CState &State, float *pMatrix)
{
	const float aOrthoMatrix[16] = {
		2.0f / (State.m_ScreenBR.x - State.m_ScreenTL.x), 0, 0, 0,
		0, 2.0f / (State.m_ScreenTL.y - State.m_ScreenBR.y), 0, 0,
		0, 0, -1, 0,
		-(State.m_ScreenBR.x + State.m_ScreenTL.x) / (State.m_ScreenBR.x - State.m_ScreenTL.x),
		-(State.m_ScreenBR.y + State.m_ScreenTL.y) / (State.m_ScreenTL.y - State.m_ScreenBR.y), 0, 1};
	mem_copy(pMatrix, aOrthoMatrix, sizeof(aOrthoMatrix));
}

void CCommandProcessorFragment_Texture::BuildQuadIndexBuffer(unsigned int *pIndices, int NumIndices)
{
	int Primq = 0;
	for(int i = 0; i < NumIndices; i += 6)
	{
		pIndices[i + 0] = Primq + 0;
		pIndices[i + 1] = Primq + 1;
		pIndices[i + 2] = Primq + 2;
		pIndices[i + 3] = Primq + 0;
		pIndices[i + 4] = Primq + 2;
		pIndices[i + 5] = Primq + 3;
		Primq += 4;
	}
}

void *CCommandProcessorFragment_Texture::PrepareTextureData(const CCommandBuffer::CTextureCreateCommand *pCommand, int &Width, int &Height)
{
	Width = pCommand->m_Width;
	Height = pCommand->m_Height;
	const int Layers = pCommand->m_Layers;
	void *pTexData = pCommand->m_pData;

	// resample if needed, unless the texels are data (tile index/flag) and must stay verbatim
	if(Layers == 1 && (pCommand->m_Format == CCommandBuffer::TEXFORMAT_RGBA || pCommand->m_Format == CCommandBuffer::TEXFORMAT_RGB) && (pCommand->m_Flags & CCommandBuffer::TEXFLAG_NORESAMPLE) == 0)
	{
		if(Width > m_MaxTexSize || Height > m_MaxTexSize)
		{
			do
			{
				Width >>= 1;
				Height >>= 1;
			} while(Width > m_MaxTexSize || Height > m_MaxTexSize);

			void *pTmpData = RescaleImage(pCommand->m_Width, pCommand->m_Height, Width, Height, pCommand->m_PixelSize, static_cast<const unsigned char *>(pCommand->m_pData));
			if(pTexData != pCommand->m_pData)
				mem_free(pTexData);
			pTexData = pTmpData;
		}
		else if(Width > IGraphics::NUMTILES_DIMENSION && Height > IGraphics::NUMTILES_DIMENSION && (pCommand->m_Flags & CCommandBuffer::TEXFLAG_QUALITY) == 0)
		{
			Width >>= 1;
			Height >>= 1;

			void *pTmpData = RescaleImage(pCommand->m_Width, pCommand->m_Height, Width, Height, pCommand->m_PixelSize, static_cast<const unsigned char *>(pCommand->m_pData));
			if(pTexData != pCommand->m_pData)
				mem_free(pTexData);
			pTexData = pTmpData;
		}
	}

	// use premultiplied alpha for rgba textures
	if(pCommand->m_Format == CCommandBuffer::TEXFORMAT_RGBA)
		PremultiplyAlpha((unsigned char *) pTexData, Width * Height * Layers);

	return pTexData;
}

void CCommandProcessorFragment_Texture::CalcTextureMemSize(int Width, int Height, int Layers, int PixelSize, bool Mipmaps, int &MemSize)
{
	MemSize = Width * Height * Layers * PixelSize;
	if(Mipmaps)
	{
		int TexWidth = Width;
		int TexHeight = Height;
		while(TexWidth > 1 && TexHeight > 1)
		{
			TexWidth >>= 1;
			TexHeight >>= 1;
			MemSize += TexWidth * TexHeight * Layers * PixelSize;
		}
	}
}

// ------------ CCommandProcessorFragment_OpenGL

int CCommandProcessorFragment_OpenGL::TexFormatToOpenGLFormat(int TexFormat)
{
	switch(TexFormat)
	{
		case CCommandBuffer::TEXFORMAT_RGB:
			return GL_RGB;
		case CCommandBuffer::TEXFORMAT_ALPHA:
			return GL_RED;
		case CCommandBuffer::TEXFORMAT_RG:
			return GL_RG;
		case CCommandBuffer::TEXFORMAT_RGBA:
			return GL_RGBA;
		default:
			return GL_RGBA;
	}
}

GLuint CCommandProcessorFragment_OpenGL::CompileShader(GLuint Type, const char *pSource)
{
	GLuint Shader = glCreateShader(Type);
	glShaderSource(Shader, 1, &pSource, NULL);
	glCompileShader(Shader);

	int Success;
	char aInfoLog[512];
	glGetShaderiv(Shader, GL_COMPILE_STATUS, &Success);
	if(!Success)
	{
		glGetShaderInfoLog(Shader, 512, NULL, aInfoLog);
		dbg_msg("render", "Shader compilation failed: %s", aInfoLog);
	}

	return Shader;
}

GLuint CCommandProcessorFragment_OpenGL::CreateShaderProgram(const char *pVertexSource, const char *pFragmentSource)
{
	GLuint VertexShader = CompileShader(GL_VERTEX_SHADER, pVertexSource);
	GLuint FragmentShader = CompileShader(GL_FRAGMENT_SHADER, pFragmentSource);

	GLuint ShaderProgram = glCreateProgram();
	glAttachShader(ShaderProgram, VertexShader);
	glAttachShader(ShaderProgram, FragmentShader);
	glLinkProgram(ShaderProgram);

	// Check for linking errors
	int Success;
	char aInfoLog[512];
	glGetProgramiv(ShaderProgram, GL_LINK_STATUS, &Success);
	if(!Success)
	{
		glGetProgramInfoLog(ShaderProgram, 512, NULL, aInfoLog);
		dbg_msg("render", "shader program linking failed: %s", aInfoLog);
	}

	glDeleteShader(VertexShader);
	glDeleteShader(FragmentShader);

	return ShaderProgram;
}

bool CCommandProcessorFragment_OpenGL::SetState(const CCommandBuffer::CState &State)
{
	// clip
	if(State.m_ClipEnable)
	{
		glScissor(State.m_ClipX, State.m_ClipY, State.m_ClipW, State.m_ClipH);
		if(!m_LastClipEnable)
		{
			glEnable(GL_SCISSOR_TEST);
			m_LastClipEnable = true;
		}
	}
	else if(m_LastClipEnable)
	{
		glDisable(GL_SCISSOR_TEST);
		m_LastClipEnable = false;
	}
	// texture handling
	bool HasValidTexture = false;
	int SrcBlendMode = GL_ONE;
	if(m_LastStainedOnly != State.m_IsStainedOnly)
	{
		glUniform1i(m_RenderShader.m_IsStainedOnlyLoc, State.m_IsStainedOnly ? 1 : 0);
		m_LastStainedOnly = State.m_IsStainedOnly;
	}

	const bool SDFChanged = !m_LastSDFValid ||
				m_LastSDFParams.m_Enable != State.m_IsSDF ||
				m_LastSDFParams.m_Gain != State.m_SDFGain ||
				m_LastSDFParams.m_OutlineOffset != State.m_SDFOutlineOffset ||
				m_LastSDFParams.m_OutlineColor.r != State.m_SDFOutlineColor.r ||
				m_LastSDFParams.m_OutlineColor.g != State.m_SDFOutlineColor.g ||
				m_LastSDFParams.m_OutlineColor.b != State.m_SDFOutlineColor.b ||
				m_LastSDFParams.m_OutlineColor.a != State.m_SDFOutlineColor.a;
	if(SDFChanged)
	{
		glUniform1i(m_RenderShader.m_IsSDFLoc, State.m_IsSDF ? 1 : 0);
		glUniform1f(m_RenderShader.m_SDFGainLoc, State.m_SDFGain);
		glUniform1f(m_RenderShader.m_SDFOutlineOffsetLoc, State.m_SDFOutlineOffset);
		glUniform4f(m_RenderShader.m_SDFOutlineColorLoc,
			State.m_SDFOutlineColor.r, State.m_SDFOutlineColor.g,
			State.m_SDFOutlineColor.b, State.m_SDFOutlineColor.a);

		m_LastSDFParams.m_Enable = State.m_IsSDF;
		m_LastSDFParams.m_Gain = State.m_SDFGain;
		m_LastSDFParams.m_OutlineOffset = State.m_SDFOutlineOffset;
		m_LastSDFParams.m_OutlineColor = vec4(State.m_SDFOutlineColor.r, State.m_SDFOutlineColor.g, State.m_SDFOutlineColor.b, State.m_SDFOutlineColor.a);
		m_LastSDFValid = true;
	}

	if(State.m_Texture >= 0 && State.m_Texture < CCommandBuffer::MAX_TEXTURES)
	{
		bool IsAlphaOnly = m_aTextures[State.m_Texture].m_Format == CCommandBuffer::TEXFORMAT_ALPHA;
		if(m_aTextures[State.m_Texture].m_Valid)
		{
			if(m_LastTextureID != m_aTextures[State.m_Texture].m_Texture)
			{
				glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[State.m_Texture].m_Texture);
				glUniform1i(m_RenderShader.m_IsAlphaOnlyLoc, IsAlphaOnly ? 1 : 0);
				glUniform1i(m_RenderShader.m_UseTextureLoc, 1);
				m_LastSampler = 0;
			}
			else
			{
				if(m_LastAlphaOnly != IsAlphaOnly)
					glUniform1i(m_RenderShader.m_IsAlphaOnlyLoc, IsAlphaOnly ? 1 : 0);
				if(!m_LastUseTexture)
					glUniform1i(m_RenderShader.m_UseTextureLoc, 1);
			}

			m_LastTextureID = m_aTextures[State.m_Texture].m_Texture;
		}
		else
		{
			dbg_msg("render", "invalid texture %d %u", State.m_Texture, m_aTextures[State.m_Texture].m_Texture);
			return false;
		}

		// Set blend mode based on texture type
		if(m_aTextures[State.m_Texture].m_Format == CCommandBuffer::TEXFORMAT_RGBA || m_aTextures[State.m_Texture].m_Format == CCommandBuffer::TEXFORMAT_ALPHA)
			SrcBlendMode = GL_ONE;
		else
			SrcBlendMode = GL_SRC_ALPHA;
		m_LastAlphaOnly = IsAlphaOnly;
		m_LastUseTexture = true;
		HasValidTexture = true;
	}
	else
	{
		if(m_LastAlphaOnly)
			glUniform1i(m_RenderShader.m_IsAlphaOnlyLoc, 0);
		if(m_LastUseTexture)
			glUniform1i(m_RenderShader.m_UseTextureLoc, 0);

		m_LastAlphaOnly = false;
		m_LastUseTexture = false;
	}

	if(m_LastSrcBlendMode != SrcBlendMode && State.m_BlendMode != CCommandBuffer::BLEND_NONE)
	{
		// blend
		switch(State.m_BlendMode)
		{
			case CCommandBuffer::BLEND_NONE:
				// glDisable(GL_BLEND);
				break;
			case CCommandBuffer::BLEND_ALPHA:
				// glEnable(GL_BLEND);
				glBlendFunc(SrcBlendMode, GL_ONE_MINUS_SRC_ALPHA);
				break;
			default:
				dbg_msg("render", "unknown blendmode %d\n", State.m_BlendMode);
		};

		m_LastSrcBlendMode = SrcBlendMode;
	}

	// wrap mode - only set if we have a valid texture
	if(HasValidTexture)
	{
		int WrapSamplerType = WrapModeToSamplerType(State.m_WrapModeU, State.m_WrapModeV);
		GLuint SamplerID = m_aaSampler2D[m_aTextures[State.m_Texture].m_BasicSamplerType][WrapSamplerType];
		if(m_LastSampler != SamplerID)
			glBindSampler(0, SamplerID);
		m_LastSampler = SamplerID;
	}

	// screen mapping - Set projection matrix uniform
	float aOrthoMatrix[16];
	ComputeOrthoMatrix(State, aOrthoMatrix);

	if(m_RenderShader.m_ProjectionLoc != -1)
		glUniformMatrix4fv(m_RenderShader.m_ProjectionLoc, 1, GL_FALSE, aOrthoMatrix);
	return true;
}

void CCommandProcessorFragment_OpenGL::Cmd_Init(const CInitCommand *pCommand)
{
	// Create shader program
	m_RenderShader.m_ShaderProgram = CreateShaderProgram(pCommand->m_pVertexShaderSource, pCommand->m_pFragmentShaderSource);
	m_LastSrcBlendMode = GL_NONE;
	m_LastAlphaOnly = false;
	m_LastStainedOnly = false;
	m_LastUseTexture = false;
	m_LastTextureID = -1;
	m_LastSampler = 0;
	m_LastSDFValid = false;
	m_LastSDFParams = IGraphics::CTextSDFParams();

	// dedicated tile map shader
	mem_zero(&m_TilemapShader, sizeof(m_TilemapShader));
	m_TilemapShader.m_ShaderProgram = CreateShaderProgram(pCommand->m_pVertexShaderSource, pCommand->m_pTilemapFragmentShaderSource);
	m_TilemapShader.m_OurTextureLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "ourTexture");
	m_TilemapShader.m_TileDataLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "tileData");
	m_TilemapShader.m_MapSizeLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "MapSize");
	m_TilemapShader.m_PassModeLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "PassMode");
	m_TilemapShader.m_LayerIndexLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "LayerIndex");
	m_TilemapShader.m_ColorOpaqueLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "ColorOpaque");
	m_TilemapShader.m_ProjectionLoc = glGetUniformLocation(m_TilemapShader.m_ShaderProgram, "projection");
	glUseProgram(m_TilemapShader.m_ShaderProgram);
	glUniform1i(m_TilemapShader.m_OurTextureLoc, 0);
	glUniform1i(m_TilemapShader.m_TileDataLoc, 1);

	glUseProgram(m_RenderShader.m_ShaderProgram);

	glEnable(GL_BLEND);

	// set some default settings
	glActiveTexture(GL_TEXTURE0);

	// generate 2D samplers
	glGenSamplers(NUM_BASIC_SAMPLERS * NUM_WRAP_SAMPLERS, (GLuint *) m_aaSampler2D);
	for(int i = 0; i < NUM_WRAP_SAMPLERS; i++)
	{
		glSamplerParameteri(m_aaSampler2D[SAMPLER2D_NOMIPMAPS][i], GL_TEXTURE_MIN_FILTER, GL_LINEAR);
		glSamplerParameteri(m_aaSampler2D[SAMPLER2D_NOMIPMAPS][i], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
		glSamplerParameteri(m_aaSampler2D[SAMPLER2D_MIPMAPS][i], GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR);
		glSamplerParameteri(m_aaSampler2D[SAMPLER2D_MIPMAPS][i], GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	}

	for(int i = 0; i < NUM_BASIC_SAMPLERS; i++)
	{
		// u
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_REPEAT], GL_TEXTURE_WRAP_S, GL_REPEAT);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_CLAMP], GL_TEXTURE_WRAP_S, GL_REPEAT);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_CLAMP], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_REPEAT], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);

		// v
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_REPEAT], GL_TEXTURE_WRAP_T, GL_REPEAT);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_CLAMP], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_CLAMP], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_REPEAT], GL_TEXTURE_WRAP_T, GL_REPEAT);
		// i
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_REPEAT], GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_REPEAT_CLAMP], GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_CLAMP], GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
		glSamplerParameteri(m_aaSampler2D[i][SAMPLER2D_CLAMP_REPEAT], GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
	}

	// initialize shader uniforms with default values
	m_RenderShader.m_UseTextureLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "useTexture");
	m_RenderShader.m_IsAlphaOnlyLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "IsAlphaOnly");
	m_RenderShader.m_IsStainedOnlyLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "IsStainedOnly");
	m_RenderShader.m_IsSDFLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "IsSDF");
	m_RenderShader.m_SDFGainLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "SDFGain");
	m_RenderShader.m_SDFOutlineOffsetLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "SDFOutlineOffset");
	m_RenderShader.m_SDFOutlineColorLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "SDFOutlineColor");
	m_RenderShader.m_OurTextureLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "ourTexture");
	m_RenderShader.m_ProjectionLoc = glGetUniformLocation(m_RenderShader.m_ShaderProgram, "projection");

	glUniform1i(m_RenderShader.m_UseTextureLoc, 0);
	glUniform1i(m_RenderShader.m_IsAlphaOnlyLoc, 0);
	glUniform1i(m_RenderShader.m_IsStainedOnlyLoc, 0);
	glUniform1i(m_RenderShader.m_OurTextureLoc, 0);
	glUseProgram(m_RenderShader.m_ShaderProgram);

	glGenVertexArrays(1, &m_PrimitiveDrawVertexID);
	glBindVertexArray(m_PrimitiveDrawVertexID);

	glGenBuffers(1, &m_PrimitiveDrawBufferID);
	glBindBuffer(GL_ARRAY_BUFFER, m_PrimitiveDrawBufferID);
	glEnableVertexAttribArray(0);
	glEnableVertexAttribArray(1);
	glEnableVertexAttribArray(2);

	glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, sizeof(CCommandBuffer::CVertex), 0);
	glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, sizeof(CCommandBuffer::CVertex), (void *) (sizeof(float) * 2));
	glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, sizeof(CCommandBuffer::CVertex), (void *) (sizeof(float) * 5));

	glGenBuffers(1, &m_QuadDrawIndexBufferID);
	glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_QuadDrawIndexBufferID);

	unsigned int aIndices[CCommandBuffer::MAX_VERTICES / 4 * 6];
	BuildQuadIndexBuffer(aIndices, CCommandBuffer::MAX_VERTICES / 4 * 6);
	glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(unsigned int) * CCommandBuffer::MAX_VERTICES / 4 * 6, aIndices, GL_STATIC_DRAW);

	m_pTextureMemoryUsage = pCommand->m_pTextureMemoryUsage;
	*m_pTextureMemoryUsage = 0;
	glGetIntegerv(GL_MAX_TEXTURE_SIZE, &m_MaxTexSize);
	glGetIntegerv(GL_MAX_ARRAY_TEXTURE_LAYERS, &m_Max2DArrayLayers);
	if(pCommand->m_pMaxTextureSize)
		*pCommand->m_pMaxTextureSize = m_MaxTexSize;
	dbg_msg("render", "opengl max texture sizes: %d, max array texture layers: %d", m_MaxTexSize, m_Max2DArrayLayers);

	glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
	glDisable(GL_SCISSOR_TEST);
	glDisable(GL_CULL_FACE);
	glDisable(GL_DEPTH_TEST);
	glDepthMask(0);
}

void CCommandProcessorFragment_OpenGL::Cmd_Shutdown([[maybe_unused]] const CGLShutdownCommand *pCommand)
{
	glBindVertexArray(0);
	glDeleteBuffers(1, &m_PrimitiveDrawBufferID);
	glDeleteBuffers(1, &m_QuadDrawIndexBufferID);
	glDeleteVertexArrays(1, &m_PrimitiveDrawVertexID);
	glDeleteShader(m_RenderShader.m_ShaderProgram);
	glDeleteShader(m_TilemapShader.m_ShaderProgram);
	glDeleteSamplers(NUM_BASIC_SAMPLERS * NUM_WRAP_SAMPLERS, (GLuint *) m_aaSampler2D);
}

void CCommandProcessorFragment_OpenGL::Cmd_SetViewport(const CCommandBuffer::CWindowResizedCommand *pCommand)
{
	glViewport(0, 0, pCommand->m_Width, pCommand->m_Height);
}

void CCommandProcessorFragment_OpenGL::Cmd_Texture_Update(const CCommandBuffer::CTextureUpdateCommand *pCommand)
{
	if(pCommand->m_Format == CCommandBuffer::TEXFORMAT_RGBA)
		PremultiplyAlpha((unsigned char *) pCommand->m_pData, pCommand->m_Width * pCommand->m_Height);

	glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[pCommand->m_Slot].m_Texture);
	glTexSubImage3D(GL_TEXTURE_2D_ARRAY, 0, pCommand->m_X, pCommand->m_Y, pCommand->m_Z,
		pCommand->m_Width, pCommand->m_Height, 1,
		TexFormatToOpenGLFormat(pCommand->m_Format),
		GL_UNSIGNED_BYTE, pCommand->m_pData);
	mem_free(pCommand->m_pData);
}

void CCommandProcessorFragment_OpenGL::Cmd_Texture_Destroy(const CCommandBuffer::CTextureDestroyCommand *pCommand)
{
	if(m_aTextures[pCommand->m_Slot].m_Valid)
		glDeleteTextures(1, &m_aTextures[pCommand->m_Slot].m_Texture);
	*m_pTextureMemoryUsage -= m_aTextures[pCommand->m_Slot].m_MemSize;
	m_aTextures[pCommand->m_Slot].m_Valid = false;
	m_aTextures[pCommand->m_Slot].m_MemSize = 0;
}

void CCommandProcessorFragment_OpenGL::Cmd_Texture_GenerateMipmaps(const CCommandBuffer::CTextureGenerateMipmapsCommand *pCommand)
{
	if(pCommand->m_Slot < 0 || pCommand->m_Slot >= CCommandBuffer::MAX_TEXTURES)
		return;
	if(!m_aTextures[pCommand->m_Slot].m_Valid || m_aTextures[pCommand->m_Slot].m_BasicSamplerType != SAMPLER2D_MIPMAPS)
		return;
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[pCommand->m_Slot].m_Texture);
	glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
}

void CCommandProcessorFragment_OpenGL::Cmd_Texture_Create(const CCommandBuffer::CTextureCreateCommand *pCommand)
{
	int Width;
	int Height;
	const int Layers = pCommand->m_Layers;
	void *pTexData = PrepareTextureData(pCommand, Width, Height);
	m_aTextures[pCommand->m_Slot].m_Format = pCommand->m_Format;

	//
	int Oglformat = TexFormatToOpenGLFormat(pCommand->m_Format);
	int StoreOglformat = TexFormatToOpenGLFormat(pCommand->m_StoreFormat);
	m_aTextures[pCommand->m_Slot].m_BasicSamplerType = SAMPLER2D_NOMIPMAPS;
	// 2D texture
	bool Mipmaps = !(pCommand->m_Flags & CCommandBuffer::TEXFLAG_NOMIPMAPS);
	glGenTextures(1, &m_aTextures[pCommand->m_Slot].m_Texture);
	m_aTextures[pCommand->m_Slot].m_Valid = true;
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[pCommand->m_Slot].m_Texture);

	if(!Mipmaps)
	{
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, StoreOglformat, Width, Height, Layers, 0, Oglformat, GL_UNSIGNED_BYTE, pTexData);
	}
	else
	{
		m_aTextures[pCommand->m_Slot].m_BasicSamplerType = SAMPLER2D_MIPMAPS;
		glTexImage3D(GL_TEXTURE_2D_ARRAY, 0, StoreOglformat, Width, Height, Layers, 0, Oglformat, GL_UNSIGNED_BYTE, pTexData);
		glGenerateMipmap(GL_TEXTURE_2D_ARRAY);
	}

	// calculate memory usage
	CalcTextureMemSize(Width, Height, Layers, pCommand->m_PixelSize, Mipmaps, m_aTextures[pCommand->m_Slot].m_MemSize);

	*m_pTextureMemoryUsage += m_aTextures[pCommand->m_Slot].m_MemSize;

	// free data
	mem_free(pTexData);
}

void CCommandProcessorFragment_OpenGL::Cmd_Clear(const CCommandBuffer::CClearCommand *pCommand)
{
	glClearColor(pCommand->m_Color.r, pCommand->m_Color.g, pCommand->m_Color.b, 0.0f);
	glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void CCommandProcessorFragment_OpenGL::Cmd_Render(const CCommandBuffer::CRenderCommand *pCommand)
{
	if(!SetState(pCommand->m_State))
		return;

	glBindBuffer(GL_ARRAY_BUFFER, m_PrimitiveDrawBufferID);
	glBufferData(GL_ARRAY_BUFFER, pCommand->m_PrimCount * 4 * sizeof(CCommandBuffer::CVertex), nullptr, GL_STREAM_DRAW);
	glBufferSubData(GL_ARRAY_BUFFER, 0, pCommand->m_PrimCount * 4 * sizeof(CCommandBuffer::CVertex), pCommand->m_pVertices);

	switch(pCommand->m_PrimType)
	{
		case CCommandBuffer::PRIMTYPE_QUADS:
			glDrawElements(GL_TRIANGLES, pCommand->m_PrimCount * 6, GL_UNSIGNED_INT, 0);
			break;
		case CCommandBuffer::PRIMTYPE_LINES:
			glDrawArrays(GL_LINES, 0, pCommand->m_PrimCount * 2);
			break;
		default:
			dbg_msg("render", "unknown primtype %d", pCommand->m_PrimType);
	};
}

void CCommandProcessorFragment_OpenGL::Cmd_RenderTilemapTexture(const CCommandBuffer::CRenderTilemapTextureCommand *pCommand)
{
	if(pCommand->m_TileData < 0 || pCommand->m_TileData >= CCommandBuffer::MAX_TEXTURES || !m_aTextures[pCommand->m_TileData].m_Valid)
		return;
	if(pCommand->m_State.m_Texture < 0 || pCommand->m_State.m_Texture >= CCommandBuffer::MAX_TEXTURES || !m_aTextures[pCommand->m_State.m_Texture].m_Valid)
		return;

	// scissor
	if(pCommand->m_State.m_ClipEnable)
	{
		glScissor(pCommand->m_State.m_ClipX, pCommand->m_State.m_ClipY, pCommand->m_State.m_ClipW, pCommand->m_State.m_ClipH);
		glEnable(GL_SCISSOR_TEST);
	}
	else
	{
		glDisable(GL_SCISSOR_TEST);
	}

	glUseProgram(m_TilemapShader.m_ShaderProgram);

	// the tilemap output is premultiplied; the opaque pass has alpha 1, so no blend
	if(pCommand->m_State.m_BlendMode == CCommandBuffer::BLEND_NONE)
	{
		glDisable(GL_BLEND);
	}
	else
	{
		glEnable(GL_BLEND);
		glBlendFunc(GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
	}

	float aOrthoMatrix[16];
	ComputeOrthoMatrix(pCommand->m_State, aOrthoMatrix);
	glUniformMatrix4fv(m_TilemapShader.m_ProjectionLoc, 1, GL_FALSE, aOrthoMatrix);
	glUniform2f(m_TilemapShader.m_MapSizeLoc, (float) pCommand->m_Width, (float) pCommand->m_Height);
	glUniform1i(m_TilemapShader.m_PassModeLoc, pCommand->m_PassMode);
	glUniform1i(m_TilemapShader.m_LayerIndexLoc, pCommand->m_Layer);
	glUniform1i(m_TilemapShader.m_ColorOpaqueLoc, pCommand->m_ColorOpaque ? 1 : 0);
	// the layer color comes in through the vertex color attribute, not a uniform

	glActiveTexture(GL_TEXTURE0);
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[pCommand->m_State.m_Texture].m_Texture);
	glBindSampler(0, m_aaSampler2D[m_aTextures[pCommand->m_State.m_Texture].m_BasicSamplerType][SAMPLER2D_CLAMP_CLAMP]);
	glActiveTexture(GL_TEXTURE1);
	glBindTexture(GL_TEXTURE_2D_ARRAY, m_aTextures[pCommand->m_TileData].m_Texture);
	glBindSampler(1, m_aaSampler2D[SAMPLER2D_NOMIPMAPS][SAMPLER2D_CLAMP_CLAMP]);
	glActiveTexture(GL_TEXTURE0);

	glBindVertexArray(m_PrimitiveDrawVertexID);
	glBindBuffer(GL_ARRAY_BUFFER, m_PrimitiveDrawBufferID);
	glBufferData(GL_ARRAY_BUFFER, 4 * sizeof(CCommandBuffer::CVertex), nullptr, GL_STREAM_DRAW);
	glBufferSubData(GL_ARRAY_BUFFER, 0, 4 * sizeof(CCommandBuffer::CVertex), pCommand->m_aVertices);
	glDrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_INT, 0);

	// The tilemap path uses its own program, so the render program's uniforms
	// are still valid. The fragment flag caches must not be reset here, or the
	// next untextured draw would skip its "useTexture = 0" update.
	glUseProgram(m_RenderShader.m_ShaderProgram);
	glBindSampler(1, 0);
	glDisable(GL_SCISSOR_TEST);
	glEnable(GL_BLEND);
	m_LastSrcBlendMode = GL_NONE;
	m_LastTextureID = -1;
	m_LastSampler = 0;
	m_LastSDFValid = false;
	m_LastSDFParams = IGraphics::CTextSDFParams();
	m_LastClipEnable = false;
}

void CCommandProcessorFragment_OpenGL::Cmd_Screenshot(const CCommandBuffer::CScreenshotCommand *pCommand)
{
	// fetch image data
	GLint aViewport[4] = {0, 0, 0, 0};
	glGetIntegerv(GL_VIEWPORT, aViewport);

	int w = pCommand->m_W == -1 ? aViewport[2] : pCommand->m_W;
	int h = pCommand->m_H == -1 ? aViewport[3] : pCommand->m_H;
	int x = pCommand->m_X;
	int y = aViewport[3] - pCommand->m_Y - 1 - (h - 1);

	// we allocate one more row to use when we are flipping the texture
	const int Channels = 4;
	unsigned char *pPixelData = (unsigned char *) mem_alloc(w * (h + 1) * Channels);
	unsigned char *pTempRow = pPixelData + w * h * Channels;

	// fetch the pixels
	GLint Alignment;
	glGetIntegerv(GL_PACK_ALIGNMENT, &Alignment);
	glPixelStorei(GL_PACK_ALIGNMENT, 1);
	glReadPixels(x, y, w, h, GL_RGBA, GL_UNSIGNED_BYTE, pPixelData);
	glPixelStorei(GL_PACK_ALIGNMENT, Alignment);

	// flip the pixel because opengl works from bottom left corner
	for(int ty = 0; ty < h / 2; ty++)
	{
		memmove(pTempRow, pPixelData + ty * w * Channels, w * Channels);
		memmove(pPixelData + ty * w * Channels, pPixelData + (h - ty - 1) * w * Channels, w * Channels);
		memmove(pPixelData + (h - ty - 1) * w * Channels, pTempRow, w * Channels);
	}

	// fill in the information
	pCommand->m_pImage->m_Width = w;
	pCommand->m_pImage->m_Height = h;
	pCommand->m_pImage->m_Format = CImageInfo::FORMAT_RGBA;
	pCommand->m_pImage->m_pData = pPixelData;
}

CCommandProcessorFragment_OpenGL::CCommandProcessorFragment_OpenGL()
{
	mem_zero(m_aTextures, sizeof(m_aTextures));
	mem_zero(&m_RenderShader, sizeof(m_RenderShader));
}

bool CCommandProcessorFragment_OpenGL::RunCommand(const CCommandBuffer::CCommand *pBaseCommand)
{
	switch(pBaseCommand->m_Cmd)
	{
		case CMD_INIT: Cmd_Init(static_cast<const CInitCommand *>(pBaseCommand)); break;
		case CMD_GL_SHUTDOWN: Cmd_Shutdown(static_cast<const CGLShutdownCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_WINDOWRESIZED: Cmd_SetViewport(static_cast<const CCommandBuffer::CWindowResizedCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_TEXTURE_CREATE: Cmd_Texture_Create(static_cast<const CCommandBuffer::CTextureCreateCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_TEXTURE_DESTROY: Cmd_Texture_Destroy(static_cast<const CCommandBuffer::CTextureDestroyCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_TEXTURE_UPDATE: Cmd_Texture_Update(static_cast<const CCommandBuffer::CTextureUpdateCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_TEXTURE_GENERATE_MIPMAPS: Cmd_Texture_GenerateMipmaps(static_cast<const CCommandBuffer::CTextureGenerateMipmapsCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_CLEAR: Cmd_Clear(static_cast<const CCommandBuffer::CClearCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_RENDER: Cmd_Render(static_cast<const CCommandBuffer::CRenderCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_RENDER_TILEMAP_TEXTURE: Cmd_RenderTilemapTexture(static_cast<const CCommandBuffer::CRenderTilemapTextureCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_SCREENSHOT: Cmd_Screenshot(static_cast<const CCommandBuffer::CScreenshotCommand *>(pBaseCommand)); break;
		default: return false;
	}

	return true;
}

// ------------ CCommandProcessorFragment_SDL

void CCommandProcessorFragment_SDL::Cmd_Init(const CInitCommand *pCommand)
{
	m_GLContext = pCommand->m_GLContext;
	m_pWindow = pCommand->m_pWindow;
	SDL_GL_MakeCurrent(m_pWindow, m_GLContext);
}

void CCommandProcessorFragment_SDL::Cmd_Shutdown([[maybe_unused]] const CShutdownCommand *pCommand)
{
	SDL_GL_MakeCurrent(NULL, NULL);
}

void CCommandProcessorFragment_SDL::Cmd_Swap(const CCommandBuffer::CSwapCommand *pCommand)
{
	SDL_GL_SwapWindow(m_pWindow);

	if(pCommand->m_Finish)
		glFinish();
}

void CCommandProcessorFragment_SDL::Cmd_VSync(const CCommandBuffer::CVSyncCommand *pCommand)
{
	*pCommand->m_pRetOk = SDL_GL_SetSwapInterval(pCommand->m_VSync);
}

CCommandProcessorFragment_SDL::CCommandProcessorFragment_SDL()
{
}

bool CCommandProcessorFragment_SDL::RunCommand(const CCommandBuffer::CCommand *pBaseCommand)
{
	switch(pBaseCommand->m_Cmd)
	{
		case CCommandBuffer::CMD_SWAP: Cmd_Swap(static_cast<const CCommandBuffer::CSwapCommand *>(pBaseCommand)); break;
		case CCommandBuffer::CMD_VSYNC: Cmd_VSync(static_cast<const CCommandBuffer::CVSyncCommand *>(pBaseCommand)); break;
		case CMD_INIT: Cmd_Init(static_cast<const CInitCommand *>(pBaseCommand)); break;
		case CMD_SHUTDOWN: Cmd_Shutdown(static_cast<const CShutdownCommand *>(pBaseCommand)); break;
		default: return false;
	}

	return true;
}

// ------------ CCommandProcessor_SDL

void CCommandProcessor_SDL::RunBuffer(CCommandBuffer *pBuffer)
{
	for(CCommandBuffer::CCommand *pCommand = pBuffer->Head(); pCommand; pCommand = pCommand->m_pNext)
	{
		if(RunBackendCommand(pCommand))
			continue;

		if(m_General.RunCommand(pCommand))
			continue;

		dbg_msg("graphics", "unknown command %d", pCommand->m_Cmd);
	}
}

// ------------ CCommandProcessor_SDL_OpenGL

bool CCommandProcessor_SDL_OpenGL::RunBackendCommand(CCommandBuffer::CCommand *pCommand)
{
	if(m_OpenGL.RunCommand(pCommand))
		return true;

	return m_SDL.RunCommand(pCommand);
}

// ------------ CGraphicsBackend_SDL

CGraphicsBackend_SDL::CGraphicsBackend_SDL(IStorage *pStorage)
{
	m_pWindow = 0;
	m_pProcessor = 0;
	m_TextureMemoryUsage = 0;
	m_MaxTextureSize = 2048;
	m_MaxFsaaSamples = 1;
	m_NumScreens = 0;
	m_pStorage = pStorage;
}

int CGraphicsBackend_SDL::InitWindow(const char *pName, int *pScreen, int *pWindowWidth, int *pWindowHeight, int *pScreenWidth, int *pScreenHeight, int Flags, int *pDesktopWidth, int *pDesktopHeight, int ExtraSdlFlags)
{
	if(!SDL_WasInit(SDL_INIT_VIDEO))
	{
		if(!SDL_InitSubSystem(SDL_INIT_VIDEO))
		{
			dbg_msg("gfx", "unable to init SDL video: %s", SDL_GetError());
			return -1;
		}
	}

	// set screen
	SDL_Rect ScreenPos;
	SDL_DisplayID *pDisplayIds = SDL_GetDisplays(&m_NumScreens);
	SDL_DisplayID DisplayID;
	if(m_NumScreens > 0)
	{
		*pScreen = clamp(*pScreen, 0, m_NumScreens - 1);
		DisplayID = pDisplayIds[*pScreen];
		SDL_free(pDisplayIds);
		if(!SDL_GetDisplayBounds(DisplayID, &ScreenPos))
		{
			dbg_msg("gfx", "unable to retrieve screen information: %s", SDL_GetError());
			return -1;
		}
	}
	else
	{
		SDL_free(pDisplayIds);
		dbg_msg("gfx", "unable to retrieve number of screens: %s", SDL_GetError());
		return -1;
	}

	// store desktop resolution for settings reset button
	if(!GetDesktopResolution(DisplayID, pDesktopWidth, pDesktopHeight))
	{
		dbg_msg("gfx", "unable to get desktop resolution: %s", SDL_GetError());
		return -1;
	}

	// use desktop resolution as default resolution
	if(*pWindowWidth == 0 || *pWindowHeight == 0)
	{
		*pWindowWidth = *pDesktopWidth;
		*pWindowHeight = *pDesktopHeight;
	}

	// set flags
	int SdlFlags = SDL_WINDOW_RESIZABLE | ExtraSdlFlags;
	if(Flags & IGraphicsBackend::INITFLAG_HIGHDPI)
		SdlFlags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
	if(Flags & IGraphicsBackend::INITFLAG_RESIZABLE)
		SdlFlags |= SDL_WINDOW_RESIZABLE;
	if(Flags & IGraphicsBackend::INITFLAG_BORDERLESS)
		SdlFlags |= SDL_WINDOW_BORDERLESS;
	if(Flags & IGraphicsBackend::INITFLAG_FULLSCREEN)
		SdlFlags |= SDL_WINDOW_FULLSCREEN;

	if(Flags & IGraphicsBackend::INITFLAG_X11XRANDR)
		SDL_SetHint(SDL_HINT_VIDEO_X11_XRANDR, "1");
	SDL_SetHint(SDL_HINT_IME_IMPLEMENTED_UI, "composition,candidates");
#ifdef CONF_PLATFORM_LINUX
	SDL_SetHint(SDL_HINT_APP_ID, "Teeworlds Archive");
#endif

	// calculate centered position in windowed mode
	int OffsetX = 0;
	int OffsetY = 0;
	if(!(Flags & IGraphicsBackend::INITFLAG_FULLSCREEN) && *pDesktopWidth > *pWindowWidth && *pDesktopHeight > *pWindowHeight)
	{
		OffsetX = (*pDesktopWidth - *pWindowWidth) / 2;
		OffsetY = (*pDesktopHeight - *pWindowHeight) / 2;
	}

	// create window
	m_pWindow = SDL_CreateWindow(pName, *pWindowWidth, *pWindowHeight, SdlFlags);
	if(m_pWindow == NULL)
	{
		dbg_msg("gfx", "unable to create window: %s", SDL_GetError());
		return -1;
	}
	SDL_SetWindowPosition(m_pWindow, ScreenPos.x + OffsetX, ScreenPos.y + OffsetY);
	SDL_GetWindowSize(m_pWindow, pWindowWidth, pWindowHeight);

	SDL_GetWindowSizeInPixels(m_pWindow, pScreenWidth, pScreenHeight); // drawable size may differ in high dpi mode

	// print sdl version
	int Version = SDL_GetVersion();
	dbg_msg("gfx", "SDL version %d.%d.%d", SDL_VERSIONNUM_MAJOR(Version), SDL_VERSIONNUM_MINOR(Version), SDL_VERSIONNUM_MICRO(Version));

	return 0;
}

void CGraphicsBackend_SDL::ShutdownWindow()
{
	SDL_DestroyWindow(m_pWindow);
	m_pWindow = 0;
	SDL_QuitSubSystem(SDL_INIT_VIDEO);
}

void CGraphicsBackend_SDL::StopAndDeleteProcessor()
{
	StopProcessor();
	delete m_pProcessor;
	m_pProcessor = 0;
}

int CGraphicsBackend_SDL::MemoryUsage() const
{
	return m_TextureMemoryUsage;
}

void CGraphicsBackend_SDL::Minimize()
{
	SDL_MinimizeWindow(m_pWindow);
}

void CGraphicsBackend_SDL::Maximize()
{
	SDL_MaximizeWindow(m_pWindow);
}

bool CGraphicsBackend_SDL::Fullscreen(bool State)
{
	return SDL_SetWindowFullscreen(m_pWindow, State);
}

void CGraphicsBackend_SDL::SetWindowBordered(bool State)
{
	SDL_SetWindowBordered(m_pWindow, State);
}

bool CGraphicsBackend_SDL::SetWindowScreen(int Index)
{
	if(Index >= 0 && Index < m_NumScreens)
	{
		SDL_Rect ScreenPos;
		if(SDL_GetDisplayBounds(Index, &ScreenPos) == 0)
		{
			SDL_SetWindowPosition(m_pWindow, ScreenPos.x, ScreenPos.y);
			return true;
		}
	}

	return false;
}

int CGraphicsBackend_SDL::GetWindowScreen()
{
	return SDL_GetDisplayForWindow(m_pWindow);
}

int CGraphicsBackend_SDL::GetVideoModes(CVideoMode *pModes, int MaxModes, [[maybe_unused]] int Screen)
{
	SDL_DisplayMode **ppModes;
	int NumModes;
	ppModes = SDL_GetFullscreenDisplayModes(GetWindowScreen(), &NumModes);
	if(NumModes < 0 || !ppModes)
	{
		dbg_msg("gfx", "unable to get the number of display modes: %s", SDL_GetError());
		return 0;
	}

	int ModesCount = 0;
	for(int i = 0; i < NumModes && ModesCount < MaxModes; i++)
	{
		if(!ppModes[i])
		{
			dbg_msg("gfx", "unable to get display mode: %s", SDL_GetError());
			continue;
		}

		bool AlreadyFound = false;
		for(int j = 0; j < ModesCount; j++)
		{
			if(pModes[j].m_Width == ppModes[i]->w && pModes[j].m_Height == ppModes[i]->h)
			{
				AlreadyFound = true;
				break;
			}
		}
		if(AlreadyFound)
			continue;

		pModes[ModesCount].m_Width = ppModes[i]->w;
		pModes[ModesCount].m_Height = ppModes[i]->h;
		ModesCount++;
	}
	SDL_free(ppModes);
	return ModesCount;
}

bool CGraphicsBackend_SDL::GetDesktopResolution(int Index, int *pDesktopWidth, int *pDesktopHeight)
{
	const SDL_DisplayMode *pDisplayMode = SDL_GetDesktopDisplayMode(Index);
	if(!pDisplayMode)
		return false;

	*pDesktopWidth = pDisplayMode->w;
	*pDesktopHeight = pDisplayMode->h;
	return true;
}

bool CGraphicsBackend_SDL::WindowActive()
{
	return SDL_GetWindowFlags(m_pWindow) & SDL_WINDOW_INPUT_FOCUS;
}

bool CGraphicsBackend_SDL::WindowOpen()
{
	return !(SDL_GetWindowFlags(m_pWindow) & SDL_WINDOW_HIDDEN);
}

bool CGraphicsBackend_SDL::ResizeWindow(int Width, int Height)
{
	return SDL_SetWindowSize(m_pWindow, Width, Height);
}

void *CGraphicsBackend_SDL::GetWindowHandle()
{
	return m_pWindow;
}

// ------------ CGraphicsBackend_SDL_OpenGL

CGraphicsBackend_SDL_OpenGL::CGraphicsBackend_SDL_OpenGL(IStorage *pStorage) :
	CGraphicsBackend_SDL(pStorage)
{
	m_GLContext = 0;
	m_pVertexShaderSource = 0;
	m_pFragmentShaderSource = 0;
	m_pTilemapFragmentShaderSource = 0;
}

int CGraphicsBackend_SDL_OpenGL::Init(const char *pName, int *pScreen, int *pWindowWidth, int *pWindowHeight, int *pScreenWidth, int *pScreenHeight, int FsaaSamples, int Flags, int *pDesktopWidth, int *pDesktopHeight)
{
	// set gl attributes for OpenGL ES 3.0
	SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
	SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);

	if(FsaaSamples)
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 1);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, FsaaSamples);
	}
	else
	{
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLEBUFFERS, 0);
		SDL_GL_SetAttribute(SDL_GL_MULTISAMPLESAMPLES, 0);
	}

	if(InitWindow(pName, pScreen, pWindowWidth, pWindowHeight, pScreenWidth, pScreenHeight, Flags, pDesktopWidth, pDesktopHeight, SDL_WINDOW_OPENGL) != 0)
		return -1;

	// create gl context
	m_GLContext = SDL_GL_CreateContext(m_pWindow);
	if(m_GLContext == NULL)
	{
		dbg_msg("gfx", "unable to create OpenGL ES context: %s", SDL_GetError());
		return -1;
	}

	if(!gladLoadGLES2((GLADloadfunc) SDL_GL_GetProcAddress))
	{
		dbg_msg("gfx", "failed to initialize GLAD");
		return -1;
	}
	dbg_msg("gfx", "using %s (%s)", glGetString(GL_VERSION), glGetString(GL_VENDOR));

	// the driver decides how many samples the default framebuffer can actually use
	GLint MaxSamples = 0;
	glGetIntegerv(GL_MAX_SAMPLES, &MaxSamples);
	m_MaxFsaaSamples = MaxSamples > 0 ? (int) MaxSamples : 1;
	dbg_msg("gfx", "OpenGL ES max FSAA samples: %d", m_MaxFsaaSamples);

	SDL_GL_SetSwapInterval(Flags & IGraphicsBackend::INITFLAG_VSYNC ? 1 : 0);

	SDL_GL_MakeCurrent(NULL, NULL);

	// start the command processor
	m_pProcessor = new CCommandProcessor_SDL_OpenGL;
	StartProcessor(m_pProcessor);

	// load the shader sources from the data directory
	unsigned VertexShaderSize = 0;
	unsigned FragmentShaderSize = 0;
	unsigned TilemapFragmentShaderSize = 0;
	if(!m_pStorage->ReadFile("shaders/gles/quad.vert", IStorage::TYPE_ALL, (void **) &m_pVertexShaderSource, &VertexShaderSize) ||
		!m_pStorage->ReadFile("shaders/gles/quad.frag", IStorage::TYPE_ALL, (void **) &m_pFragmentShaderSource, &FragmentShaderSize) ||
		!m_pStorage->ReadFile("shaders/gles/tilemap.frag", IStorage::TYPE_ALL, (void **) &m_pTilemapFragmentShaderSource, &TilemapFragmentShaderSize))
	{
		dbg_msg("gfx", "unable to load OpenGL ES shaders");
		return -1;
	}

	// issue init commands for OpenGL and SDL
	CCommandBuffer CmdBuffer(1024, 512);
	CCommandProcessorFragment_SDL::CInitCommand CmdSDL;
	CmdSDL.m_pWindow = m_pWindow;
	CmdSDL.m_GLContext = m_GLContext;
	CmdBuffer.AddCommand(CmdSDL);
	CCommandProcessorFragment_OpenGL::CInitCommand CmdOpenGL;
	CmdOpenGL.m_pTextureMemoryUsage = &m_TextureMemoryUsage;
	CmdOpenGL.m_pMaxTextureSize = &m_MaxTextureSize;
	CmdOpenGL.m_pVertexShaderSource = m_pVertexShaderSource;
	CmdOpenGL.m_pFragmentShaderSource = m_pFragmentShaderSource;
	CmdOpenGL.m_pTilemapFragmentShaderSource = m_pTilemapFragmentShaderSource;
	CmdBuffer.AddCommand(CmdOpenGL);
	RunBuffer(&CmdBuffer);
	WaitForIdle();

	return 0;
}

int CGraphicsBackend_SDL_OpenGL::Shutdown()
{
	// issue a shutdown command
	{
		CCommandBuffer CmdBuffer(1024, 512);
		CCommandProcessorFragment_SDL::CShutdownCommand Cmd;
		CmdBuffer.AddCommand(Cmd);
		RunBuffer(&CmdBuffer);
		WaitForIdle();
	}
	{
		CCommandBuffer CmdBuffer(1024, 512);
		CCommandProcessorFragment_OpenGL::CGLShutdownCommand Cmd;
		CmdBuffer.AddCommand(Cmd);
		RunBuffer(&CmdBuffer);
		WaitForIdle();
	}
	// stop and delete the processor
	StopAndDeleteProcessor();

	mem_free(m_pVertexShaderSource);
	m_pVertexShaderSource = 0;
	mem_free(m_pFragmentShaderSource);
	m_pFragmentShaderSource = 0;
	mem_free(m_pTilemapFragmentShaderSource);
	m_pTilemapFragmentShaderSource = 0;

	SDL_GL_DestroyContext(m_GLContext);
	m_GLContext = 0;
	ShutdownWindow();
	return 0;
}
