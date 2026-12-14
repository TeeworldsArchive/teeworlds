/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */

#include <base/math.h>
#include <base/tl/algorithm.h>

#include <engine/demo.h>
#include <engine/graphics.h>
#include <engine/keys.h>
#include <engine/shared/config.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include <game/client/gameclient.h>

#include <game/client/ui.h>

#include <generated/client_data.h>

#include "menus.h"

CMenus::CColumn CMenus::ms_aDemoCols[] = {
	// Localize("Name"); Localize("Length"); Localize("Map"); Localize("Size"); Localize("Date"); - these strings are localized within CLocConstString
	{COL_DEMO_NAME, CMenus::SORT_DEMONAME, "Name", 0, 100.0f, 0, {}, {}, TEXTALIGN_CENTER},
	{COL_DEMO_LENGTH, CMenus::SORT_LENGTH, "Length", 1, 80.0f, 0, {}, {}, TEXTALIGN_CENTER},
	{COL_DEMO_MAP, CMenus::SORT_MAP, "Map", 1, 110.0f, 0, {}, {}, TEXTALIGN_CENTER},
	{COL_DEMO_SIZE, CMenus::SORT_SIZE, "Size", 1, 70.0f, 0, {}, {}, TEXTALIGN_CENTER},
	{COL_DEMO_DATE, CMenus::SORT_DATE, "Date", 1, 170.0f, 0, {}, {}, TEXTALIGN_CENTER},
};

static void FormatFileSize(char *pBuf, int Size, int64 Bytes)
{
	if(Bytes >= 1024 * 1024)
		str_format(pBuf, Size, "%.1f MiB", Bytes / 1024.0f / 1024.0f);
	else if(Bytes >= 1024)
		str_format(pBuf, Size, "%.1f KiB", Bytes / 1024.0f);
	else
		str_format(pBuf, Size, "%lld B", (long long)Bytes);
}

void CMenus::RenderDemoPlayer(CUIRect MainView)
{
	const IDemoPlayer::CInfo *pInfo = DemoPlayer()->BaseInfo();

	const float SeekBarHeight = 15.0f;
	const float ButtonbarHeight = 20.0f;
	const float NameBarHeight = 20.0f;
	const float Margins = 5.0f;

	float TotalHeight = SeekBarHeight + Margins * 2;
	if(m_MenuActive)
		TotalHeight += ButtonbarHeight + NameBarHeight + Margins;

	MainView.HSplitBottom(TotalHeight, 0, &MainView);
	MainView.VSplitLeft(50.0f, 0, &MainView);
	MainView.VSplitRight(450.0f, &MainView, 0);

	if(m_SeekBarActive || m_MenuActive) // only draw the background if SeekBar or Menu is active
		MainView.Draw(vec4(0.0f, 0.0f, 0.0f, Config()->m_ClMenuAlpha / 100.0f), 10.0f, CUIRect::CORNER_T);

	MainView.Margin(5.0f, &MainView);

	const bool CtrlDown = UI()->KeyIsPressed(KEY_LCTRL) || UI()->KeyIsPressed(KEY_RCTRL);
	static bool s_LastCtrlDown = CtrlDown;

	int CurrentTick = pInfo->m_CurrentTick - pInfo->m_FirstTick;
	int TotalTicks = pInfo->m_LastTick - pInfo->m_FirstTick;
	int64 Now = time_get();

	// we can toggle the seekbar using CTRL
	if(!m_MenuActive && !s_LastCtrlDown && CtrlDown)
	{
		if(m_SeekBarActive)
			m_SeekBarActive = false;
		else
		{
			m_SeekBarActive = true;
			m_SeekBarActivatedTime = Now; // stores at which point of time the seekbar was activated, so we can automatically hide it after few seconds
		}
	}
	s_LastCtrlDown = CtrlDown;

	if(m_SeekBarActivatedTime < Now - 5 * time_freq())
		m_SeekBarActive = false;

	CUIRect SeekBar, ButtonBar, NameBar;
	bool SeekBarActivate = false;
	if(m_MenuActive)
	{
		MainView.HSplitTop(SeekBarHeight, &SeekBar, &ButtonBar);
		ButtonBar.HSplitTop(Margins, 0, &ButtonBar);
		ButtonBar.HSplitBottom(NameBarHeight, &ButtonBar, &NameBar);
		NameBar.HSplitTop(4.0f, 0, &NameBar);
		SeekBarActivate = true;
	}
	else
		SeekBar = MainView;

	// do seekbar
	float PositionToSeek = -1.0f;
	if(m_SeekBarActive || m_MenuActive)
	{
		static bool s_PausedBeforeSeeking = false;
		static float s_PrevAmount = -1.0f;
		const float Rounding = 5.0f;

		// draw seek bar
		SeekBar.Draw(vec4(0.0f, 0.0f, 0.0f, 0.5f), Rounding);

		// draw filled bar
		float Amount = CurrentTick / (float) TotalTicks;
		CUIRect FilledBar = SeekBar;
		FilledBar.w = (FilledBar.w - 2 * Rounding) * Amount + 2 * Rounding;
		FilledBar.Draw(vec4(1.0f, 1.0f, 1.0f, 0.5f), Rounding);

		// draw markers
		for(int i = 0; i < pInfo->m_NumTimelineMarkers; i++)
		{
			float Ratio = (pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick) / (float) TotalTicks;
			Graphics()->TextureClear();
			Graphics()->QuadsBegin();
			Graphics()->SetColor(1.0f, 1.0f, 1.0f, 1.0f);
			IGraphics::CQuadItem QuadItem(SeekBar.x + (SeekBar.w - 2 * Rounding) * Ratio, SeekBar.y, UI()->PixelSize(), SeekBar.h);
			Graphics()->SingleQuadDrawTL(&QuadItem);
			Graphics()->QuadsEnd();
		}

		// draw time
		char aBuffer[64];
		str_format(aBuffer, sizeof(aBuffer), "%d:%02d / %d:%02d",
			CurrentTick / SERVER_TICK_SPEED / 60, (CurrentTick / SERVER_TICK_SPEED) % 60,
			TotalTicks / SERVER_TICK_SPEED / 60, (TotalTicks / SERVER_TICK_SPEED) % 60);
		UI()->DoLabel(&SeekBar, aBuffer, SeekBar.h * 0.70f, TEXTALIGN_MC);

		// do the logic
		if(UI()->CheckActiveItem(&s_PrevAmount))
		{
			if(!UI()->MouseButton(0))
			{
				UI()->SetActiveItem(0);
				if(!s_PausedBeforeSeeking)
					DemoPlayer()->Unpause();
				s_PrevAmount = -1.0f; // so that the same position can be seeked again after releasing the mouse
			}
			else
			{
				float Amount = clamp((UI()->MouseX() - SeekBar.x - Rounding) / (float) (SeekBar.w - 2 * Rounding), 0.0f, 1.0f);
				if(absolute(s_PrevAmount - Amount) >= (0.1f / UI()->Screen()->w))
				{
					s_PrevAmount = Amount;
					PositionToSeek = Amount;
				}
			}
		}
		else if(UI()->HotItem() == &s_PrevAmount)
		{
			if(UI()->MouseButton(0))
			{
				UI()->SetActiveItem(&s_PrevAmount);
				s_PausedBeforeSeeking = pInfo->m_Paused;
				if(!pInfo->m_Paused)
					DemoPlayer()->Pause();
			}
			else
			{
				int HoveredTick = (int) (clamp((UI()->MouseX() - SeekBar.x - Rounding) / (float) (SeekBar.w - 2 * Rounding), 0.0f, 1.0f) * TotalTicks);
				str_format(aBuffer, sizeof(aBuffer), "%d:%02d",
					HoveredTick / SERVER_TICK_SPEED / 60, (HoveredTick / SERVER_TICK_SPEED) % 60);
				UI()->DoTooltip(&s_PrevAmount, &SeekBar, aBuffer);
			}
		}

		if(UI()->MouseHovered(&SeekBar))
			UI()->SetHotItem(&s_PrevAmount);
	}

	// rewind when reaching the end
	if(CurrentTick == TotalTicks)
	{
		DemoPlayer()->Pause();
		PositionToSeek = 0.0f;
	}

	if(UI()->KeyPress(KEY_MOUSE_WHEEL_UP) || UI()->KeyPress(KEY_PLUS) || UI()->KeyPress(KEY_KP_PLUS))
		DemoPlayer()->SetSpeedIndex(+1);
	else if(UI()->KeyPress(KEY_MOUSE_WHEEL_DOWN) || UI()->KeyPress(KEY_MINUS) || UI()->KeyPress(KEY_KP_MINUS))
		DemoPlayer()->SetSpeedIndex(-1);

	// add spacebar for toggling Play/Pause
	if(UI()->KeyPress(KEY_SPACE))
	{
		if(!pInfo->m_Paused)
			DemoPlayer()->Pause();
		else
			DemoPlayer()->Unpause();
		SeekBarActivate = true;
	}

	// skip forward/backward using left/right arrow keys
	const bool ShiftDown = Input()->KeyIsPressed(KEY_LSHIFT) || Input()->KeyIsPressed(KEY_RSHIFT);
	const bool SkipBackwards = UI()->KeyPress(KEY_LEFT);
	const bool SkipForwards = UI()->KeyPress(KEY_RIGHT);
	if(SkipBackwards || SkipForwards)
	{
		int DesiredTick = 0;
		if(CtrlDown)
		{
			// Go to previous/next marker if ctrl is held.
			// Go to start/end if there is no marker.

			// Threshold to consider all ticks close to a marker to be that marker's position.
			// Necessary, as setting the demo player's position does not set it to exactly the desired tick.
			const int Threshold = 10;

			if(SkipForwards)
			{
				DesiredTick = TotalTicks - 1; // jump to end if no markers, or after last one
				for(int i = 0; i < pInfo->m_NumTimelineMarkers; i++)
				{
					const int MarkerTick = pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick;
					if(absolute(MarkerTick - CurrentTick) < Threshold)
					{
						if(i + 1 < pInfo->m_NumTimelineMarkers)
							DesiredTick = pInfo->m_aTimelineMarkers[i + 1] - pInfo->m_FirstTick;
						break;
					}
					else if(CurrentTick < MarkerTick)
					{
						DesiredTick = MarkerTick;
						break;
					}
				}
			}
			else
			{
				DesiredTick = 0; // jump to start if no markers, or before first one
				for(int i = pInfo->m_NumTimelineMarkers - 1; i >= 0; i--)
				{
					const int MarkerTick = pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick;
					if(absolute(MarkerTick - CurrentTick) < Threshold)
					{
						if(i > 0)
							DesiredTick = pInfo->m_aTimelineMarkers[i - 1] - pInfo->m_FirstTick;
						break;
					}
					else if(CurrentTick > MarkerTick)
					{
						DesiredTick = MarkerTick;
						break;
					}
				}
			}

			// Skipping to previous marker/the end is inconvenient if demo continues running
			DemoPlayer()->Pause();
		}
		else
		{
			// Skip longer time if shift is held
			const int SkippedTicks = (ShiftDown ? 30 : 5) * SERVER_TICK_SPEED;
			DesiredTick = CurrentTick + (SkipBackwards ? -1 : 1) * SkippedTicks;
		}

		PositionToSeek = clamp(DesiredTick, 0, TotalTicks - 1) / (float) TotalTicks;
		SeekBarActivate = true;
	}
	else
	{
		// Skip to 0%, 10%, ..., 90% with number keys
		for(int Digit = 0; Digit < 10; ++Digit)
		{
			if(UI()->KeyPress(DigitToNumberKey(Digit)) || UI()->KeyPress(DigitToKeypadKey(Digit)))
			{
				PositionToSeek = Digit / 10.0f;
				SeekBarActivate = true;
				break;
			}
		}
	}

	// Advance single frame forward/backward with period/comma key
	const bool TickForwards = UI()->KeyPress(KEY_PERIOD);
	const bool TickBackwards = UI()->KeyPress(KEY_COMMA);
	if(PositionToSeek < 0.0f && (TickForwards || TickBackwards))
	{
		m_pClient->m_SuppressEvents = true;
		DemoPlayer()->SetPos(pInfo->m_CurrentTick + (TickForwards ? 3 : 0));
		m_pClient->m_SuppressEvents = false;
		DemoPlayer()->Pause();
		SeekBarActivate = true;
	}

	if(SeekBarActivate)
	{
		m_SeekBarActive = true;
		m_SeekBarActivatedTime = Now;
	}

	if(m_MenuActive)
	{
		// do buttons
		CUIRect Button;

		// combined play and pause button
		ButtonBar.VSplitLeft(ButtonbarHeight, &Button, &ButtonBar);
		static CButtonContainer s_PlayPauseButton;
		if(!pInfo->m_Paused)
		{
			if(DoButton_SpriteID(&s_PlayPauseButton, IMAGE_DEMOBUTTONS, SPRITE_DEMOBUTTON_PAUSE, false, &Button, CUIRect::CORNER_ALL))
				DemoPlayer()->Pause();
		}
		else
		{
			if(DoButton_SpriteID(&s_PlayPauseButton, IMAGE_DEMOBUTTONS, SPRITE_DEMOBUTTON_PLAY, false, &Button, CUIRect::CORNER_ALL))
				DemoPlayer()->Unpause();
		}

		// stop button
		ButtonBar.VSplitLeft(Margins, 0, &ButtonBar);
		ButtonBar.VSplitLeft(ButtonbarHeight, &Button, &ButtonBar);
		static CButtonContainer s_ResetButton;
		if(DoButton_SpriteID(&s_ResetButton, IMAGE_DEMOBUTTONS, SPRITE_DEMOBUTTON_STOP, false, &Button, CUIRect::CORNER_ALL))
		{
			DemoPlayer()->Pause();
			PositionToSeek = 0.0f;
		}

		// slowdown
		ButtonBar.VSplitLeft(Margins, 0, &ButtonBar);
		ButtonBar.VSplitLeft(ButtonbarHeight, &Button, &ButtonBar);
		static CButtonContainer s_SlowDownButton;
		if(DoButton_SpriteID(&s_SlowDownButton, IMAGE_DEMOBUTTONS, SPRITE_DEMOBUTTON_SLOWER, false, &Button, CUIRect::CORNER_ALL))
			DemoPlayer()->SetSpeedIndex(-1);

		// fastforward
		ButtonBar.VSplitLeft(Margins, 0, &ButtonBar);
		ButtonBar.VSplitLeft(ButtonbarHeight, &Button, &ButtonBar);
		static CButtonContainer s_FastForwardButton;
		if(DoButton_SpriteID(&s_FastForwardButton, IMAGE_DEMOBUTTONS, SPRITE_DEMOBUTTON_FASTER, false, &Button, CUIRect::CORNER_ALL))
			DemoPlayer()->SetSpeedIndex(+1);

		// speed meter
		ButtonBar.VSplitLeft(Margins * 3, 0, &ButtonBar);
		char aBuffer[64];
		str_format(aBuffer, sizeof(aBuffer), pInfo->m_Speed >= 1.0f ? "x%.0f" : "x%.2f", pInfo->m_Speed);
		UI()->DoLabel(&ButtonBar, aBuffer, Button.h * 0.7f, TEXTALIGN_LEFT);

		// close button
		ButtonBar.VSplitRight(ButtonbarHeight * 3, &ButtonBar, &Button);
		static CButtonContainer s_ExitButton;
		if(DoButton_Menu(&s_ExitButton, Localize("Close"), 0, &Button))
			Client()->Disconnect();

		// demo name
		char aDemoName[64] = {0};
		DemoPlayer()->GetDemoName(aDemoName, sizeof(aDemoName));
		char aBuf[128];
		str_format(aBuf, sizeof(aBuf), Localize("Demofile: %s"), aDemoName);
		UI()->DoLabel(&NameBar, aBuf, Button.h * 0.5f, TEXTALIGN_TL, NameBar.w);
	}

	if(PositionToSeek >= 0.0f && PositionToSeek <= 1.0f)
	{
		m_pClient->OnReset();
		m_pClient->m_SuppressEvents = true;
		DemoPlayer()->SetPos(PositionToSeek);
		m_pClient->m_SuppressEvents = false;
	}

	UI()->MapScreen();
}

int CMenus::DemolistFetchCallback(const CFsFileInfo *pFileInfo, int IsDir, int StorageType, void *pUser)
{
	CMenus *pSelf = (CMenus *) pUser;
	const char *pName = pFileInfo->m_pName;
	if(str_comp(pName, ".") == 0 || (str_comp(pName, "..") == 0 && str_comp(pSelf->m_aCurrentDemoFolder, "demos") == 0) || (!IsDir && !str_endswith(pName, ".demo")))
	{
		return 0;
	}
	if(!IsDir && pSelf->Config()->m_BrDemoFilter[0] && !str_find_nocase(pName, pSelf->Config()->m_BrDemoFilter))
		return 0;

	CDemoItem Item;
	str_copy(Item.m_aFilename, pName, sizeof(Item.m_aFilename));
	if(IsDir)
	{
		str_format(Item.m_aName, sizeof(Item.m_aName), "%s/", pName);
	}
	else
	{
		str_truncate(Item.m_aName, sizeof(Item.m_aName), pName, str_length(pName) - 5);
		Item.m_Date = pFileInfo->m_TimeModified;
		Item.m_Size = (int64)pFileInfo->m_Size;

		// Use a cached header while the demo file metadata is unchanged.
		CDemoHeaderCacheEntry Key;
		str_copy(Key.m_aFolder, pSelf->m_aCurrentDemoFolder, sizeof(Key.m_aFolder));
		str_copy(Key.m_aFilename, pName, sizeof(Key.m_aFilename));
		Key.m_StorageType = StorageType;
		sorted_array<CDemoHeaderCacheEntry>::range r = ::find_binary(pSelf->m_lDemoHeaderCache.all(), Key);
		if(!r.empty() && r.front().m_Size == Item.m_Size && r.front().m_Date == Item.m_Date)
		{
			Item.m_InfosLoaded = true;
			Item.m_Valid = r.front().m_Valid;
			Item.m_Info = r.front().m_Info;
		}
	}
	Item.m_IsDir = IsDir != 0;
	Item.m_StorageType = StorageType;
	pSelf->m_lDemos.add_unsorted(Item);

	return 0;
}

void CMenus::DemolistPopulate()
{
	m_DemolistFetching = false;
	m_DemolistFetchIndex = 0;
	m_lDemos.clear();
	if(!str_comp(m_aCurrentDemoFolder, "demos"))
		m_DemolistStorageType = IStorage::TYPE_ALL;
	Storage()->ListDirectoryFileInfo(m_DemolistStorageType, m_aCurrentDemoFolder, DemolistFetchCallback, this);
	m_lDemos.sort_range_by(CDemoComparator(
		Config()->m_BrDemoSort, Config()->m_BrDemoSortOrder));
	// Resolve cached headers through the shared map index.
	for(int i = 0; i < m_lDemos.size(); i++)
	{
		CDemoItem &Item = m_lDemos[i];
		if(!Item.m_IsDir && Item.m_InfosLoaded)
			Item.m_MapStatus = Item.m_Valid && DemoMapAvailable(Item.m_Info) ? 1 : 0;
	}
}

void CMenus::DemolistOnUpdate(bool Reset)
{
	m_DemolistSelectedIndex = Reset                                      ? m_lDemos.size() > 0 ? 0 : -1 :
				  m_DemolistSelectedIndex >= m_lDemos.size() ? m_lDemos.size() - 1 :
									       m_DemolistSelectedIndex;
	m_DemolistSelectedIsDir = m_DemolistSelectedIndex < 0 ? false : m_lDemos[m_DemolistSelectedIndex].m_IsDir;
}

// State for recursively collecting map files before any hashing.
struct CDemoMapScanData
{
	CMenus *m_pSelf;
	char m_aPath[IO_MAX_PATH_LENGTH];
	int m_Depth;
};

int CMenus::DemoMapFileScan(const char *pName, int IsDir, int StorageType, void *pUser)
{
	CDemoMapScanData *pData = static_cast<CDemoMapScanData *>(pUser);
	if(str_comp(pName, ".") == 0 || str_comp(pName, "..") == 0)
		return 0;

	char aPath[IO_MAX_PATH_LENGTH];
	str_format(aPath, sizeof(aPath), "%s/%s", pData->m_aPath, pName);
	if(IsDir)
	{
		if(pData->m_Depth < 8)
		{
			CDemoMapScanData Sub = *pData;
			str_copy(Sub.m_aPath, aPath, sizeof(Sub.m_aPath));
			Sub.m_Depth++;
			pData->m_pSelf->Storage()->ListDirectory(StorageType, aPath, DemoMapFileScan, &Sub);
		}
		return 0;
	}
	if(!str_endswith(pName, ".map"))
		return 0;

	CDemoMapFile Entry;
	str_copy(Entry.m_aName, pName, sizeof(Entry.m_aName));
	str_copy(Entry.m_aPath, aPath, sizeof(Entry.m_aPath));
	Entry.m_StorageType = StorageType;
	pData->m_pSelf->m_lDemoMapFiles.add(Entry);
	return 0;
}

void CMenus::BuildDemoMapIndex()
{
	m_lDemoMapFiles.clear();
	m_DemoMapFilesLoaded = true;
	// Scan both map sources so later checks only hash matching files.
	const char *paDirs[] = {"maps", "downloadedmaps"};
	for(unsigned i = 0; i < sizeof(paDirs) / sizeof(paDirs[0]); i++)
	{
		CDemoMapScanData Data;
		Data.m_pSelf = this;
		str_copy(Data.m_aPath, paDirs[i], sizeof(Data.m_aPath));
		Data.m_Depth = 0;
		Storage()->ListDirectory(IStorage::TYPE_ALL, paDirs[i], DemoMapFileScan, &Data);
	}
}

bool CMenus::DemoMapAvailable(const CDemoHeader &Info)
{
	if(!m_DemoMapFilesLoaded)
		BuildDemoMapIndex();

	const unsigned Crc = bytes_be_to_uint(Info.m_aMapCrc);
	const unsigned Size = bytes_be_to_uint(Info.m_aMapSize);
	const int NameLength = str_length(Info.m_aMapName);
	char aMapFile[128];
	str_format(aMapFile, sizeof(aMapFile), "%s.map", Info.m_aMapName);
	for(int i = 0; i < m_lDemoMapFiles.size(); i++)
	{
		CDemoMapFile &Entry = m_lDemoMapFiles[i];
		bool NameMatches = false;
		if(str_startswith(Entry.m_aPath, "maps/"))
			NameMatches = str_comp(Entry.m_aName, aMapFile) == 0;
		else if(str_startswith(Entry.m_aPath, "downloadedmaps/"))
			NameMatches = str_startswith(Entry.m_aName, Info.m_aMapName) && Entry.m_aName[NameLength] == '_';
		if(!NameMatches)
			continue;

		// Hash each map file at most once per index.
		if(!Entry.m_Hashed)
		{
			Entry.m_Hashed = true;
			SHA256_DIGEST Sha256;
			Entry.m_HashValid = Storage()->GetHashAndSize(Entry.m_aPath, Entry.m_StorageType, &Sha256, &Entry.m_Crc, &Entry.m_Size);
		}
		if(Entry.m_HashValid && Entry.m_Crc == Crc && Entry.m_Size == Size)
			return true;
	}
	return false;
}

bool CMenus::FetchHeader(CDemoItem *pItem)
{
	if(!pItem->m_InfosLoaded)
	{
		char aBuffer[IO_MAX_PATH_LENGTH];
		str_format(aBuffer, sizeof(aBuffer), "%s/%s", m_aCurrentDemoFolder, pItem->m_aFilename);
		pItem->m_Valid = DemoPlayer()->GetDemoInfo(aBuffer, pItem->m_StorageType, &pItem->m_Info);
		pItem->m_MapStatus = pItem->m_Valid && DemoMapAvailable(pItem->m_Info) ? 1 : 0;
		pItem->m_InfosLoaded = true;

		// Store the header so reopening the folder skips the file read.
		CDemoHeaderCacheEntry Entry;
		str_copy(Entry.m_aFolder, m_aCurrentDemoFolder, sizeof(Entry.m_aFolder));
		str_copy(Entry.m_aFilename, pItem->m_aFilename, sizeof(Entry.m_aFilename));
		Entry.m_StorageType = pItem->m_StorageType;
		Entry.m_Date = pItem->m_Date;
		Entry.m_Size = pItem->m_Size;
		Entry.m_Valid = pItem->m_Valid;
		Entry.m_Info = pItem->m_Info;
		sorted_array<CDemoHeaderCacheEntry>::range r = ::find_binary(m_lDemoHeaderCache.all(), Entry);
		if(r.empty())
			m_lDemoHeaderCache.add(Entry);
		else
			r.front() = Entry;
	}
	return pItem->m_Valid;
}

void CMenus::RenderDemoList(CUIRect MainView)
{
	CUIRect BottomView;
	MainView.HSplitTop(20.0f, 0, &MainView);

	// back button
	RenderBackButton(MainView);

	// demo search
	CUIRect FilterRow, FilterLabel, FilterEdit, FilterClear;
	MainView.HSplitTop(20.0f, &FilterRow, &MainView);
	MainView.HSplitTop(5.0f, 0, &MainView);
	FilterRow.VSplitLeft(60.0f, &FilterLabel, &FilterRow);
	UI()->DoLabel(&FilterLabel, Localize("Search:"), 14.0f, TEXTALIGN_ML);
	FilterRow.VSplitRight(20.0f, &FilterEdit, &FilterClear);
	static CLineInput s_DemoFilterInput(Config()->m_BrDemoFilter, sizeof(Config()->m_BrDemoFilter));
	if(UI()->DoEditBox(&s_DemoFilterInput, &FilterEdit, 14.0f))
	{
		DemolistPopulate();
		DemolistOnUpdate(true);
	}
	static CButtonContainer s_ClearFilterButton;
	if(DoButton_SpriteID(&s_ClearFilterButton, IMAGE_TOOLICONS, SPRITE_TOOL_X_A, false, &FilterClear, CUIRect::CORNER_R, 5.0f, true))
	{
		Config()->m_BrDemoFilter[0] = 0;
		s_DemoFilterInput.Clear();
		DemolistPopulate();
		DemolistOnUpdate(true);
	}

	// cut view
	MainView.HSplitBottom(80.0f, &MainView, &BottomView);
	MainView.Draw(vec4(0.0f, 0.0f, 0.0f, Config()->m_ClMenuAlpha / 100.0f));
	BottomView.HSplitTop(20.f, 0, &BottomView);

	static int s_Inited = 0;
	if(!s_Inited)
	{
		DemolistPopulate();
		DemolistOnUpdate(true);
		s_Inited = 1;
	}

	// load demo headers incrementally so a large library does not stall the menu
	if(m_DemolistFetching)
	{
		int Processed = 0;
		while(m_DemolistFetchIndex < m_lDemos.size() && Processed < 4)
		{
			CDemoItem &Item = m_lDemos[m_DemolistFetchIndex++];
			if(!Item.m_IsDir && str_comp(Item.m_aFilename, "..") != 0)
				FetchHeader(&Item);
			Processed++;
		}
		if(m_DemolistFetchIndex >= m_lDemos.size())
		{
			m_DemolistFetching = false;
			m_lDemos.sort_range_by(CDemoComparator(Config()->m_BrDemoSort, Config()->m_BrDemoSortOrder));
			DemolistOnUpdate(false);
		}
	}

	char aFooterLabel[128] = {0};
	if(m_DemolistSelectedIndex >= 0)
	{
		CDemoItem *pItem = &m_lDemos[m_DemolistSelectedIndex];
		if(str_comp(pItem->m_aFilename, "..") == 0)
			str_copy(aFooterLabel, Localize("Parent Folder"), sizeof(aFooterLabel));
		else if(m_DemolistSelectedIsDir)
			str_copy(aFooterLabel, Localize("Folder"), sizeof(aFooterLabel));
		else if(!FetchHeader(pItem))
			str_copy(aFooterLabel, Localize("Invalid Demo"), sizeof(aFooterLabel));
		else
			str_copy(aFooterLabel, Localize("Demo details"), sizeof(aFooterLabel));
	}

	static bool s_DemoDetailsActive = true;
	const int NumOptions = 9;
	const float ButtonHeight = 20.0f;
	const float ButtonSpacing = 2.0f;
	const float HMargin = 5.0f;
	const float BackgroundHeight = s_DemoDetailsActive ? (float) (NumOptions + 1) * ButtonHeight + (float) NumOptions * ButtonSpacing : ButtonHeight;

	CUIRect ListBox, Button, FileIcon;
	MainView.HSplitTop(MainView.h - BackgroundHeight - 2 * HMargin, &ListBox, &MainView);

	// demo list header
	static CListBox s_ListBox;
	int64 TotalSize = 0;
	int NumDemos = 0;
	for(sorted_array<CDemoItem>::range r = m_lDemos.all(); !r.empty(); r.pop_front())
	{
		if(!r.front().m_IsDir)
		{
			TotalSize += r.front().m_Size;
			NumDemos++;
		}
	}
	char aListHeader[128];
	if(NumDemos > 0)
	{
		char aTotalSize[32];
		FormatFileSize(aTotalSize, sizeof(aTotalSize), TotalSize);
		str_format(aListHeader, sizeof(aListHeader), "%s (%d, %s)", Localize("Recorded"), NumDemos, aTotalSize);
	}
	else
		str_copy(aListHeader, Localize("Recorded"), sizeof(aListHeader));
	s_ListBox.DoHeader(&ListBox, aListHeader, UI()->GetListHeaderHeight());

	// demo list column headers
	CUIRect Headers;
	ListBox.HMargin(UI()->GetListHeaderHeight() + 2.0f, &Headers);
	Headers.h = UI()->GetListHeaderHeight();

	Headers.Draw(vec4(0.0f, 0, 0, 0.15f), 0.0f, CUIRect::CORNER_NONE);

	int NumCols = sizeof(ms_aDemoCols) / sizeof(CColumn);

	// do layout
	for(int i = 0; i < NumCols; i++)
	{
		if(ms_aDemoCols[i].m_Direction == -1)
		{
			Headers.VSplitLeft(ms_aDemoCols[i].m_Width, &ms_aDemoCols[i].m_Rect, &Headers);

			if(i + 1 < NumCols)
			{
				Headers.VSplitLeft(2, &ms_aDemoCols[i].m_Spacer, &Headers);
			}
		}
	}

	for(int i = NumCols - 1; i >= 0; i--)
	{
		if(ms_aDemoCols[i].m_Direction == 1)
		{
			Headers.VSplitRight(ms_aDemoCols[i].m_Width, &Headers, &ms_aDemoCols[i].m_Rect);
			Headers.VSplitRight(2, &Headers, &ms_aDemoCols[i].m_Spacer);
		}
	}

	for(int i = 0; i < NumCols; i++)
	{
		if(ms_aDemoCols[i].m_Direction == 0)
			ms_aDemoCols[i].m_Rect = Headers;
		if(i == NumCols - 1)
			ms_aDemoCols[i].m_Rect.w -= s_ListBox.GetScrollBarWidth();
	}

	// do headers
	for(int i = 0; i < NumCols; i++)
	{
		if(DoButton_GridHeader(ms_aDemoCols[i].m_Caption, ms_aDemoCols[i].m_Caption, Config()->m_BrDemoSort == ms_aDemoCols[i].m_Sort, ms_aDemoCols[i].m_Align, &ms_aDemoCols[i].m_Rect, CUIRect::CORNER_ALL))
		{
			if(ms_aDemoCols[i].m_Sort != -1)
			{
				if(Config()->m_BrDemoSort == ms_aDemoCols[i].m_Sort)
					Config()->m_BrDemoSortOrder ^= 1;
				else
					Config()->m_BrDemoSortOrder = 0;
				Config()->m_BrDemoSort = ms_aDemoCols[i].m_Sort;
			}

			// Don't rescan in order to keep fetched headers, just resort
			if(m_DemolistSelectedIndex >= 0)
				str_copy(m_aDemolistPreviousSelection, m_lDemos[m_DemolistSelectedIndex].m_aFilename, sizeof(m_aDemolistPreviousSelection));
			m_lDemos.sort_range_by(CDemoComparator(
				Config()->m_BrDemoSort, Config()->m_BrDemoSortOrder));
			DemolistOnUpdate(false);
		}
	}

	// Restore previous selection based on name
	if(m_aDemolistPreviousSelection[0])
	{
		for(sorted_array<CDemoItem>::range r = m_lDemos.all(); !r.empty(); r.pop_front())
		{
			if(str_comp(r.front().m_aFilename, m_aDemolistPreviousSelection) == 0)
			{
				m_DemolistSelectedIndex = &r.front() - m_lDemos.base_ptr();
				break;
			}
		}
		m_aDemolistPreviousSelection[0] = '\0';
		s_ListBox.ScrollToSelected();
	}

	s_ListBox.DoSpacing(UI()->GetListHeaderHeight());

	s_ListBox.DoStart(20.0f, m_lDemos.size(), 1, 3, m_DemolistSelectedIndex);
	for(sorted_array<CDemoItem>::range r = m_lDemos.all(); !r.empty(); r.pop_front())
	{
		CListboxItem Item = s_ListBox.DoNextItem(&r.front(), (&r.front() - m_lDemos.base_ptr()) == m_DemolistSelectedIndex);

		// marker count
		const CDemoItem &DemoItem = r.front();
		const int DemoMarkerCount = DemoItem.GetMarkerCount();

		if(Item.m_Visible)
		{
			Item.m_Rect.VSplitLeft(Item.m_Rect.h, &FileIcon, &Item.m_Rect);
			Item.m_Rect.VSplitLeft(5.0f, 0, &Item.m_Rect);
			FileIcon.Margin(3.0f, &FileIcon);
			FileIcon.x += 3.0f;

			vec4 IconColor = vec4(1, 1, 1, 1);
			if(!DemoItem.m_IsDir)
			{
				if(DemoItem.m_MapStatus == 0)
					IconColor = vec4(1.0f, 0.4f, 0.4f, 1.0f); // map missing
				else if(DemoMarkerCount < 0)
					IconColor = vec4(0.6f, 0.6f, 0.6f, 1.0f); // not loaded
				else if(DemoMarkerCount > 0)
					IconColor = vec4(0.5, 1, 0.5, 1);
			}

			DoIcon(IMAGE_FILEICONS, DemoItem.m_IsDir ? SPRITE_FILE_FOLDER : SPRITE_FILE_DEMO1, &FileIcon, &IconColor);
			if(DemoItem.m_MapStatus == 0)
				UI()->DoTooltip(&DemoItem.m_MapStatus, &FileIcon, Localize("The map required by this demo is missing."));

			for(int c = 0; c < NumCols; c++)
			{
				CUIRect Button;
				Button.x = ms_aDemoCols[c].m_Rect.x;
				Button.y = FileIcon.y;
				Button.h = ms_aDemoCols[c].m_Rect.h;
				Button.w = ms_aDemoCols[c].m_Rect.w;

				int ID = ms_aDemoCols[c].m_ID;

				if(Item.m_Selected)
				{
					TextRender()->TextColor(CUI::ms_HighlightTextColor);
					TextRender()->TextSecondaryColor(CUI::ms_HighlightTextOutlineColor);
				}
				if(ID == COL_DEMO_NAME)
				{
					Button.x += FileIcon.w + 10.0f;
					UI()->DoLabel(&Button, DemoItem.m_aName, Item.m_Rect.h * CUI::ms_FontmodHeight * 0.8f, TEXTALIGN_LEFT);
				}
				else if(ID == COL_DEMO_LENGTH && !DemoItem.m_IsDir && DemoItem.m_InfosLoaded && DemoItem.m_Valid)
				{
					int Length = DemoItem.Length();
					char aLength[32];
					str_format(aLength, sizeof(aLength), "%d:%02d", Length / 60, Length % 60);
					Button.VMargin(4.0f, &Button);
					if(!Item.m_Selected)
						TextRender()->TextColor(CUI::ms_TransparentTextColor);
					UI()->DoLabel(&Button, aLength, Item.m_Rect.h * CUI::ms_FontmodHeight * 0.8f, TEXTALIGN_RIGHT);
				}
				else if(ID == COL_DEMO_MAP && !DemoItem.m_IsDir)
				{
					const char *pMap = DemoItem.m_InfosLoaded && DemoItem.m_Valid ? DemoItem.m_Info.m_aMapName : "...";
					Button.VMargin(4.0f, &Button);
					if(!Item.m_Selected)
						TextRender()->TextColor(DemoItem.m_MapStatus == 0 ? vec4(1.0f, 0.4f, 0.4f, 1.0f) : CUI::ms_TransparentTextColor);
					UI()->DoLabel(&Button, pMap, Item.m_Rect.h * CUI::ms_FontmodHeight * 0.8f, TEXTALIGN_LEFT);
				}
				else if(ID == COL_DEMO_SIZE && !DemoItem.m_IsDir)
				{
					char aSize[32];
					FormatFileSize(aSize, sizeof(aSize), DemoItem.m_Size);
					Button.VMargin(4.0f, &Button);
					if(!Item.m_Selected)
						TextRender()->TextColor(CUI::ms_TransparentTextColor);
					UI()->DoLabel(&Button, aSize, Item.m_Rect.h * CUI::ms_FontmodHeight * 0.8f, TEXTALIGN_RIGHT);
				}
				else if(ID == COL_DEMO_DATE && !DemoItem.m_IsDir)
				{
					char aDate[64];
					str_timestamp_ex(DemoItem.m_Date, aDate, sizeof(aDate), FORMAT_SPACE);
					if(!Item.m_Selected)
						TextRender()->TextColor(CUI::ms_TransparentTextColor);
					UI()->DoLabel(&Button, aDate, Item.m_Rect.h * CUI::ms_FontmodHeight * 0.8f, TEXTALIGN_CENTER);
				}
				TextRender()->TextColor(CUI::ms_DefaultTextColor);
				if(Item.m_Selected)
					TextRender()->TextSecondaryColor(CUI::ms_DefaultTextOutlineColor);
			}
		}
	}
	m_DemolistSelectedIndex = s_ListBox.DoEnd();
	DemolistOnUpdate(false);

	MainView.HSplitTop(HMargin, 0, &MainView);
	static int s_DemoDetailsDropdown = 0;
	DoIndependentDropdownMenu(&s_DemoDetailsDropdown, &MainView, aFooterLabel, ButtonHeight, &CMenus::RenderDemoDetails, &s_DemoDetailsActive);

	// demo buttons
	int NumButtons = m_DemolistSelectedIsDir ? 3 : 5;
	float Spacing = 3.0f;
	float ButtonWidth = (BottomView.w / 6.0f) - (Spacing * 5.0) / 6.0f;
	float BackgroundWidth = ButtonWidth * (float) NumButtons + (float) (NumButtons - 1) * Spacing;

	BottomView.VSplitRight(BackgroundWidth, 0, &BottomView);
	RenderBackgroundShadow(&BottomView, true);

	BottomView.HSplitTop(25.0f, &BottomView, 0);
	if(!m_DemolistSelectedIsDir)
	{
		BottomView.VSplitLeft(ButtonWidth, &Button, &BottomView);
		static CButtonContainer s_DeleteButton;
		if(DoButton_Menu(&s_DeleteButton, Localize("Delete"), 0, &Button) || UI()->ConsumeHotkey(CUI::HOTKEY_DELETE))
		{
			if(m_DemolistSelectedIndex >= 0)
			{
				UI()->SetActiveItem(0);
				char aBuf[128];
				str_format(aBuf, sizeof(aBuf), Localize("Are you sure that you want to delete the demo '%s'?"), m_lDemos[m_DemolistSelectedIndex].m_aFilename);
				PopupConfirm(Localize("Delete demo"), aBuf, Localize("Yes"), Localize("No"), &CMenus::PopupConfirmDeleteDemo);
				return;
			}
		}

		BottomView.VSplitLeft(Spacing, 0, &BottomView);
		BottomView.VSplitLeft(ButtonWidth, &Button, &BottomView);
		static CButtonContainer s_RenameButton;
		if(DoButton_Menu(&s_RenameButton, Localize("Rename"), 0, &Button))
		{
			if(m_DemolistSelectedIndex >= 0)
			{
				m_Popup = POPUP_RENAME_DEMO;
				char aFilename[IO_MAX_PATH_LENGTH];
				str_copy(aFilename, m_lDemos[m_DemolistSelectedIndex].m_aFilename,
					minimum<int>(str_length(m_lDemos[m_DemolistSelectedIndex].m_aFilename) - str_length(".demo") + 1, sizeof(aFilename)));
				m_DemoNameInput.Set(aFilename);
				m_DemoNameInput.SetCursorOffset(m_DemoNameInput.GetLength());
				m_DemoNameInput.SetSelection(0, m_DemoNameInput.GetLength());
				UI()->SetActiveItem(&m_DemoNameInput);
				return;
			}
		}
		BottomView.VSplitLeft(Spacing, 0, &BottomView);
	}

	BottomView.VSplitLeft(ButtonWidth, &Button, &BottomView);
	static CButtonContainer s_RefreshButton;
	if(DoButton_Menu(&s_RefreshButton, Localize("Refresh"), 0, &Button) || (UI()->KeyPress(KEY_R) && (Input()->KeyIsPressed(KEY_LCTRL) || Input()->KeyIsPressed(KEY_RCTRL))))
	{
		if(m_DemolistSelectedIndex >= 0)
			str_copy(m_aDemolistPreviousSelection, m_lDemos[m_DemolistSelectedIndex].m_aFilename, sizeof(m_aDemolistPreviousSelection));
		// Drop the map index so newly downloaded maps are seen.
		m_DemoMapFilesLoaded = false;
		DemolistPopulate();
		DemolistOnUpdate(false);
	}

	BottomView.VSplitLeft(Spacing, 0, &BottomView);
	BottomView.VSplitLeft(ButtonWidth, &Button, &BottomView);
	static CButtonContainer s_FetchButton;
	char aFetchLabel[128];
	// The fetch button shows progress and cancels while a fetch is running.
	if(m_DemolistFetching && m_lDemos.size() > 0)
		str_format(aFetchLabel, sizeof(aFetchLabel), "%s %d/%d", Localize("Fetch Info"), m_DemolistFetchIndex, m_lDemos.size());
	else
		str_copy(aFetchLabel, Localize("Fetch Info"), sizeof(aFetchLabel));
	if(DoButton_Menu(&s_FetchButton, aFetchLabel, m_DemolistFetching, &Button))
	{
		if(m_DemolistFetching)
			m_DemolistFetching = false;
		else
		{
			if(m_DemolistSelectedIndex >= 0)
				str_copy(m_aDemolistPreviousSelection, m_lDemos[m_DemolistSelectedIndex].m_aFilename, sizeof(m_aDemolistPreviousSelection));
			m_DemolistFetching = true;
			m_DemolistFetchIndex = 0;
		}
	}
	if(m_DemolistFetching)
		UI()->DoTooltip(&s_FetchButton, &Button, Localize("Cancel"));

	BottomView.VSplitLeft(Spacing, 0, &BottomView);
	BottomView.VSplitLeft(ButtonWidth, &Button, &BottomView);
	static CButtonContainer s_PlayButton;
	if(DoButton_Menu(&s_PlayButton, m_DemolistSelectedIsDir ? Localize("Open") : Localize("Play", "DemoBrowser"), 0, &Button) || s_ListBox.WasItemActivated())
	{
		if(m_DemolistSelectedIndex >= 0)
		{
			if(m_DemolistSelectedIsDir) // folder
			{
				if(str_comp(m_lDemos[m_DemolistSelectedIndex].m_aFilename, "..") == 0) // parent folder
					fs_parent_dir(m_aCurrentDemoFolder);
				else // sub folder
				{
					char aTemp[IO_MAX_PATH_LENGTH];
					str_copy(aTemp, m_aCurrentDemoFolder, sizeof(aTemp));
					str_format(m_aCurrentDemoFolder, sizeof(m_aCurrentDemoFolder), "%s/%s", aTemp, m_lDemos[m_DemolistSelectedIndex].m_aFilename);
					m_DemolistStorageType = m_lDemos[m_DemolistSelectedIndex].m_StorageType;
				}
				DemolistPopulate();
				DemolistOnUpdate(true);
			}
			else // file
			{
				CDemoItem &Item = m_lDemos[m_DemolistSelectedIndex];
				const bool Valid = FetchHeader(&Item);
				if(Valid)
					Item.m_MapStatus = DemoMapAvailable(Item.m_Info) ? 1 : 0;
				if(!Valid)
				{
					PopupMessage(Localize("Error"), Localize("Unable to load the demo"), Localize("Ok"));
					UI()->SetActiveItem(0);
				}
				else if(Item.m_MapStatus == 0)
				{
					char aBuf[256];
					str_format(aBuf, sizeof(aBuf), Localize("The map '%s' required by this demo is not available."), Item.m_Info.m_aMapName);
					PopupMessage(Localize("Missing map"), aBuf, Localize("Ok"));
					UI()->SetActiveItem(0);
				}
				else
				{
					str_format(m_aDemoLoadingFile, sizeof(m_aDemoLoadingFile), "%s/%s", m_aCurrentDemoFolder, Item.m_aFilename);
					m_DemoLoadingStorageType = Item.m_StorageType;
					m_Popup = POPUP_LOADING_DEMO;
					UI()->SetActiveItem(0);
				}
			}
		}
	}
}

void CMenus::PopupConfirmDeleteDemo()
{
	if(m_DemolistSelectedIndex >= 0 && !m_DemolistSelectedIsDir)
	{
		char aBuf[IO_MAX_PATH_LENGTH];
		str_format(aBuf, sizeof(aBuf), "%s/%s", m_aCurrentDemoFolder, m_lDemos[m_DemolistSelectedIndex].m_aFilename);
		if(Storage()->RemoveFile(aBuf, m_lDemos[m_DemolistSelectedIndex].m_StorageType))
		{
			DemolistPopulate();
			DemolistOnUpdate(false);
		}
		else
			PopupMessage(Localize("Error"), Localize("Unable to delete the demo"), Localize("Ok"));
	}
}

float CMenus::RenderDemoDetails(CUIRect View)
{
	// render demo info
	if(!m_DemolistSelectedIsDir && m_DemolistSelectedIndex >= 0 && m_lDemos[m_DemolistSelectedIndex].m_Valid && m_lDemos[m_DemolistSelectedIndex].m_InfosLoaded)
	{
		CUIRect Button;

		const float ButtonHeight = 20.0f;
		const float Spacing = 2.0f;

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		DoInfoBox(&Button, Localize("Created"), m_lDemos[m_DemolistSelectedIndex].m_Info.m_aTimestamp);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		DoInfoBox(&Button, Localize("Type"), m_lDemos[m_DemolistSelectedIndex].m_Info.m_aType);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		int Length = m_lDemos[m_DemolistSelectedIndex].Length();
		char aBuf[64];
		str_format(aBuf, sizeof(aBuf), "%d:%02d", Length / 60, Length % 60);
		DoInfoBox(&Button, Localize("Length"), aBuf);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		FormatFileSize(aBuf, sizeof(aBuf), m_lDemos[m_DemolistSelectedIndex].m_Size);
		DoInfoBox(&Button, Localize("File size"), aBuf);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		str_format(aBuf, sizeof(aBuf), "%d", m_lDemos[m_DemolistSelectedIndex].m_Info.m_Version);
		DoInfoBox(&Button, Localize("Version"), aBuf);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		DoInfoBox(&Button, Localize("Netversion"), m_lDemos[m_DemolistSelectedIndex].m_Info.m_aNetversion);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		const int MarkerCount = m_lDemos[m_DemolistSelectedIndex].GetMarkerCount();
		str_format(aBuf, sizeof(aBuf), "%d", MarkerCount);
		if(MarkerCount > 0)
			TextRender()->TextColor(0.5, 1, 0.5, 1);
		DoInfoBox(&Button, Localize("Markers"), aBuf);
		TextRender()->TextColor(1, 1, 1, 1);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		const bool MapMissing = m_lDemos[m_DemolistSelectedIndex].m_MapStatus == 0;
		if(MapMissing)
			TextRender()->TextColor(1.0f, 0.35f, 0.35f, 1.0f);
		DoInfoBox(&Button, MapMissing ? Localize("Map (missing)") : Localize("Map"), m_lDemos[m_DemolistSelectedIndex].m_Info.m_aMapName);
		TextRender()->TextColor(1, 1, 1, 1);

		View.HSplitTop(Spacing, 0, &View);
		View.HSplitTop(ButtonHeight, &Button, &View);
		Button.VMargin(ButtonHeight, &Button);

		CUIRect ButtonRight;
		Button.VSplitMid(&Button, &ButtonRight);
		const float Size = float(bytes_be_to_uint(m_lDemos[m_DemolistSelectedIndex].m_Info.m_aMapSize)) / 1024.0f;
		str_format(aBuf, sizeof(aBuf), Localize("%.3f KiB"), Size);
		DoInfoBox(&Button, Localize("Size"), aBuf);

		const unsigned Crc = bytes_be_to_uint(m_lDemos[m_DemolistSelectedIndex].m_Info.m_aMapCrc);
		str_format(aBuf, sizeof(aBuf), "%08x", Crc);
		DoInfoBox(&ButtonRight, Localize("Crc"), aBuf);
	}

	// unused
	return 0.0f;
}

void CMenus::Con_Play(IConsole::IResult *pResult, void *pUserData)
{
	CMenus *pSelf = (CMenus *) pUserData;
	str_copy(pSelf->m_aDemoLoadingFile, pResult->GetString(0), sizeof(pSelf->m_aDemoLoadingFile));
	pSelf->m_DemoLoadingStorageType = IStorage::TYPE_ALL;
	pSelf->m_Popup = POPUP_LOADING_DEMO;
}
