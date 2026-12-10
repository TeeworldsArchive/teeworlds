/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#ifndef ENGINE_CLIENT_GRAPHICS_THREADED_H
#define ENGINE_CLIENT_GRAPHICS_THREADED_H

#include <base/system/time.h>
#include <stdint.h>

#include <engine/graphics.h>

class CCommandBuffer
{
	class CBuffer
	{
		unsigned char *m_pData;
		unsigned m_Size;
		unsigned m_Used;

	public:
		CBuffer(unsigned BufferSize)
		{
			m_Size = BufferSize;
			m_pData = new unsigned char[m_Size];
			m_Used = 0;
		}

		~CBuffer()
		{
			delete[] m_pData;
			m_pData = 0x0;
			m_Used = 0;
			m_Size = 0;
		}

		void Reset()
		{
			m_Used = 0;
		}

		void *Alloc(unsigned Requested, unsigned Alignment = 8) // TODO: use alignof(std::max_align_t)
		{
			size_t Offset = Alignment - (reinterpret_cast<uintptr_t>(m_pData + m_Used) % Alignment);
			if(Requested + Offset + m_Used > m_Size)
				return 0;

			void *pPtr = &m_pData[m_Used + Offset];
			m_Used += Requested + Offset;
			return pPtr;
		}

		unsigned char *DataPtr() { return m_pData; }
		unsigned DataSize() const { return m_Size; }
		unsigned DataUsed() const { return m_Used; }
	};

public:
	CBuffer m_CmdBuffer;
	CBuffer m_DataBuffer;

	enum
	{
		MAX_VERTICES = 32 * 1024,
		MAX_TEXTURES = 1024 * 4,
	};

	enum
	{
		// commadn groups
		CMDGROUP_CORE = 0, // commands that everyone has to implement
		CMDGROUP_PLATFORM_OPENGL = 10000, // commands specific to a platform
		CMDGROUP_PLATFORM_SDL = 20000,
		CMDGROUP_PLATFORM_SDLGPU = 30000,

		//
		CMD_NOP = CMDGROUP_CORE,

		//
		CMD_RUNBUFFER,

		// syncronization
		CMD_SIGNAL,

		// texture commands
		CMD_TEXTURE_CREATE,
		CMD_TEXTURE_DESTROY,
		CMD_TEXTURE_UPDATE,
		CMD_TEXTURE_GENERATE_MIPMAPS,

		// rendering
		CMD_CLEAR,
		CMD_RENDER,

		// tile map rendering
		CMD_RENDER_TILEMAP_TEXTURE,

		// swap
		CMD_SWAP,

		// misc
		CMD_VSYNC,
		CMD_SCREENSHOT,

		CMD_WINDOWRESIZED,
	};

	enum
	{
		TEXFORMAT_INVALID = 0,
		TEXFORMAT_RGB,
		TEXFORMAT_RGBA,
		TEXFORMAT_ALPHA,
		// two channel tile data (index/flags), maps to R8G8_UNORM / GL_RG
		TEXFORMAT_RG,

		TEXFLAG_NOMIPMAPS = 1,
		TEXFLAG_QUALITY = 2,
		// texels are data, upload verbatim: never resampled or premultiplied
		TEXFLAG_NORESAMPLE = 4,
	};

	enum
	{
		//
		PRIMTYPE_INVALID = 0,
		PRIMTYPE_LINES,
		PRIMTYPE_QUADS,
	};

	enum
	{
		BLEND_NONE = 0,
		BLEND_ALPHA
	};

	struct CPoint
	{
		float x, y;
	};
	struct CTexCoord
	{
		float u, v, i;
	};
	struct CColor
	{
		float r, g, b, a;
	};

	struct CVertex
	{
		CPoint m_Pos;
		CTexCoord m_Tex;
		CColor m_Color;
	};

	struct CCommand
	{
	public:
		CCommand(unsigned Cmd) :
			m_Cmd(Cmd), m_pNext(0) {}
		unsigned m_Cmd;
		CCommand *m_pNext;
	};
	CCommand *m_pCmdBufferHead;
	CCommand *m_pCmdBufferTail;

	struct CState
	{
		int m_BlendMode;
		int m_WrapModeU;
		int m_WrapModeV;
		int m_Texture;
		CPoint m_ScreenTL;
		CPoint m_ScreenBR;

		// clip
		bool m_ClipEnable;
		int m_ClipX;
		int m_ClipY;
		int m_ClipW;
		int m_ClipH;

		bool m_IsStainedOnly;

		// signed distance field text state
		bool m_IsSDF;
		float m_SDFGain;
		float m_SDFOutlineOffset;
		CColor m_SDFOutlineColor;
	};

	struct CClearCommand : public CCommand
	{
		CClearCommand() : CCommand(CMD_CLEAR) {}
		CColor m_Color;
	};

	struct CSignalCommand : public CCommand
	{
		CSignalCommand() : CCommand(CMD_SIGNAL) {}
		semaphore *m_pSemaphore;
	};

	struct CRunBufferCommand : public CCommand
	{
		CRunBufferCommand() : CCommand(CMD_RUNBUFFER) {}
		CCommandBuffer *m_pOtherBuffer;
	};

	struct CRenderCommand : public CCommand
	{
		CRenderCommand() : CCommand(CMD_RENDER) {}
		CState m_State;
		unsigned m_PrimType;
		unsigned m_PrimCount;
		CVertex *m_pVertices; // you should use the command buffer data to allocate vertices for this command
	};

	struct CRenderTilemapTextureCommand : public CCommand
	{
		CRenderTilemapTextureCommand() : CCommand(CMD_RENDER_TILEMAP_TEXTURE) {}
		CState m_State;
		int m_TileData; // texture slot of the tile data 2D array
		int m_Layer; // array layer of this tile map
		int m_Width;
		int m_Height;
		int m_PassMode;
		// mirrors the CPU path: unblended opaque pass only when the layer color is opaque
		bool m_ColorOpaque;
		CColor m_Color; // premultiplied layer color
		CVertex m_aVertices[4];
	};

	struct CScreenshotCommand : public CCommand
	{
		CScreenshotCommand() : CCommand(CMD_SCREENSHOT) {}
		int m_X, m_Y, m_W, m_H; // specify rectangle size, -1 if fullscreen (width/height)
		CImageInfo *m_pImage; // processor will fill this out, the one who adds this command must free the data as well
	};

	struct CSwapCommand : public CCommand
	{
		CSwapCommand() : CCommand(CMD_SWAP) {}

		int m_Finish;
	};

	struct CVSyncCommand : public CCommand
	{
		CVSyncCommand() : CCommand(CMD_VSYNC) {}

		int m_VSync;
		bool *m_pRetOk;
	};

	struct CTextureCreateCommand : public CCommand
	{
		CTextureCreateCommand() : CCommand(CMD_TEXTURE_CREATE) {}

		// texture information
		int m_Slot;

		int m_Width;
		int m_Height;
		int m_Layers;
		int m_PixelSize;
		int m_Format;
		int m_StoreFormat;
		int m_Flags;
		void *m_pData; // will be freed by the command processor
	};

	struct CTextureUpdateCommand : public CCommand
	{
		CTextureUpdateCommand() : CCommand(CMD_TEXTURE_UPDATE) {}

		// texture information
		int m_Slot;

		int m_X;
		int m_Y;
		int m_Z;
		int m_Width;
		int m_Height;
		int m_Format;
		void *m_pData; // will be freed by the command processor
	};

	struct CTextureDestroyCommand : public CCommand
	{
		CTextureDestroyCommand() : CCommand(CMD_TEXTURE_DESTROY) {}

		// texture information
		int m_Slot;
	};

	struct CTextureGenerateMipmapsCommand : public CCommand
	{
		CTextureGenerateMipmapsCommand() : CCommand(CMD_TEXTURE_GENERATE_MIPMAPS) {}

		int m_Slot;
	};

	struct CWindowResizedCommand : public CCommand
	{
		CWindowResizedCommand() : CCommand(CMD_WINDOWRESIZED) {}
		int m_Width;
		int m_Height;
	};

	//
	CCommandBuffer(unsigned CmdBufferSize, unsigned DataBufferSize) :
		m_CmdBuffer(CmdBufferSize), m_DataBuffer(DataBufferSize), m_pCmdBufferHead(0), m_pCmdBufferTail(0)
	{
	}

	void *AllocData(unsigned WantedSize)
	{
		return m_DataBuffer.Alloc(WantedSize);
	}

	template<class T>
	bool AddCommand(const T &Command)
	{
		// make sure that we don't do something stupid like ->AddCommand(&Cmd);
		(void) static_cast<const CCommand *>(&Command);

		// allocate and copy the command into the buffer
		T *pCmd = (T *) m_CmdBuffer.Alloc(sizeof(*pCmd), 8); // TODO: use alignof(T)
		if(!pCmd)
			return false;
		*pCmd = Command;
		pCmd->m_pNext = 0;

		if(m_pCmdBufferTail)
			m_pCmdBufferTail->m_pNext = pCmd;
		if(!m_pCmdBufferHead)
			m_pCmdBufferHead = pCmd;
		m_pCmdBufferTail = pCmd;

		return true;
	}

	CCommand *Head()
	{
		return m_pCmdBufferHead;
	}

	void Reset()
	{
		m_pCmdBufferHead = m_pCmdBufferTail = 0;
		m_CmdBuffer.Reset();
		m_DataBuffer.Reset();
	}
};

// interface for the graphics backend
// all these functions are called on the main thread
class IGraphicsBackend
{
public:
	enum
	{
		INITFLAG_FULLSCREEN = 1,
		INITFLAG_VSYNC = 2,
		INITFLAG_RESIZABLE = 4,
		INITFLAG_BORDERLESS = 8,
		INITFLAG_X11XRANDR = 16,
		INITFLAG_HIGHDPI = 32,
	};

	virtual ~IGraphicsBackend() {}

	virtual int Init(const char *pName, int *Screen, int *pWindowWidth, int *pWindowHeight, int *pScreenWidth, int *pScreenHeight, int FsaaSamples, int Flags, int *pDesktopWidth, int *pDesktopHeight) = 0;
	virtual int Shutdown() = 0;

	virtual int MemoryUsage() const = 0;

	// largest texture the device supports, reported by the backend after init
	virtual int MaxTextureSize() const = 0;

	// maximum supported MSAA sample count, 1 means no MSAA
	virtual int MaxFsaaSamples() const = 0;

	// switches MSAA at runtime, returns false if the backend needs a restart
	virtual bool SetFsaaSamples(int) { return false; }

	// time the render thread spent processing command buffers, in time_get() units
	virtual int64 TakeRenderThreadTime() { return 0; }

	virtual int GetNumScreens() const = 0;

	virtual void Minimize() = 0;
	virtual void Maximize() = 0;
	virtual bool Fullscreen(bool State) = 0;
	virtual void SetWindowBordered(bool State) = 0;
	virtual bool SetWindowScreen(int Index) = 0;
	virtual int GetVideoModes(CVideoMode *pModes, int MaxModes, int Screen) = 0;
	virtual bool GetDesktopResolution(int Index, int *pDesktopWidth, int *pDesktopHeight) = 0;
	virtual int GetWindowScreen() = 0;
	virtual bool WindowActive() = 0;
	virtual bool WindowOpen() = 0;

	virtual void RunBuffer(CCommandBuffer *pBuffer) = 0;
	virtual bool IsIdle() const = 0;
	virtual void WaitForIdle() = 0;

	virtual bool ResizeWindow(int Width, int Height) = 0;
	virtual void *GetWindowHandle() = 0;
};

class CGraphics_Threaded : public IEngineGraphics
{
	enum
	{
		NUM_CMDBUFFERS = 2,

		MAX_TEXTURES = 1024 * 4,

		DRAWING_QUADS = 1,
		DRAWING_LINES = 2
	};

	CCommandBuffer::CState m_State;
	IGraphicsBackend *m_pBackend;

	CCommandBuffer *m_apCommandBuffers[NUM_CMDBUFFERS];
	CCommandBuffer *m_pCommandBuffer;
	unsigned m_CurrentCommandBuffer;

	//
	class IStorage *m_pStorage;
	class CConfig *m_pConfig;
	class IConsole *m_pConsole;

	CCommandBuffer::CVertex m_aVertices[CCommandBuffer::MAX_VERTICES];
	int m_NumVertices;
	// state/primitive type the buffered vertices were recorded with; the batch
	// is flushed with this snapshot instead of the live state
	CCommandBuffer::CState m_PendingState;
	int m_PendingPrimType;

	// render commands emitted since the last TakeRenderCommandCount()
	int m_RenderCommandCount;
	// frames presented since the last TakeRenderedFrameCount()
	int m_RenderedFrameCount;

	CCommandBuffer::CColor m_aColor[4];
	CCommandBuffer::CTexCoord m_aTexture[4];

	bool m_RenderEnable;

	float m_GlobalAlpha;
	float m_Rotation;
	int m_Drawing;
	// set by SetTextSDF(), consumed by the next QuadsBegin()/LinesBegin()
	bool m_SDFArmed;
	bool m_DoScreenshot;
	char m_aScreenshotName[128];
	FScreenshotCallback m_pfnScreenshot;
	void *m_pScreenshotUser;

	CTextureHandle m_InvalidTexture;

	int m_aTextureIndices[MAX_TEXTURES];
	int m_aTextureFormats[MAX_TEXTURES];
	int m_FirstFreeTexture;
	int m_TextureMemoryUsage;

	void FlushVertices();
	void AddVertices(int Count);
	// flushes if Count more vertices would not fit; call before writing to m_aVertices
	void ReserveVertices(int Count);
	void Rotate4(const CCommandBuffer::CPoint &rCenter, CCommandBuffer::CVertex *pPoints);

	void KickCommandBuffer();
	// flushes because the draw state is about to change
	void FlushPendingVerticesOnStateChange();
	// flushes before a command that is not part of the vertex batch
	void FlushPendingVertices();
	// clears the SDF fields of m_State so the glyph path cannot leak into other draws
	void ClearTextSDF();

	int IssueInit();
	int InitWindow();

public:
	CGraphics_Threaded();

	virtual void ClipEnable(int x, int y, int w, int h) override;
	virtual void ClipDisable() override;

	virtual void BlendNone() override;
	virtual void BlendNormal() override;

	virtual void WrapNormal() override;
	virtual void WrapClamp() override;
	virtual void WrapMode(int WrapU, int WrapV) override;

	virtual int MemoryUsage() const override;
	virtual int MaxTextureSize() const override;
	virtual int MaxFsaaSamples() const override;
	virtual bool SetFsaaSamples(int Samples) override;
	virtual int TakeRenderCommandCount() override;
	virtual int TakeRenderedFrameCount() override;
	virtual int64 TakeRenderThreadTime() override;

	virtual void StainedOnly(bool Flag) override;

	virtual void SetTextSDF(const CTextSDFParams &Params) override;

	virtual float ScreenUIScale() const override;

	virtual void MapScreen(float TopLeftX, float TopLeftY, float BottomRightX, float BottomRightY) override;
	virtual void GetScreen(float *pTopLeftX, float *pTopLeftY, float *pBottomRightX, float *pBottomRightY) override;

	virtual void LinesBegin() override;
	virtual void LinesEnd() override;
	virtual void LinesDraw(const CLineItem *pArray, int Num) override;

	virtual int UnloadTexture(IGraphics::CTextureHandle *pIndex) override;
	virtual IGraphics::CTextureHandle LoadTextureRaw(int Width, int Height, int Layers, int Format, const void *pData, int StoreFormat, int Flags) override;
	virtual int LoadTextureRawSub(IGraphics::CTextureHandle TextureID, int x, int y, int z, int Width, int Height, int Format, const void *pData) override;
	virtual void GenerateMipmaps(IGraphics::CTextureHandle Texture) override;

	virtual bool TilemapShaderEnabled() const override;
	virtual void RenderTilemapTexture(CTextureHandle TileData, int Layer, int Width, int Height, int PassMode, bool ColorOpaque, const vec4 &Color) override;

	// simple uncompressed RGBA loaders
	virtual IGraphics::CTextureHandle LoadTexture(const char *pFilename, int StorageType, int StoreFormat, int Flags) override;
	virtual int LoadPNGRaw(CImageInfo *pImg, const unsigned char *pData, int Size, const char *pContext) override;
	virtual int LoadPNG(CImageInfo *pImg, const char *pFilename, int StorageType) override;

	void ScreenshotDirect(const char *pFilename);

	virtual void TextureSet(CTextureHandle TextureID) override;

	virtual void Clear(float r, float g, float b) override;

	virtual void QuadsBegin() override;
	virtual void QuadsEnd() override;
	virtual void QuadsSetRotation(float Angle) override;

	virtual void SetColorVertex(const CColorVertex *pArray, int Num) override;
	virtual void SetColor(float r, float g, float b, float a) override;
	virtual void SetColor4(const vec4 &TopLeft, const vec4 &TopRight, const vec4 &BottomLeft, const vec4 &BottomRight) override;
	virtual void SetGlobalAlpha(float Alpha) override;
	virtual float GetGlobalAlpha() const override;

	virtual void QuadsSetSubset(float TlU, float TlV, float BrU, float BrV, int TextureIndex = -1) override;
	virtual void QuadsSetSubsetFree(
		float x0, float y0, float x1, float y1,
		float x2, float y2, float x3, float y3, int TextureIndex = -1) override;

	virtual void QuadsDraw(CQuadItem *pArray, int Num) override;
	virtual void SingleQuadDrawTL(const CQuadItem *pQuad) override;
	virtual void QuadsDrawTL(const CQuadItem *pArray, int Num) override;
	virtual void QuadsDrawTLWithUV(const CQuadItem *pArray, const vec4 *pUV, int Num, int TextureIndex = -1) override;
	virtual void QuadsDrawFreeform(const CFreeformItem *pArray, int Num) override;
	virtual void QuadsText(float x, float y, float Size, const char *pText) override;

	virtual int GetNumScreens() const override;
	virtual void Minimize() override;
	virtual void Maximize() override;
	virtual bool Fullscreen(bool State) override;
	virtual void SetWindowBordered(bool State) override;
	virtual bool SetWindowScreen(int Index) override;
	virtual int GetWindowScreen() override;

	virtual bool WindowActive() override;
	virtual bool WindowOpen() override;

	virtual int Init() override;
	virtual void Shutdown() override;

	virtual void ReadBackbuffer(unsigned char **ppPixels, int x, int y, int w, int h) override;
	virtual void TakeScreenshot(const char *pFilename, FScreenshotCallback pfnCallback, void *pUser) override;
	virtual void Swap() override;
	virtual bool SetVSync(bool State) override;

	virtual int GetVideoModes(CVideoMode *pModes, int MaxModes, int Screen) override;

	// syncronization
	virtual void InsertSignal(semaphore *pSemaphore) override;
	virtual bool IsIdle() const override;
	virtual void WaitForIdle() override;

	virtual bool ResizeWindow(int Width, int Height) override;
	virtual void OnWindowResized(int Width, int Height) override;
	virtual void OnWindowPixelResized(int ScreenWidth, int ScreenHeight) override;
	virtual void *GetWindowHandle() override;
};

extern IGraphicsBackend *CreateGraphicsBackend(class IStorage *pStorage, int Backend);

#endif // ENGINE_CLIENT_GRAPHICS_THREADED_H
