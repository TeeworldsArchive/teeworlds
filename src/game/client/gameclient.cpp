/* (c) Magnus Auvinen. See license.txt in the root of the distribution for more information. */
/* (c) Teeworlds Archive Project Contributors.                                               */
/* This is a modified version of Teeworlds - see license.txt for details.                    */
#include <base/system/thread.h>
#include <engine/contacts.h>
#include <engine/demo.h>
#include <engine/engine.h>
#include <engine/graphics.h>
#include <engine/map.h>
#include <engine/serverbrowser.h>
#include <engine/shared/config.h>
#include <engine/shared/snapshot.h>
#include <engine/sound.h>
#include <engine/storage.h>
#include <engine/textrender.h>

#include <generated/client_data.h>
#include <generated/protocol.h>

#include <algorithm>

#include <game/localization.h>
#include <game/version.h>
#include "lineinput.h"
#include "render.h"

#include "gameclient.h"

#include "components/binds.h"
#include "components/broadcast.h"
#include "components/camera.h"
#include "components/chat.h"
#include "components/console.h"
#include "components/controls.h"
#include "components/countryflags.h"
#include "components/damageind.h"
#include "components/debughud.h"
#include "components/effects.h"
#include "components/emoticon.h"
#include "components/flow.h"
#include "components/hud.h"
#include "components/infomessages.h"
#include "components/items.h"
#include "components/map.h"
#include "components/menus.h"
#include "components/motd.h"
#include "components/nameplates.h"
#include "components/notifications.h"
#include "components/particles.h"
#include "components/scoreboard.h"
#include "components/skins.h"
#include "components/sounds.h"
#include "components/spectator.h"
#include "components/stats.h"
#include "components/steamfriends.h"
#include "components/tees.h"
#include "components/voting.h"

inline void AppendDecimals(char *pBuf, int Size, int Time, int Precision)
{
	if(Precision > 0)
	{
		char aInvalid[] = ".---";
		char aMSec[] = {
			'.',
			(char) ('0' + (Time / 100) % 10),
			(char) ('0' + (Time / 10) % 10),
			(char) ('0' + Time % 10),
			0};
		char *pDecimals = Time < 0 ? aInvalid : aMSec;
		pDecimals[minimum(Precision, 3) + 1] = 0;
		str_append(pBuf, pDecimals, Size);
	}
}

void FormatTime(char *pBuf, int Size, int Time, int Precision)
{
	if(Time < 0)
		str_copy(pBuf, "-:--", Size);
	else
		str_format(pBuf, Size, "%02d:%02d", Time / (60 * 1000), (Time / 1000) % 60);
	AppendDecimals(pBuf, Size, Time, Precision);
}

void FormatTimeDiff(char *pBuf, int Size, int Time, int Precision, bool ForceSign)
{
	const char *pPositive = ForceSign ? "+" : "";
	const char *pSign = Time < 0 ? "-" : pPositive;
	Time = absolute(Time);
	str_format(pBuf, Size, "%s%d", pSign, Time / 1000);
	AppendDecimals(pBuf, Size, Time, Precision);
}

// instantiate all systems
static CInfoMessages gs_InfoMessages;
static CCamera gs_Camera;
static CChat gs_Chat;
static CMotd gs_Motd;
static CBroadcast gs_Broadcast;
static CGameConsole gs_GameConsole;
static CBinds gs_Binds;
static CParticles gs_Particles;
static CMenus gs_Menus;
static CSkins gs_Skins;
static CCountryFlags gs_CountryFlags;
static CFlow gs_Flow;
static CHud gs_Hud;
static CDebugHud gs_DebugHud;
static CNotifications gs_Notifications;
static CControls gs_Controls;
static CEffects gs_Effects;
static CScoreboard gs_Scoreboard;
static CSounds gs_Sounds;
static CEmoticon gs_Emoticon;
static CDamageInd gsDamageInd;
static CVoting gs_Voting;
static CSpectator gs_Spectator;
static CStats gs_Stats;
static CSteamFriends gs_SteamFriends;

static CTees gs_Tees;
static CNamePlates gs_NamePlates;
static CItems gs_Items;

static CMapComponent gs_MapComponent;

CGameClient::CStack::CStack() { m_Num = 0; }
void CGameClient::CStack::Add(class CComponent *pComponent) { m_apComponents[m_Num++] = pComponent; }

const char *CGameClient::Version() const { return GAME_VERSION; }
const char *CGameClient::NetVersion() const { return GAME_NETVERSION; }
const char *CGameClient::NetVersionHashUsed() const { return GAME_NETVERSION_HASH_FORCED; }
const char *CGameClient::NetVersionHashReal() const { return GAME_NETVERSION_HASH; }
int CGameClient::ClientVersion() const { return CLIENT_VERSION; }
int CGameClient::GetNumPlayers() const { return m_GameInfo.m_NumPlayers; }
const char *CGameClient::GetItemName(int Type) const { return m_NetObjHandler.GetObjName(Type); }
bool CGameClient::IsXmas() const { return Config()->m_ClShowXmasHats == 2 || (Config()->m_ClShowXmasHats == 1 && m_IsXmasDay); }
bool CGameClient::IsEaster() const { return Config()->m_ClShowEasterEggs == 2 || (Config()->m_ClShowEasterEggs == 1 && m_IsEasterDay); }

bool CGameClient::IsDemoPlaybackPaused() const { return Client()->State() == IClient::STATE_DEMOPLAYBACK && DemoPlayer()->BaseInfo()->m_Paused; }
float CGameClient::GetAnimationPlaybackSpeed() const
{
	if(IsWorldPaused() || IsDemoPlaybackPaused())
		return 0.0f;
	if(Client()->State() == IClient::STATE_DEMOPLAYBACK)
		return DemoPlayer()->BaseInfo()->m_Speed;
	return 1.0f;
}

enum
{
	STR_TEAM_GAME,
	STR_TEAM_RED,
	STR_TEAM_BLUE,
	STR_TEAM_SPECTATORS,
};

static int GetStrTeam(int Team, bool Teamplay)
{
	if(Teamplay)
	{
		if(Team == TEAM_RED)
			return STR_TEAM_RED;
		else if(Team == TEAM_BLUE)
			return STR_TEAM_BLUE;
	}
	else if(Team == 0)
		return STR_TEAM_GAME;

	return STR_TEAM_SPECTATORS;
}

void CGameClient::GetPlayerLabel(char *aBuf, int BufferSize, int ClientID, const char *ClientName)
{
	if(!Config()->m_ClShowsocial)
		str_format(aBuf, BufferSize, "%2d:", ClientID);
	else if(Config()->m_ClShowUserId)
		str_format(aBuf, BufferSize, "%2d: %s", ClientID, ClientName);
	else
		str_format(aBuf, BufferSize, "%s", ClientName);
}

enum
{
	DO_CHAT = 0,
	DO_BROADCAST,
	DO_SPECIAL,

	PARA_NONE = 0,
	PARA_I,
	PARA_II,
	PARA_III,
};

struct CGameMsg
{
	int m_Action;
	int m_ParaType;
	const char *m_pText;
};

static CGameMsg gs_GameMsgList[NUM_GAMEMSGS] = {
	{/*GAMEMSG_TEAM_SWAP*/ DO_CHAT, PARA_NONE, "Teams were swapped"}, // Localize("Teams were swapped")
	{/*GAMEMSG_SPEC_INVALID_ID*/ DO_CHAT, PARA_NONE, "Invalid spectator id used"}, //!
	{/*GAMEMSG_TEAM_SHUFFLE*/ DO_CHAT, PARA_NONE, "Teams were shuffled"}, // Localize("Teams were shuffled")
	{/*GAMEMSG_TEAM_BALANCE*/ DO_CHAT, PARA_NONE, "Teams have been balanced"}, // Localize("Teams have been balanced")
	{/*GAMEMSG_CTF_DROP*/ DO_SPECIAL, PARA_NONE, ""}, // special - play ctf drop sound
	{/*GAMEMSG_CTF_RETURN*/ DO_SPECIAL, PARA_NONE, ""}, // special - play ctf return sound

	{/*GAMEMSG_TEAM_ALL*/ DO_SPECIAL, PARA_I, ""}, // special - add team name
	{/*GAMEMSG_TEAM_BALANCE_VICTIM*/ DO_SPECIAL, PARA_I, ""}, // special - add team name
	{/*GAMEMSG_CTF_GRAB*/ DO_SPECIAL, PARA_I, ""}, // special - play ctf grab sound based on team

	{/*GAMEMSG_CTF_CAPTURE*/ DO_SPECIAL, PARA_III, ""}, // special - play ctf capture sound + capture chat message

	{/*GAMEMSG_GAME_PAUSED*/ DO_SPECIAL, PARA_I, ""}, // special - add player name

	{/*GAMEMSG_GAME_CANCELLED*/ DO_CHAT, PARA_NONE, "The game has been cancelled"}, // Localize("The game has been cancelled")
};

void CGameClient::OnConsoleInit()
{
	m_InitComplete = false;
	m_pEngine = Kernel()->RequestInterface<IEngine>();
	m_pClient = Kernel()->RequestInterface<IClient>();
	m_pTextRender = Kernel()->RequestInterface<ITextRender>();
	m_pSound = Kernel()->RequestInterface<ISound>();
	m_pInput = Kernel()->RequestInterface<IInput>();
	m_pConfig = Kernel()->RequestInterface<IConfigManager>()->Values();
	m_pConsole = Kernel()->RequestInterface<IConsole>();
	m_pStorage = Kernel()->RequestInterface<IStorage>();
	m_pDemoPlayer = Kernel()->RequestInterface<IDemoPlayer>();
	m_pDemoRecorder = Kernel()->RequestInterface<IDemoRecorder>();
	m_pServerBrowser = Kernel()->RequestInterface<IServerBrowser>();
	m_pFriends = Kernel()->RequestInterface<IFriends>();
	m_pBlacklist = Kernel()->RequestInterface<IBlacklist>();

	// setup pointers
	m_pBinds = &::gs_Binds;
	m_pBroadcast = &::gs_Broadcast;
	m_pGameConsole = &::gs_GameConsole;
	m_pParticles = &::gs_Particles;
	m_pMenus = &::gs_Menus;
	m_pSkins = &::gs_Skins;
	m_pCountryFlags = &::gs_CountryFlags;
	m_pChat = &::gs_Chat;
	m_pFlow = &::gs_Flow;
	m_pCamera = &::gs_Camera;
	m_pControls = &::gs_Controls;
	m_pEffects = &::gs_Effects;
	m_pSounds = &::gs_Sounds;
	m_pMotd = &::gs_Motd;
	m_pDamageind = &::gsDamageInd;
	m_pMapComponent = &::gs_MapComponent;
	m_pVoting = &::gs_Voting;
	m_pScoreboard = &::gs_Scoreboard;
	m_pItems = &::gs_Items;
	m_pStats = &::gs_Stats;
	m_pSteamFriends = &::gs_SteamFriends;

	// make a list of all the systems, make sure to add them in the corrent render order
	m_All.Add(m_pMapComponent); // owns the map resources and their lifetime
	m_All.Add(m_pSkins);
	m_All.Add(m_pCountryFlags);
	m_All.Add(m_pMapComponent->Images());
	m_All.Add(m_pEffects); // doesn't render anything, just updates effects
	m_All.Add(m_pParticles); // doesn't render anything, just updates all the particles
	m_All.Add(m_pMapComponent->Sounds());
	m_All.Add(m_pBinds);
	m_All.Add(&m_pBinds->m_SpecialBinds);
	m_All.Add(m_pControls);
	m_All.Add(m_pCamera);
	m_All.Add(m_pSounds);
	m_All.Add(m_pVoting);

	m_All.Add(m_pMapComponent->LayersBackground()); // first to render
	m_All.Add(&m_pParticles->m_RenderTrail);
	m_All.Add(m_pItems);
	m_All.Add(&gs_Tees);
	m_All.Add(m_pMapComponent->LayersForeground());
	m_All.Add(&m_pParticles->m_RenderExplosions);
	m_All.Add(&gs_NamePlates);
	m_All.Add(&m_pParticles->m_RenderGeneral);
	m_All.Add(m_pDamageind);
	m_All.Add(&gs_Hud);
	m_All.Add(&gs_Spectator);
	m_All.Add(&gs_Emoticon);
	m_All.Add(&gs_InfoMessages);
	m_All.Add(m_pChat);
	m_All.Add(&gs_Broadcast);
	m_All.Add(&gs_DebugHud);
	m_All.Add(&gs_Notifications);
	m_All.Add(&gs_Scoreboard);
	m_All.Add(m_pStats);
	m_All.Add(m_pMotd);
	m_All.Add(m_pSteamFriends);
	m_All.Add(m_pMenus);
	m_All.Add(&m_pMenus->m_Binder);
	m_All.Add(m_pGameConsole);

	// build the input stack
	m_Input.Add(&m_pMenus->m_Binder); // this will take over all input when we want to bind a key
	m_Input.Add(&m_pBinds->m_SpecialBinds);
	m_Input.Add(m_pGameConsole);
	m_Input.Add(m_pChat); // chat has higher prio due to tha you can quit it by pressing esc
	m_Input.Add(m_pMotd); // for pressing esc to remove it
	m_Input.Add(m_pMenus);
	m_Input.Add(&gs_Spectator);
	m_Input.Add(&gs_Emoticon);
	m_Input.Add(m_pControls);
	m_Input.Add(m_pBinds);

	// add the some console commands
	Console()->Register("team", "i[team]", CFGFLAG_CLIENT, ConTeam, this, "Switch team");
	Console()->Register("kill", "", CFGFLAG_CLIENT, ConKill, this, "Respawn");
	Console()->Register("ready_change", "", CFGFLAG_CLIENT, ConReadyChange, this, "Change ready state");
	Console()->Register("screenshot", "?s[name]", CFGFLAG_CLIENT, ConScreenshot, this, "Take a screenshot with an optional name");
	Console()->Register("demo_pause", "?i[paused]", CFGFLAG_CLIENT, ConDemoPause, this, "Pause, resume or set the demo playback state");
	Console()->Register("demo_speed", "?f[speed]", CFGFLAG_CLIENT, ConDemoSpeed, this, "Show or set the demo playback speed");
	Console()->Register("demo_goto", "?f[seconds]", CFGFLAG_CLIENT, ConDemoGoto, this, "Show the position or jump to an absolute or +/- time in the demo");
	Console()->Register("demo_info", "", CFGFLAG_CLIENT, ConDemoInfo, this, "Print information about the current demo");
	Console()->Register("demo_next_marker", "", CFGFLAG_CLIENT, ConDemoNextMarker, this, "Jump to the next demo timeline marker");
	Console()->Register("demo_prev_marker", "", CFGFLAG_CLIENT, ConDemoPrevMarker, this, "Jump to the previous demo timeline marker");
	Console()->Register("demo_markers", "", CFGFLAG_CLIENT, ConDemoMarkers, this, "List the demo timeline markers");
	Console()->Register("demo_goto_marker", "i[index]", CFGFLAG_CLIENT, ConDemoGotoMarker, this, "Jump to a demo timeline marker by number");
	Console()->Register("serverinfo", "", CFGFLAG_CLIENT, ConServerInfo, this, "Print information about the current server");
	Console()->Register("mapinfo", "", CFGFLAG_CLIENT, ConMapInfo, this, "Print information about the current map");
	Console()->Register("demo_spec", "?s[name|id|free]", CFGFLAG_CLIENT, ConDemoSpec, this, "Follow a player in a server demo");
	Console()->Register("map_stats", "", CFGFLAG_CLIENT, ConMapStats, this, "Print per-layer and per-entity statistics of the current map");
	Console()->Register("map_check", "", CFGFLAG_CLIENT, ConMapCheck, this, "Check the current map for common authoring problems");
	Console()->Register("players", "", CFGFLAG_CLIENT, ConPlayers, this, "List the players in the current game");

	Console()->Chain("add_friend", ConchainFriendUpdate, this);
	Console()->Chain("remove_friend", ConchainFriendUpdate, this);
	Console()->Chain("add_ignore", ConchainBlacklistUpdate, this);
	Console()->Chain("remove_ignore", ConchainBlacklistUpdate, this);
	Console()->Chain("cl_show_xmas_hats", ConchainXmasHatUpdate, this);
	Console()->Chain("player_color_body", ConchainSkinChange, this);
	Console()->Chain("player_color_marking", ConchainSkinChange, this);
	Console()->Chain("player_color_decoration", ConchainSkinChange, this);
	Console()->Chain("player_color_hands", ConchainSkinChange, this);
	Console()->Chain("player_color_feet", ConchainSkinChange, this);
	Console()->Chain("player_color_eyes", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_body", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_marking", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_decoration", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_hands", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_feet", ConchainSkinChange, this);
	Console()->Chain("player_use_custom_color_eyes", ConchainSkinChange, this);
	Console()->Chain("player_skin", ConchainSkinChange, this);
	Console()->Chain("player_skin_body", ConchainSkinChange, this);
	Console()->Chain("player_skin_marking", ConchainSkinChange, this);
	Console()->Chain("player_skin_decoration", ConchainSkinChange, this);
	Console()->Chain("player_skin_hands", ConchainSkinChange, this);
	Console()->Chain("player_skin_feet", ConchainSkinChange, this);
	Console()->Chain("player_skin_eyes", ConchainSkinChange, this);

	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->m_pClient = this;

	// let all the other components register their console commands
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnConsoleInit();

	//
	m_SuppressEvents = false;
}

void CGameClient::OnInit()
{
	m_pGraphics = Kernel()->RequestInterface<IGraphics>();

	// propagate pointers
	m_UI.Init(Kernel());
	m_RenderTools.Init(Config(), Graphics());

	int64 Start = time_get();

	// Render load screen at 0% to get graphics sooner.
	// Swap again to minimize initial flashing color.
	m_pMenus->InitLoading(1);
	m_pMenus->RenderLoading();
	m_pGraphics->Swap();

	// setup item sizes
	for(int i = 0; i < NUM_NETOBJTYPES; i++)
		Client()->SnapSetStaticsize(i, m_NetObjHandler.GetObjSize(i));

	// determine total work for loading all components
	int TotalWorkAmount = g_pData->m_NumImages + 4 + 1 + 1; // +4=load init, +1=font, +1=localization
	for(int i = m_All.m_Num - 1; i >= 0; --i)
		TotalWorkAmount += m_All.m_apComponents[i]->GetInitAmount();

	m_pMenus->InitLoading(TotalWorkAmount);
	m_pMenus->RenderLoading(4);

	// load local fonts first, then fetch the index's downloads
	m_pTextRender->LoadFontsAsync(Storage(), Console());
	m_pTextRender->SetFontLanguageVariant(Config()->m_ClLanguagefile);
	m_pMenus->RenderLoading(1);

	// Wait on the loading screen until the fonts are there, pumping frames so the
	// window stays responsive and shows progress. A failed download only costs
	// this one startup; the next run retries.
	if(m_pTextRender->FontsPending())
	{
		const int64 DownloadStart = time_get();
		const double Freq = (double) time_freq();
		// generous for the CJK font on a slow line; the request's own timeout is the hard stop
		const double Budget = 300.0;

		while(m_pTextRender->FontsPending())
		{
			const double Elapsed = (double) (time_get() - DownloadStart) / Freq;
			if(Elapsed > Budget)
			{
				Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "fontdownload",
					"font download budget exhausted, continuing without it");
				break;
			}

			m_pTextRender->PollFontDownloads(Storage(), Console());

			m_pMenus->RenderLoadingProgress(m_pTextRender->FontDownloadProgress(), "Downloading...");

			// RenderLoadingProgress swaps a frame per iteration; just do not spin at full speed
			thread_sleep(5);
		}

		m_pTextRender->FinishFontDownloads(Storage(), Console());
	}

	// set the language
	g_Localization.Load(Config()->m_ClLanguagefile, Storage(), Console(), false);
	m_pMenus->RenderLoading(1);

	// init all components
	for(int i = m_All.m_Num - 1; i >= 0; --i)
		m_All.m_apComponents[i]->OnInit(); // this will call RenderLoading again

	// load textures
	for(int i = 0; i < g_pData->m_NumImages; i++)
	{
		g_pData->m_aImages[i].m_Id = Graphics()->LoadTexture(g_pData->m_aImages[i].m_pFilename, IStorage::TYPE_ALL, CImageInfo::FORMAT_AUTO, g_pData->m_aImages[i].m_Flag ? IGraphics::TEXLOAD_NOMIPMAPS : 0);
		m_pMenus->RenderLoading(1);
	}

	OnReset();

	m_ServerMode = SERVERMODE_PURE;

	m_IsXmasDay = time_isxmasday();
	m_IsEasterDay = time_iseasterday();
	m_pMenus->RenderLoading();
	m_InitComplete = true;

	int64 End = time_get();
	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "initialisation finished after %.2fms", ((End - Start) * 1000) / (float) time_freq());
	Console()->Print(IConsole::OUTPUT_LEVEL_DEBUG, "gameclient", aBuf);
}

void CGameClient::OnUpdate()
{
	// handle mouse and joystick movement, prefer mouse movement
	float x = 0.0f, y = 0.0f;
	int CursorType = Input()->CursorRelative(&x, &y);
	if(CursorType != IInput::CURSOR_NONE)
	{
		for(int h = 0; h < m_Input.m_Num; h++)
		{
			if(m_Input.m_apComponents[h]->OnCursorMove(x, y, CursorType))
				break;
		}
	}

	// handle key presses
	for(int i = 0; i < Input()->NumEvents(); i++)
	{
		IInput::CEvent e = Input()->GetEvent(i);
		if(!Input()->IsEventValid(&e))
			continue;

		for(int h = 0; h < m_Input.m_Num; h++)
		{
			if(m_Input.m_apComponents[h]->OnInput(e))
				break;
		}
	}
}

int CGameClient::OnSnapInput(int *pData)
{
	return m_pControls->SnapInput(pData);
}

void CGameClient::OnConnected()
{
	m_Layers.Init(Kernel());
	m_Collision.Init(Layers());

	for(int i = 0; i < m_All.m_Num; i++)
	{
		m_All.m_apComponents[i]->OnMapLoad();
		m_All.m_apComponents[i]->OnReset();
	}

	m_ServerMode = SERVERMODE_PURE;

	// send the inital info
	SendStartInfo();
}

void CGameClient::OnMapChangeBegin()
{
	// free the slot the new map will be loaded into
	m_pMapComponent->EndGameMapFade();
}

void CGameClient::OnMapActivated(bool NoFade, vec2 ViewPosOffset)
{
	// rebuild the map but keep the session: no reset, no start info, no state change

	// old view position mapping for the transition
	m_MapViewPosOffset = ViewPosOffset;

	// adopt the old layers before Init replaces them
	m_pMapComponent->BeginGameMapFade(m_Layers, NoFade);

	m_Layers.Init(Kernel());
	m_Collision.Init(Layers());

	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnMapLoad();

	// build the new map's tiles before the switch
	m_pMapComponent->PrepareGameMap();

	m_NewWorldPending = true;

	m_ServerMode = SERVERMODE_PURE;
}

void CGameClient::OnReset()
{
	m_NewWorldPending = false;
	m_MapViewPosOffset = vec2(0.0f, 0.0f);

	if(Client()->State() < IClient::STATE_ONLINE)
	{
		// clear out the invalid pointers
		m_LastNewPredictedTick = -1;
		mem_zero(&m_Snap, sizeof(m_Snap));
		m_aTeeIDs.clear_size();
		m_aKnownTeeIDs.clear_size();

		// Free the sparse TeeID storage and start over with real clients only.
		m_aClients.clear();
		for(int ClientID = 0; ClientID < MAX_CLIENTS; ClientID++)
			m_aClients[ClientID].Reset(this, ClientID);
		m_aCharacters.clear();
		m_apTeeInfos.clear();
		m_aTunings.clear();
		m_aInfoByScore.clear();
	}

	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnReset();

	if(Client()->State() < IClient::STATE_ONLINE)
	{
		m_LocalClientID = -1;
		m_TeamCooldownTick = 0;
		m_TeamChangeTime = 0.0f;
		m_LastSkinChangeTime = Client()->LocalTime();
		m_IdentityState = -1;
		mem_zero(&m_GameInfo, sizeof(m_GameInfo));
		m_DemoSpecMode = SPEC_FREEVIEW;
		m_DemoSpecID = -1;
		m_Tuning = CTuningParams();
		m_LastGameStartTick = -1;
		m_LastFlagCarrierRed = FLAG_MISSING;
		m_LastFlagCarrierBlue = FLAG_MISSING;
	}
}

void CGameClient::OnSoundLoaded()
{
	for(int i = 0; i < m_All.m_Num; i++)
	{
		m_All.m_apComponents[i]->OnSoundLoaded();
	}
}

void CGameClient::UpdatePositions()
{
	// `m_LocalCharacterPos` is used for many things besides rendering the
	// player (e.g. camera position, mouse input), which is why we set it here.
	if(m_Snap.m_pLocalCharacter && m_Snap.m_pLocalPrevCharacter)
	{
		m_LocalCharacterPos = GetCharPos(m_LocalClientID, ShouldUsePredicted());
	}

	// spectator position
	if(m_Snap.m_SpecInfo.m_Active)
	{
		if(Client()->State() == IClient::STATE_DEMOPLAYBACK &&
			DemoPlayer()->GetDemoType() == IDemoPlayer::DEMOTYPE_SERVER &&
			m_Snap.m_SpecInfo.m_SpectatorID != -1)
		{
			m_Snap.m_SpecInfo.m_Position = GetCharPos(m_Snap.m_SpecInfo.m_SpectatorID);
			m_LocalCharacterPos = m_Snap.m_SpecInfo.m_Position;
			m_Snap.m_SpecInfo.m_UsePosition = true;
		}
		else if(
			m_Snap.m_pSpectatorInfo &&
			(Client()->State() == IClient::STATE_DEMOPLAYBACK ||
				m_Snap.m_SpecInfo.m_SpecMode != SPEC_FREEVIEW ||
				(m_Snap.m_pLocalInfo &&
					(m_Snap.m_pLocalInfo->m_Flag & TEEFLAG_DEAD) &&
					m_Snap.m_SpecInfo.m_SpecMode != SPEC_FREEVIEW)))
		{
			if(m_Snap.m_pPrevSpectatorInfo)
				m_Snap.m_SpecInfo.m_Position = mix(
					vec2(
						m_Snap.m_pPrevSpectatorInfo->m_X,
						m_Snap.m_pPrevSpectatorInfo->m_Y),
					vec2(
						m_Snap.m_pSpectatorInfo->m_X,
						m_Snap.m_pSpectatorInfo->m_Y),
					Client()->IntraGameTick());
			else
				m_Snap.m_SpecInfo.m_Position = vec2(
					m_Snap.m_pSpectatorInfo->m_X,
					m_Snap.m_pSpectatorInfo->m_Y);

			m_LocalCharacterPos = m_Snap.m_SpecInfo.m_Position;
			m_Snap.m_SpecInfo.m_UsePosition = true;
		}
	}
}

void CGameClient::EvolveCharacter(int TeeID, CNetObj_Character *pCharacter, int Tick)
{
	CWorldCore TempWorld;
	TempWorld.m_Tuning = *GetTuning(TeeID);
	CCharacterCore TempCore;
	mem_zero(&TempCore, sizeof(TempCore));
	TempCore.Init(&TempWorld, Collision());
	TempCore.Read(pCharacter);

	while(pCharacter->m_Tick < Tick)
	{
		pCharacter->m_Tick++;
		TempCore.Tick(false);
		TempCore.Move();
		TempCore.Quantize();
	}

	TempCore.Write(pCharacter);
}

void CGameClient::ScreenshotCallback(void *pUser, const char *pPath)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUser);
	if(!pPath)
	{
		pClient->UI()->DoToast(Localize("Screenshot failed"), CUI::TOAST_WARNING);
		return;
	}

	pClient->CopyScreenshot(pPath);
}

void CGameClient::StartRendering()
{
	if(Config()->m_GfxClear)
	{
		if(m_pMenus->IsBackgroundNeeded())
			Graphics()->Clear(0.45f, 0.45f, 0.45f);
		else
			Graphics()->Clear(1.0f, 1.0f, 0.0f);
	}
	else if(m_pMenus->IsBackgroundNeeded())
	{
		// render background color
		const float ScreenHeight = 300.0f * Graphics()->ScreenUIScale();
		const float ScreenWidth = ScreenHeight * Graphics()->ScreenAspect();
		const vec4 Bottom(0.45f, 0.45f, 0.45f, 1.0f);
		const vec4 Top(0.45f, 0.45f, 0.45f, 1.0f);
		Graphics()->MapScreen(0, 0, ScreenWidth, ScreenHeight);
		Graphics()->TextureClear();
		Graphics()->QuadsBegin();
		Graphics()->SetColor4(Top, Top, Bottom, Bottom);
		IGraphics::CQuadItem QuadItem(0, 0, ScreenWidth, ScreenHeight);
		Graphics()->SingleQuadDrawTL(&QuadItem);
		Graphics()->QuadsEnd();
	}
}

void CGameClient::OnRender()
{
	CUIElementBase::Init(UI()); // update static pointer to this UI instance

	// update the local character and spectate position
	UpdatePositions();

	StartRendering();

	// render all systems
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnRender();

	RenderDemoTimeline();

	// clear all events/input for this frame
	Input()->Clear();

	CLineInput::RenderCandidates();
}

void CGameClient::OnRelease()
{
	// release all systems
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnRelease();
}

void CGameClient::OnMessage(int MsgId, CUnpacker *pUnpacker)
{
	Client()->RecordGameMessage(true);

	// special messages
	if(MsgId == NETMSGTYPE_SV_VOTEOPTIONLISTADD)
	{
		int NumOptions = pUnpacker->GetInt();
		for(int i = 0; i < NumOptions; i++)
		{
			const char *pDescription = pUnpacker->GetString(CUnpacker::SANITIZE_CC);
			if(pUnpacker->Error())
				return;

			m_pVoting->AddOption(pDescription);
		}
	}
	else if(MsgId == NETMSGTYPE_SV_GAMEMSG)
	{
		int GameMsgID = pUnpacker->GetInt();

		// check for valid gamemsgid
		if(GameMsgID < 0 || GameMsgID >= NUM_GAMEMSGS)
			return;

		int aParaI[3] = {0, 0, 0};
		int NumParaI = 0;

		// get paras
		switch(gs_GameMsgList[GameMsgID].m_ParaType)
		{
			case PARA_I: NumParaI = 1; break;
			case PARA_II: NumParaI = 2; break;
			case PARA_III: NumParaI = 3; break;
		}
		for(int i = 0; i < NumParaI; i++)
		{
			aParaI[i] = pUnpacker->GetInt();
		}

		// check for unpacking errors
		if(pUnpacker->Error())
			return;

		// handle special messages
		char aBuf[256];
		bool TeamPlay = m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS;
		if(gs_GameMsgList[GameMsgID].m_Action == DO_SPECIAL)
		{
			switch(GameMsgID)
			{
				case GAMEMSG_CTF_DROP:
					m_pSounds->Enqueue(CSounds::CHN_GLOBAL, SOUND_CTF_DROP);
					break;
				case GAMEMSG_CTF_RETURN:
					m_pSounds->Enqueue(CSounds::CHN_GLOBAL, SOUND_CTF_RETURN);
					break;
				case GAMEMSG_TEAM_ALL:
				{
					const char *pMsg = "";
					switch(GetStrTeam(aParaI[0], TeamPlay))
					{
						case STR_TEAM_GAME: pMsg = Localize("All players were moved to the game"); break;
						case STR_TEAM_RED: pMsg = Localize("All players were moved to the red team"); break;
						case STR_TEAM_BLUE: pMsg = Localize("All players were moved to the blue team"); break;
						case STR_TEAM_SPECTATORS: pMsg = Localize("All players were moved to the spectators"); break;
					}
					m_pBroadcast->DoClientBroadcast(pMsg);
				}
				break;
				case GAMEMSG_TEAM_BALANCE_VICTIM:
				{
					const char *pMsg = "";
					switch(GetStrTeam(aParaI[0], TeamPlay))
					{
						case STR_TEAM_RED: pMsg = Localize("You were moved to the red team due to team balancing"); break;
						case STR_TEAM_BLUE: pMsg = Localize("You were moved to the blue team due to team balancing"); break;
					}
					m_pBroadcast->DoClientBroadcast(pMsg);
				}
				break;
				case GAMEMSG_CTF_GRAB:
					if(m_LocalClientID != -1 && (m_aClients[m_LocalClientID].m_Team != aParaI[0] || (m_Snap.m_SpecInfo.m_Active &&
																((m_Snap.m_SpecInfo.m_SpectatorID != -1 && m_aClients[m_Snap.m_SpecInfo.m_SpectatorID].m_Team != aParaI[0]) ||
																	(m_Snap.m_SpecInfo.m_SpecMode == SPEC_FLAGRED && aParaI[0] != TEAM_RED) ||
																	(m_Snap.m_SpecInfo.m_SpecMode == SPEC_FLAGBLUE && aParaI[0] != TEAM_BLUE)))))
						m_pSounds->Enqueue(CSounds::CHN_GLOBAL, SOUND_CTF_GRAB_PL);
					else
						m_pSounds->Enqueue(CSounds::CHN_GLOBAL, SOUND_CTF_GRAB_EN);
					break;
				case GAMEMSG_GAME_PAUSED:
				{
					int ClientID = clamp(aParaI[0], 0, MAX_CLIENTS - 1);
					char aLabel[64];
					GetPlayerLabel(aLabel, sizeof(aLabel), ClientID, m_aClients[ClientID].m_aName);
					str_format(aBuf, sizeof(aBuf), Localize("'%s' initiated a pause"), aLabel);
					m_pChat->AddLine(aBuf);
				}
				break;
				case GAMEMSG_CTF_CAPTURE:
					m_pSounds->Enqueue(CSounds::CHN_GLOBAL, SOUND_CTF_CAPTURE);
					int ClientID = clamp(aParaI[1], 0, MAX_CLIENTS - 1);
					m_pStats->OnFlagCapture(ClientID);
					char aLabel[64];
					GetPlayerLabel(aLabel, sizeof(aLabel), ClientID, m_aClients[ClientID].m_aName);

					float Time = aParaI[2] / (float) Client()->GameTickSpeed();
					if(Time <= 60)
					{
						if(aParaI[0])
						{
							str_format(aBuf, sizeof(aBuf), Localize("The blue flag was captured by '%s' (%.2f seconds)"), aLabel, Time);
						}
						else
						{
							str_format(aBuf, sizeof(aBuf), Localize("The red flag was captured by '%s' (%.2f seconds)"), aLabel, Time);
						}
					}
					else
					{
						if(aParaI[0])
						{
							str_format(aBuf, sizeof(aBuf), Localize("The blue flag was captured by '%s'"), aLabel);
						}
						else
						{
							str_format(aBuf, sizeof(aBuf), Localize("The red flag was captured by '%s'"), aLabel);
						}
					}
					m_pChat->AddLine(aBuf);
			}
			return;
		}

		// build message
		const char *pText = "";
		if(NumParaI == 0)
		{
			pText = Localize(gs_GameMsgList[GameMsgID].m_pText);
		}

		// handle message
		switch(gs_GameMsgList[GameMsgID].m_Action)
		{
			case DO_CHAT:
				m_pChat->AddLine(pText);
				break;
			case DO_BROADCAST:
				m_pBroadcast->DoClientBroadcast(pText);
				break;
		}
	}

	void *pRawMsg = m_NetObjHandler.SecureUnpackMsg(MsgId, pUnpacker);
	if(!pRawMsg)
	{
		char aBuf[256];
		str_format(aBuf, sizeof(aBuf), "dropped weird message '%s' (%d), failed on '%s'", m_NetObjHandler.GetMsgName(MsgId), MsgId, m_NetObjHandler.FailedMsgOn());
		Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "client", aBuf);
		return;
	}

	// TODO: this should be done smarter
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnMessage(MsgId, pRawMsg);

	if(MsgId == NETMSGTYPE_SV_CLIENTENTER)
	{
		CNetMsg_Sv_ClientEnter *pMsg = (CNetMsg_Sv_ClientEnter *) pRawMsg;
		const int ClientID = pMsg->m_ClientID;
		CClientData *pClient = &m_aClients[ClientID];

		pClient->m_Active = true;

		// Only the join announcement lives here: friend/ignore state is derived
		// from the identity, which only TeeInfo carries, and Sv_ClientEnter is
		// not guaranteed to arrive (e.g. a 0.7 demo without De_ClientEnter).
		if(m_LocalClientID != -1 && ClientID != m_LocalClientID)
			DoEnterMessage(pClient->m_aName, ClientID, pClient->m_Team);

		m_pStats->OnPlayerEnter(ClientID);
	}
	else if(MsgId == NETMSGTYPE_SV_CLIENTDROP)
	{
		CNetMsg_Sv_ClientDrop *pMsg = (CNetMsg_Sv_ClientDrop *) pRawMsg;

		// Sv_ClientDrop is limited to real clients by the protocol, so it can
		// never address a bot TeeID.
		if(m_LocalClientID == pMsg->m_ClientID || !m_aClients[pMsg->m_ClientID].m_Active)
		{
			if(Config()->m_Debug)
				Console()->Print(IConsole::OUTPUT_LEVEL_ADDINFO, "client", "invalid clientdrop");
			return;
		}

		DoLeaveMessage(m_aClients[pMsg->m_ClientID].m_aName, pMsg->m_ClientID, pMsg->m_pReason);

		m_GameInfo.m_NumPlayers--;
		// calculate team-balance
		if(m_aClients[pMsg->m_ClientID].m_Team != TEAM_SPECTATORS)
			m_GameInfo.m_aTeamSize[m_aClients[pMsg->m_ClientID].m_Team]--;

		m_aClients[pMsg->m_ClientID].Reset(this, pMsg->m_ClientID);
		m_pStats->OnPlayerLeave(pMsg->m_ClientID);
	}
	else if(MsgId == NETMSGTYPE_SV_GAMEINFO)
	{
		CNetMsg_Sv_GameInfo *pMsg = (CNetMsg_Sv_GameInfo *) pRawMsg;
		m_GameInfo.m_GameFlags = pMsg->m_GameFlags;
		m_GameInfo.m_ScoreLimit = pMsg->m_ScoreLimit;
		m_GameInfo.m_TimeLimit = pMsg->m_TimeLimit;
		m_GameInfo.m_MatchNum = pMsg->m_MatchNum;
		m_GameInfo.m_MatchCurrent = pMsg->m_MatchCurrent;
	}
	else if(MsgId == NETMSGTYPE_SV_SERVERSETTINGS && Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		CNetMsg_Sv_ServerSettings *pMsg = (CNetMsg_Sv_ServerSettings *) pRawMsg;

		if(!m_ServerSettings.m_TeamLock && pMsg->m_TeamLock)
			m_pChat->AddLine(Localize("Teams were locked"));
		else if(m_ServerSettings.m_TeamLock && !pMsg->m_TeamLock)
			m_pChat->AddLine(Localize("Teams were unlocked"));

		m_ServerSettings.m_KickVote = pMsg->m_KickVote;
		m_ServerSettings.m_KickMin = pMsg->m_KickMin;
		m_ServerSettings.m_SpecVote = pMsg->m_SpecVote;
		m_ServerSettings.m_TeamLock = pMsg->m_TeamLock;
		m_ServerSettings.m_TeamBalance = pMsg->m_TeamBalance;
		m_ServerSettings.m_PlayerSlots = pMsg->m_PlayerSlots;
		m_ServerSettings.m_AllowSpecVoting = pMsg->m_AllowSpecVoting;
	}
	else if(MsgId == NETMSGTYPE_SV_TEAM)
	{
		CNetMsg_Sv_Team *pMsg = (CNetMsg_Sv_Team *) pRawMsg;

		CClientData *pClient = GetClientData(pMsg->m_ClientID);
		if(!pClient)
			return;

		if(Client()->State() != IClient::STATE_DEMOPLAYBACK)
		{
			// calculate team-balance; only real clients are counted, since the
			// player counts are computed from the m_apTeeInfos identity cache
			const bool RealClient = pMsg->m_ClientID < MAX_CLIENTS;
			if(RealClient && pClient->m_Team != TEAM_SPECTATORS)
				m_GameInfo.m_aTeamSize[pClient->m_Team]--;
			pClient->m_Team = pMsg->m_Team;
			if(RealClient && pClient->m_Team != TEAM_SPECTATORS)
				m_GameInfo.m_aTeamSize[pClient->m_Team]++;

			pClient->UpdateRenderInfo(this, pMsg->m_ClientID, false);

			if(pMsg->m_ClientID == m_LocalClientID)
			{
				m_TeamCooldownTick = pMsg->m_CooldownTick;
				m_TeamChangeTime = Client()->LocalTime();
			}
		}

		if(pMsg->m_Silent == 0)
		{
			DoTeamChangeMessage(pClient->m_aName, pMsg->m_ClientID, pMsg->m_Team);
		}
	}
	else if(MsgId == NETMSGTYPE_SV_READYTOENTER)
	{
		Client()->EnterGame();
	}
	else if(MsgId == NETMSGTYPE_SV_EMOTICON)
	{
		CNetMsg_Sv_Emoticon *pMsg = (CNetMsg_Sv_Emoticon *) pRawMsg;

		CClientData *pClient = GetClientData(pMsg->m_ClientID);
		if(pClient)
		{
			pClient->m_Emoticon = pMsg->m_Emoticon;
			pClient->m_EmoticonStart = Client()->GameTick();
		}
	}
}

void CGameClient::OnStateChange(int NewState, int OldState)
{
	// reset everything when not already connected (to keep gathered stuff)
	if(NewState < IClient::STATE_ONLINE)
		OnReset();

	// then change the state
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnStateChange(NewState, OldState);
}

void CGameClient::OnMapUnload()
{
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnMapUnload();
}

void CGameClient::OnShutdown()
{
	for(int i = 0; i < m_All.m_Num; i++)
		m_All.m_apComponents[i]->OnShutdown();
}
void CGameClient::OnEnterGame() {}

void CGameClient::OnGameOver()
{
	if(Client()->State() != IClient::STATE_DEMOPLAYBACK)
		Client()->AutoScreenshot_Start();
}

void CGameClient::OnStartGame()
{
	if(Client()->State() != IClient::STATE_DEMOPLAYBACK)
		Client()->DemoRecorder_HandleAutoStart();
}

void CGameClient::OnRconLine(const char *pLine)
{
	m_pGameConsole->PrintLine(CGameConsole::CONSOLETYPE_REMOTE, pLine);
}

void CGameClient::ProcessEvents()
{
	if(m_SuppressEvents)
		return;

	int SnapType = IClient::SNAP_CURRENT;
	int Num = Client()->SnapNumItems(SnapType);
	for(int Index = 0; Index < Num; Index++)
	{
		IClient::CSnapItem Item;
		const void *pData = Client()->SnapGetItem(SnapType, Index, &Item);

		if(Item.m_Type == NETEVENTTYPE_DAMAGE)
		{
			CNetEvent_Damage *pEvent = (CNetEvent_Damage *) pData;
			m_pEffects->DamageIndicator(vec2(pEvent->m_X, pEvent->m_Y), pEvent->m_HealthAmount + pEvent->m_ArmorAmount, pEvent->m_Angle / 256.0f, pEvent->m_ClientID);
		}
		else if(Item.m_Type == NETEVENTTYPE_EXPLOSION)
		{
			CNetEvent_Explosion *pEvent = (CNetEvent_Explosion *) pData;
			m_pEffects->Explosion(vec2(pEvent->m_X, pEvent->m_Y));
		}
		else if(Item.m_Type == NETEVENTTYPE_HAMMERHIT)
		{
			CNetEvent_HammerHit *pEvent = (CNetEvent_HammerHit *) pData;
			m_pEffects->HammerHit(vec2(pEvent->m_X, pEvent->m_Y));
		}
		else if(Item.m_Type == NETEVENTTYPE_SPAWN)
		{
			CNetEvent_Spawn *pEvent = (CNetEvent_Spawn *) pData;
			m_pEffects->PlayerSpawn(vec2(pEvent->m_X, pEvent->m_Y));
		}
		else if(Item.m_Type == NETEVENTTYPE_DEATH)
		{
			CNetEvent_Death *pEvent = (CNetEvent_Death *) pData;
			m_pEffects->PlayerDeath(vec2(pEvent->m_X, pEvent->m_Y), pEvent->m_ClientID);
		}
		else if(Item.m_Type == NETEVENTTYPE_SOUNDWORLD)
		{
			CNetEvent_SoundWorld *pEvent = (CNetEvent_SoundWorld *) pData;
			m_pSounds->PlayAt(CSounds::CHN_WORLD, pEvent->m_SoundID, 1.0f, vec2(pEvent->m_X, pEvent->m_Y));
		}
		else if(Item.m_Type == NETEVENTTYPE_SOUNDGLOBAL)
		{
			CNetEvent_SoundGlobal *pEvent = (CNetEvent_SoundGlobal *) pData;
			m_pSounds->Enqueue(CSounds::CHN_GLOBAL, pEvent->m_SoundID);
		}
	}
}

void CGameClient::ProcessTriggeredEvents(int Events, vec2 Pos)
{
	if(m_SuppressEvents)
		return;

	if(Events & COREEVENTFLAG_GROUND_JUMP)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_PLAYER_JUMP, 1.0f, Pos);
	if(Events & COREEVENTFLAG_AIR_JUMP)
		m_pEffects->AirJump(Pos);
	if(Events & COREEVENTFLAG_HOOK_ATTACH_PLAYER)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_HOOK_ATTACH_PLAYER, 1.0f, Pos);
	if(Events & COREEVENTFLAG_HOOK_ATTACH_GROUND)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_HOOK_ATTACH_GROUND, 1.0f, Pos);
	if(Events & COREEVENTFLAG_HOOK_HIT_NOHOOK)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_HOOK_NOATTACH, 1.0f, Pos);
	/*if(Events&COREEVENTFLAG_HOOK_LAUNCH)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_HOOK_LOOP, 1.0f, Pos);
	if(Events&COREEVENTFLAG_HOOK_RETRACT)
		m_pSounds->PlayAt(CSounds::CHN_WORLD, SOUND_PLAYER_JUMP, 1.0f, Pos);*/
}

void CGameClient::OnNewSnapshot()
{
	// the first snapshot of a new world: no interpolation from the old one
	const bool NewWorld = m_NewWorldPending;
	m_NewWorldPending = false;

	// clear out the invalid pointers
	mem_zero(&m_Snap, sizeof(m_Snap));

	// Tee identities persist across snapshots (they carry render info such as
	// the bot colour), so they are marked inactive and whatever the snapshot
	// does not refresh is dropped below. Character state, TeeInfo pointers and
	// the id list are rebuilt from scratch; clear_size keeps their parts.
	//
	// Real clients and bots are visited the same way, through the ids that had
	// an identity as this snapshot started: being in the snapshot is what makes
	// a tee active, and only a TeeInfo can put it there. Nothing is inferred
	// from an id being below MAX_CLIENTS, which a bot's display id is not
	// guaranteed to be either way.
	for(int i = 0; i < m_aKnownTeeIDs.size(); i++)
	{
		CClientData *pClient = GetClientData(m_aKnownTeeIDs[i]);
		if(pClient)
			pClient->m_Active = false;
	}

	m_aCharacters.clear_size();
	m_apTeeInfos.clear_size();
	m_aTunings.clear_size();
	m_aInfoByScore.clear_size();
	m_aTeeIDs.clear_size();

	// secure snapshot
	{
		int Num = Client()->SnapNumItems(IClient::SNAP_CURRENT);
		for(int Index = 0; Index < Num; Index++)
		{
			IClient::CSnapItem Item;
			const void *pData = Client()->SnapGetItem(IClient::SNAP_CURRENT, Index, &Item);
			if(Item.m_Type < CSnapshot::OFFSET_UUID_TYPE && m_NetObjHandler.ValidateObj(Item.m_Type, pData, Item.m_DataSize) != 0)
			{
				if(Config()->m_Debug)
				{
					char aBuf[256];
					str_format(aBuf, sizeof(aBuf), "invalidated index=%d type=%d (%s) size=%d id=%d", Index, Item.m_Type, m_NetObjHandler.GetObjName(Item.m_Type), Item.m_DataSize, Item.m_ID);
					Console()->Print(IConsole::OUTPUT_LEVEL_DEBUG, "game", aBuf);
				}
				Client()->SnapInvalidateItem(IClient::SNAP_CURRENT, Index);
			}
		}
	}

	ProcessEvents();

#ifdef CONF_DEBUG
	if(Config()->m_DbgStress)
	{
		if((Client()->GameTick() % 100) == 0)
		{
			char aMessage[64];
			int MsgLen = random_int() % (sizeof(aMessage) - 1);
			for(int i = 0; i < MsgLen; i++)
				aMessage[i] = 'a' + (random_int() % ('z' - 'a'));
			aMessage[MsgLen] = 0;

			CNetMsg_Cl_Say Msg;
			Msg.m_Mode = random_int() & 1;
			Msg.m_Target = -1;
			Msg.m_pMessage = aMessage;
			Client()->SendPackMsg(&Msg, MSGFLAG_VITAL);
		}
	}
#endif

	CTuningParams StandardTuning;

	// go trough all the items in the snapshot and gather the info we want
	{
		int Num = Client()->SnapNumItems(IClient::SNAP_CURRENT);
		for(int i = 0; i < Num; i++)
		{
			IClient::CSnapItem Item;
			const void *pData = Client()->SnapGetItem(IClient::SNAP_CURRENT, i, &Item);

			// network items
			if(Item.m_Type == NETOBJTYPE_TEEINFO)
			{
				const CNetObj_TeeInfo *pInfo = (const CNetObj_TeeInfo *) pData;
				const int TeeInfoID = Item.m_ID;
				if(TeeInfoID >= 0 && TeeInfoID < MAX_TEES)
				{
					// A TeeInfo is what makes a tee exist, real client or bot
					// alike; the sparse container only cares that the id is
					// within MAX_TEES.
					CClientData *pClient = GetOrCreateClientData(TeeInfoID);
					if(!pClient)
						continue;

					m_apTeeInfos[TeeInfoID] = pInfo;
					// Registered for every tee, so the passes that run before
					// and after the next snapshot see the same set of ids.
					m_aTeeIDs.add(TeeInfoID);

					// Tees hidden in the board are skipped: the scoreboard and
					// the HUD top-score display both walk this list.
					if(!(pInfo->m_Flag & TEEFLAG_HIDDEN_IN_BOARD))
					{
						CPlayerInfoItem Info;
						Info.m_pTeeInfo = pInfo;
						Info.m_ClientID = TeeInfoID;
						m_aInfoByScore.add(Info);
					}

					// A TeeInfo in the snapshot is what makes a player exist.
					// Sv_ClientEnter is only a hint and may never arrive (e.g. a
					// 0.7 demo joined mid-game), so it must not gate identity.
					pClient->m_Active = true;
					pClient->m_TeeInfoID = TeeInfoID;

					// identity is refreshed from every snapshot, since TeeInfo is
					// the only source for name/clan/country/team/skins now.
					// The snapshot fields are raw content without a terminator,
					// so they are copied into the larger local buffers, which
					// str_copy terminates.
					str_copy(pClient->m_aName, pInfo->m_aName, sizeof(pClient->m_aName));
					str_copy(pClient->m_aClan, pInfo->m_aClan, sizeof(pClient->m_aClan));
					pClient->m_Country = pInfo->m_LatencyAndCountry & 0xffff;
					if(pClient->m_Country == 0xffff)
						pClient->m_Country = -1;
					pClient->m_Team = pInfo->m_Team;
					for(int p = 0; p < NUM_SKINPARTS; p++)
					{
						str_copy(pClient->m_aaSkinPartNames[p], pInfo->m_aaSkinPartNames[p], sizeof(pClient->m_aaSkinPartNames[p]));
						pClient->m_aUseCustomColors[p] = pInfo->m_aUseCustomColors[p];
						pClient->m_aSkinPartColors[p] = pInfo->m_aSkinPartColors[p];
					}

					// the server marks only our own TeeInfo with TEEFLAG_LOCAL;
					// a bot can never be the local client
					if(TeeInfoID < MAX_CLIENTS && pInfo->m_Flag & TEEFLAG_LOCAL)
					{
						if(m_LocalClientID != TeeInfoID)
							m_TeamChangeTime = Client()->LocalTime();
						m_LocalClientID = TeeInfoID;
					}

					// friend and ignore state are derived from the identity, so they
					// are refreshed from TeeInfo (always present) rather than from
					// the optional Sv_ClientEnter message
					const bool WasIgnored = pClient->m_ChatIgnore;
					pClient->m_Friend = Friends()->IsFriend(pClient->m_aName, pClient->m_aClan, true);
					pClient->m_ChatIgnore = Blacklist()->IsIgnored(pClient->m_aName, pClient->m_aClan, true);
					if(pClient->m_ChatIgnore && !WasIgnored)
					{
						char aBuf[128];
						char aLabel[64];
						GetPlayerLabel(aLabel, sizeof(aLabel), TeeInfoID, pClient->m_aName);
						str_format(aBuf, sizeof(aBuf), Localize("%s is muted by you"), aLabel);
						m_pChat->AddLine(aBuf, CChat::CLIENT_MSG);
					}

					pClient->UpdateRenderInfo(this, TeeInfoID, true);

					if(m_LocalClientID == TeeInfoID)
					{
						m_Snap.m_pLocalInfo = pInfo;

						if(pClient->m_Team == TEAM_SPECTATORS)
						{
							m_Snap.m_SpecInfo.m_Active = true;
							m_Snap.m_SpecInfo.m_SpecMode = SPEC_FREEVIEW;
							m_Snap.m_SpecInfo.m_SpectatorID = -1;
						}
					}
					pClient->UpdateBotRenderInfo(this, pInfo);
				}
			}
			else if(Item.m_Type == NETOBJTYPE_CHARACTER)
			{
				const int TeeInfoID = Item.m_ID;
				if(TeeInfoID >= 0 && TeeInfoID < MAX_TEES)
				{
					// Character state is per snapshot and may exist for an id
					// whose TeeInfo this client is not being sent, so it gets
					// its own container. The identity is looked up, never
					// created: only a TeeInfo makes a tee exist, and inventing
					// one here would leave an identity nothing ever expires,
					// because the id would not be in the set tracked above.
					CSnapState::CCharacterInfo *pCharInfo = GetOrCreateCharacterInfo(TeeInfoID);
					CClientData *pClient = GetClientData(TeeInfoID);
					if(pCharInfo && pClient)
					{
						// no previous position across a world switch
						const void *pOld = NewWorld ? 0 : Client()->SnapFindItem(IClient::SNAP_PREV, NETOBJTYPE_CHARACTER, TeeInfoID);
						pCharInfo->m_Cur = *((const CNetObj_Character *) pData);

						if(NewWorld)
						{
							pCharInfo->m_Prev = pCharInfo->m_Cur;
							pCharInfo->m_Active = true;
						}
						else if(pOld)
						{
							pCharInfo->m_Active = true;
							pCharInfo->m_Prev = *((const CNetObj_Character *) pOld);

							// limit evolving to 3 seconds
							int EvolvePrevTick = minimum(pCharInfo->m_Prev.m_Tick + Client()->GameTickSpeed() * 3, Client()->PrevGameTick());

							// reuse the evolved char
							if(pClient->m_Evolved.m_Tick == EvolvePrevTick)
							{
								pCharInfo->m_Prev = pClient->m_Evolved;
								if(mem_comp(pData, pOld, sizeof(CNetObj_Character)) == 0)
									pCharInfo->m_Cur = pClient->m_Evolved;
							}
						}
					}
				}
			}
			else if(Item.m_Type == NETOBJTYPE_SPECTATORINFO)
			{
				m_Snap.m_pSpectatorInfo = (const CNetObj_SpectatorInfo *) pData;
				m_Snap.m_pPrevSpectatorInfo = NewWorld ? 0 : (const CNetObj_SpectatorInfo *) Client()->SnapFindItem(IClient::SNAP_PREV, NETOBJTYPE_SPECTATORINFO, Item.m_ID);
				m_Snap.m_SpecInfo.m_Active = true;
				m_Snap.m_SpecInfo.m_SpecMode = m_Snap.m_pSpectatorInfo->m_SpecMode;
				m_Snap.m_SpecInfo.m_SpectatorID = m_Snap.m_pSpectatorInfo->m_SpectatorID;
			}
			else if(Item.m_Type == NETOBJTYPE_GAMEDATA)
			{
				m_Snap.m_pGameData = (const CNetObj_GameData *) pData;

				static int s_LastGameFlags = 0;
				int GameFlags = m_Snap.m_pGameData->m_GameStateFlags;
				if(!(s_LastGameFlags & GAMESTATEFLAG_GAMEOVER) && GameFlags & GAMESTATEFLAG_GAMEOVER)
					OnGameOver();
				else if(s_LastGameFlags & GAMESTATEFLAG_GAMEOVER && !(GameFlags & GAMESTATEFLAG_GAMEOVER))
					OnStartGame();

				// stats
				if(m_Snap.m_pGameData->m_GameStartTick != m_LastGameStartTick && !(s_LastGameFlags & GAMESTATEFLAG_ROUNDOVER) && !(s_LastGameFlags & GAMESTATEFLAG_PAUSED) && (!(GameFlags & GAMESTATEFLAG_PAUSED) || GameFlags & GAMESTATEFLAG_STARTCOUNTDOWN))
				{
					m_pStats->OnMatchStart();
				}

				if(!(GameFlags & (GAMESTATEFLAG_PAUSED | GAMESTATEFLAG_ROUNDOVER | GAMESTATEFLAG_GAMEOVER)))
					m_pStats->UpdatePlayTime(Client()->GameTick() - Client()->PrevGameTick());

				s_LastGameFlags = GameFlags;
				m_LastGameStartTick = m_Snap.m_pGameData->m_GameStartTick;
			}
			else if(Item.m_Type == NETOBJTYPE_GAMEDATATEAM)
			{
				m_Snap.m_pGameDataTeam = (const CNetObj_GameDataTeam *) pData;
			}
			else if(Item.m_Type == NETOBJTYPE_GAMEDATAFLAG)
			{
				m_Snap.m_pGameDataFlag = (const CNetObj_GameDataFlag *) pData;
				m_Snap.m_GameDataFlagSnapID = Item.m_ID;

				// stats
				if(m_LastFlagCarrierRed == FLAG_ATSTAND && m_Snap.m_pGameDataFlag->m_FlagCarrierRed >= 0)
					m_pStats->OnFlagGrab(m_Snap.m_pGameDataFlag->m_FlagCarrierRed);
				else if(m_LastFlagCarrierBlue == FLAG_ATSTAND && m_Snap.m_pGameDataFlag->m_FlagCarrierBlue >= 0)
					m_pStats->OnFlagGrab(m_Snap.m_pGameDataFlag->m_FlagCarrierBlue);

				m_LastFlagCarrierRed = m_Snap.m_pGameDataFlag->m_FlagCarrierRed;
				m_LastFlagCarrierBlue = m_Snap.m_pGameDataFlag->m_FlagCarrierBlue;
			}
			else if(Item.m_Type == NETOBJTYPE_GAMEDATARACE)
			{
				m_Snap.m_pGameDataRace = (const CNetObj_GameDataRace *) pData;
			}
			else if(Item.m_Type == NETOBJTYPE_TUNING)
			{
				const int TeeInfoID = Item.m_ID;
				if(TeeInfoID >= 0 && TeeInfoID < MAX_TEES)
				{
					// The item ID is the TeeInfoID this tuning belongs to, so
					// each Tee is predicted with its own values when it has one.
					CTuningInfo &Tuning = m_aTunings[TeeInfoID];
					mem_copy(&Tuning.m_Params, ((const CNetObj_Tuning *) pData)->m_aTuneParams, sizeof(Tuning.m_Params));
					Tuning.m_Present = true;
				}
				m_ServerMode = SERVERMODE_PURE;
			}
			else if(Item.m_Type == NETOBJTYPE_FLAG)
			{
				m_Snap.m_apFlags[Item.m_ID % 2] = (const CNetObj_Flag *) pData;
			}
		}
	}

	// Every Tee without a Tuning object of its own falls back to the local
	// player's, or to tuning 0 when the snapshot has no local player (a server
	// demo), and finally to the client default.
	const int FallbackID = m_LocalClientID >= 0 ? m_LocalClientID : 0;
	const CTuningInfo *pFallback = m_aTunings.get(FallbackID);
	m_Tuning = pFallback && pFallback->m_Present ? pFallback->m_Params : CTuningParams();

	// Drop the identity of every tee whose TeeInfo is not in this snapshot, so
	// it stops being rendered or listed. Real clients are handled the same way
	// as bots: Sv_ClientDrop also resets them, but a client whose TeeInfo stops
	// being snapped has to stop being drawn even if that message never comes.
	//
	// The ids come from the previous snapshot, which is the set marked inactive
	// above; the ones that stayed active are still there. Iterate backwards so
	// removing an index does not disturb the ones still to visit.
	for(int i = m_aKnownTeeIDs.size() - 1; i >= 0; i--)
	{
		const CClientData *pClient = GetClientData(m_aKnownTeeIDs[i]);
		if(pClient && pClient->m_Active)
			continue;
		RemoveIdentity(i);
	}

	// Carry this snapshot's tees into the next one, which is the set that will
	// be marked inactive and then expired if they stop being snapped.
	m_aKnownTeeIDs.clear_size();
	for(int i = 0; i < m_aTeeIDs.size(); i++)
		m_aKnownTeeIDs.add(m_aTeeIDs[i]);

	// setup local pointers
	if(m_LocalClientID >= 0)
	{
		CSnapState::CCharacterInfo *c = &m_aCharacters[m_LocalClientID];
		if(c->m_Active)
		{
			if(!m_Snap.m_SpecInfo.m_Active)
			{
				m_Snap.m_pLocalCharacter = &c->m_Cur;
				m_Snap.m_pLocalPrevCharacter = &c->m_Prev;
				m_LocalCharacterPos = vec2(m_Snap.m_pLocalCharacter->m_X, m_Snap.m_pLocalCharacter->m_Y);
			}
		}
		else if(Client()->SnapFindItem(IClient::SNAP_PREV, NETOBJTYPE_CHARACTER, m_LocalClientID))
		{
			// player died
			m_pControls->OnPlayerDeath();
		}
	}
	else
	{
		m_Snap.m_SpecInfo.m_Active = true;
		if(Client()->State() == IClient::STATE_DEMOPLAYBACK && DemoPlayer()->GetDemoType() == IDemoPlayer::DEMOTYPE_SERVER &&
			m_DemoSpecID != -1 && GetCharacterInfo(m_DemoSpecID) && GetCharacterInfo(m_DemoSpecID)->m_Active)
		{
			m_Snap.m_SpecInfo.m_SpecMode = SPEC_PLAYER;
			m_Snap.m_SpecInfo.m_SpectatorID = m_DemoSpecID;
		}
		else
		{
			if(m_DemoSpecMode == SPEC_PLAYER)
			{
				m_Snap.m_SpecInfo.m_SpecMode = SPEC_FREEVIEW;
				m_Snap.m_SpecInfo.m_SpectatorID = -1;
			}
			else
			{
				m_Snap.m_SpecInfo.m_SpecMode = m_DemoSpecMode;
				m_Snap.m_SpecInfo.m_SpectatorID = m_DemoSpecID;
			}
		}
	}

	// recompute player counts from the identity cache, which TeeInfo now drives
	m_GameInfo.m_NumPlayers = 0;
	m_GameInfo.m_aTeamSize[TEAM_RED] = 0;
	m_GameInfo.m_aTeamSize[TEAM_BLUE] = 0;
	for(int k = 0; k < m_aTeeIDs.size(); k++)
	{
		const int ClientID = m_aTeeIDs[k];
		const CClientData *pClient = GetClientData(ClientID);
		if(!pClient)
			continue;

		m_GameInfo.m_NumPlayers++;
		if(pClient->m_Team != TEAM_SPECTATORS)
			m_GameInfo.m_aTeamSize[pClient->m_Team]++;
	}

	// sort player infos by score: best on top, and in race mode entries without
	// a time yet last. Written as one strict weak ordering rather than reusing
	// the old pointer comparators, because CompareTime reported "sorts first"
	// for two entries that both had no time, which std::sort does not allow.
	const bool Race = (m_GameInfo.m_GameFlags & GAMEFLAG_RACE) != 0;
	if(m_aInfoByScore.size() > 1)
		std::sort(&m_aInfoByScore[0], &m_aInfoByScore[0] + m_aInfoByScore.size(),
			[Race](const CPlayerInfoItem &a, const CPlayerInfoItem &b) {
				const int ScoreA = a.m_pTeeInfo->m_Score;
				const int ScoreB = b.m_pTeeInfo->m_Score;
				if(Race)
				{
					if(ScoreA < 0 || ScoreB < 0)
						return ScoreA >= 0 && ScoreB < 0;
					return ScoreA < ScoreB;
				}
				return ScoreA > ScoreB;
			});

	// calc some player stats, also trigger events
	for(int k = 0; k < m_aTeeIDs.size(); ++k)
	{
		const int i = m_aTeeIDs[k];
		CSnapState::CCharacterInfo *pCharInfo = GetCharacterInfo(i);
		if(pCharInfo && pCharInfo->m_Active)
		{
			int EvolvePrevTick = minimum(pCharInfo->m_Prev.m_Tick + Client()->GameTickSpeed() * 3, Client()->PrevGameTick());
			int EvolveCurTick = minimum(pCharInfo->m_Cur.m_Tick + Client()->GameTickSpeed() * 3, Client()->GameTick());
			if(pCharInfo->m_Prev.m_Tick)
				EvolveCharacter(i, &pCharInfo->m_Prev, EvolvePrevTick);
			if(pCharInfo->m_Cur.m_Tick)
				EvolveCharacter(i, &pCharInfo->m_Cur, EvolveCurTick);

			CClientData *pClient = GetClientData(i);
			if(pClient)
				pClient->m_Evolved = pCharInfo->m_Cur;
			if(i != m_LocalClientID || !Config()->m_ClPredict || Client()->State() == IClient::STATE_DEMOPLAYBACK || !GameDataPredictInput() || !GameDataPredictEvent())
				ProcessTriggeredEvents(pCharInfo->m_Cur.m_TriggeredEvents, vec2(pCharInfo->m_Cur.m_X, pCharInfo->m_Cur.m_Y));
		}

		const CNetObj_TeeInfo *pTeeInfo = GetTeeInfo(i);
		CClientData *pClient = GetClientData(i);
		if(!pTeeInfo || !pClient)
			continue;

		// count not ready players
		if(m_Snap.m_pGameData && (m_Snap.m_pGameData->m_GameStateFlags & (GAMESTATEFLAG_STARTCOUNTDOWN | GAMESTATEFLAG_PAUSED | GAMESTATEFLAG_WARMUP)) &&
			m_Snap.m_pGameData->m_GameStateEndTick == 0 && pClient->m_Team != TEAM_SPECTATORS && !(pTeeInfo->m_Flag & TEEFLAG_READY))
			m_Snap.m_NotReadyCount++;

		// count alive players per team
		if((m_GameInfo.m_GameFlags & GAMEFLAG_SURVIVAL) && pClient->m_Team != TEAM_SPECTATORS && !(pTeeInfo->m_Flag & TEEFLAG_DEAD))
			m_Snap.m_AliveCount[pClient->m_Team]++;
	}

	if(Client()->State() == IClient::STATE_DEMOPLAYBACK)
	{
		for(int k = 0; k < m_aTeeIDs.size(); ++k)
		{
			const int i = m_aTeeIDs[k];
			CClientData *pClient = GetClientData(i);
			if(pClient)
				pClient->UpdateRenderInfo(this, i, true);
		}
	}

	CServerInfo CurrentServerInfo;
	Client()->GetServerInfo(&CurrentServerInfo);
	if(str_comp(CurrentServerInfo.m_aGameType, "DM") != 0 && str_comp(CurrentServerInfo.m_aGameType, "TDM") != 0 && str_comp(CurrentServerInfo.m_aGameType, "CTF") != 0 &&
		str_comp(CurrentServerInfo.m_aGameType, "LMS") != 0 && str_comp(CurrentServerInfo.m_aGameType, "LTS") != 0)
		m_ServerMode = SERVERMODE_MOD;
	else if(mem_comp(&StandardTuning, &m_Tuning, sizeof(CTuningParams)) == 0)
		m_ServerMode = SERVERMODE_PURE;
	else
		m_ServerMode = SERVERMODE_PUREMOD;

	if(NewWorld)
	{
		// the new world is known, the old map may go
		m_pMapComponent->StartGameMapFade();
		// snap, do not pan across the seam
		m_pCamera->OnMapTransition(m_MapViewPosOffset);
	}
}

void CGameClient::OnDemoRecSnap()
{
	// Nothing to add: identity (TeeInfo, with TEEFLAG_LOCAL), tuning (Tuning)
	// and game info (Sv_GameInfo) are already in the recorded snapshot/messages.
	// The De_* demo objects were removed in 0.8.
}

void CGameClient::OnPredict()
{
	// Here we predict player movements. For the local player, we also predict
	// the result of the local input to make the game appear responsive even at
	// high latencies. For non-local players, we predict what will happen if
	// they don't apply any inputs. In both cases we are extrapolating
	// (predicting) what will happen between `GameTick` and `PredGameTick`.
	//
	// Every Tee in the snapshot is predicted, real clients and bots alike, so
	// that hooking a bot drags the local player along the server's path.

	// don't predict anything if we are paused or round/game is over
	if(IsWorldPaused())
	{
		for(int k = 0; k < m_aTeeIDs.size(); k++)
		{
			const int i = m_aTeeIDs[k];
			CSnapState::CCharacterInfo *pCharInfo = GetCharacterInfo(i);
			CClientData *pClient = GetClientData(i);
			if(!pCharInfo || !pClient || !pCharInfo->m_Active)
				continue;

			// instead of predicting into the future, just use the current and
			// previous snapshots that we already have
			pClient->m_PrevPredicted.Read(&pCharInfo->m_Prev);
			pClient->m_Predicted.Read(&pCharInfo->m_Cur);
		}

		return;
	}

	// repredict character; per-Tee tuning overrides the world's one below
	CWorldCore World;
	World.m_Tuning = m_Tuning;

	// search for players, binding every Tee to its own core in the world
	for(int k = 0; k < m_aTeeIDs.size(); k++)
	{
		const int i = m_aTeeIDs[k];
		CSnapState::CCharacterInfo *pCharInfo = GetCharacterInfo(i);
		CClientData *pClient = GetClientData(i);
		if(!pCharInfo || !pClient || !pCharInfo->m_Active)
			continue;

		pClient->m_Predicted.Init(&World, Collision());
		pClient->m_Predicted.SetTuning(GetTuning(i));
		World.SetCharacter(i, &pClient->m_Predicted);
		pClient->m_Predicted.Read(&pCharInfo->m_Cur);
	}

	// The world keeps its own list of bound ids, so the tick loop walks that
	// instead of re-scanning the sparse containers.
	// predict
	for(int Tick = Client()->GameTick() + 1;
		Tick <= Client()->PredGameTick();
		Tick++)
	{
		// first calculate where everyone should move
		for(int k = 0; k < World.m_aCharacterIDs.size(); k++)
		{
			const int c = World.m_aCharacterIDs[k];
			CCharacterCore *pCore = World.GetCharacter(c);
			if(!pCore)
				continue;

			// Before running the last iteration, store our predictions. We use
			// `Prev` because we haven't run the last iteration yet, so our
			// data is from the previous tick.
			if(Tick == Client()->PredGameTick())
			{
				CClientData *pClient = GetClientData(c);
				if(pClient)
					pClient->m_PrevPredicted = *pCore;
			}

			mem_zero(&pCore->m_Input, sizeof(pCore->m_Input));

			if(m_LocalClientID == c && GameDataPredictInput())
			{
				// apply player input
				const int *pInput = Client()->GetInput(Tick);
				if(pInput)
					pCore->m_Input = *((const CNetObj_PlayerInput *) pInput);

				pCore->Tick(true);
			}
			else
			{
				// don't apply inputs for non-local players
				pCore->Tick(false);
			}
		}

		// move all players and quantize their data
		for(int k = 0; k < World.m_aCharacterIDs.size(); k++)
		{
			CCharacterCore *pCore = World.GetCharacter(World.m_aCharacterIDs[k]);
			if(!pCore)
				continue;

			pCore->AddDragVelocity();
			pCore->ResetDragVelocity();
			pCore->Move();
			pCore->Quantize();
		}

		// check if we want to trigger effects
		if(Tick > m_LastNewPredictedTick)
		{
			m_LastNewPredictedTick = Tick;

			// Only trigger effects for the local character here. Effects for
			// non-local characters are triggered in `OnNewSnapshot`. Since we
			// don't apply any inputs to non-local characters, it's not
			// necessary to trigger events for them here. Also, our predictions
			// for other players will often be wrong, so it's safer not to
			// trigger events here.
			CCharacterCore *pLocal = m_LocalClientID != -1 ? World.GetCharacter(m_LocalClientID) : 0;
			if(pLocal && Config()->m_ClPredict && GameDataPredictInput() && GameDataPredictEvent())
			{
				ProcessTriggeredEvents(
					pLocal->m_TriggeredEvents,
					pLocal->m_Pos);
			}
		}
	}

	m_PredictedTick = Client()->PredGameTick();
}

void CGameClient::OnDemoRecorderStart()
{
	CNetMsg_Sv_GameInfo Info;
	Info.m_GameFlags = m_GameInfo.m_GameFlags;
	Info.m_MatchCurrent = m_GameInfo.m_MatchCurrent;
	Info.m_MatchNum = m_GameInfo.m_MatchNum;
	Info.m_ScoreLimit = m_GameInfo.m_ScoreLimit;
	Info.m_TimeLimit = m_GameInfo.m_TimeLimit;
	Client()->SendPackMsg(&Info, MSGFLAG_RECORD | MSGFLAG_NOSEND);

	CNetMsg_Sv_ServerSettings Settings;
	Settings.m_KickVote = m_ServerSettings.m_KickVote;
	Settings.m_KickMin = m_ServerSettings.m_KickMin;
	Settings.m_SpecVote = m_ServerSettings.m_SpecVote;
	Settings.m_TeamLock = m_ServerSettings.m_TeamLock;
	Settings.m_TeamBalance = m_ServerSettings.m_TeamBalance;
	Settings.m_PlayerSlots = m_ServerSettings.m_PlayerSlots;
	Settings.m_AllowSpecVoting = m_ServerSettings.m_AllowSpecVoting;
	Client()->SendPackMsg(&Settings, MSGFLAG_RECORD | MSGFLAG_NOSEND);
}

bool CGameClient::ShouldUsePredicted() const
{
	// We don't use predictions when:
	// - Viewing a demo
	// - When the game is paused or waiting
	// - When we are spectating
	return Config()->m_ClPredict &&
	       Client()->State() != IClient::STATE_DEMOPLAYBACK &&
	       !IsWorldPaused() &&
	       !m_Snap.m_SpecInfo.m_Active &&
	       m_LocalClientID != -1;
}

bool CGameClient::ShouldUsePredictedChar(int ClientID) const
{
	// Every known Tee is predicted, bots included, so a valid TeeID can use the
	// predicted state as long as we have one for it.
	if(ClientID < 0 || ClientID >= MAX_TEES)
		return false;
	if(!GetClientData(ClientID))
		return false;
	return ClientID == m_LocalClientID || Config()->m_ClPredictPlayers;
}

void CGameClient::UsePredictedChar(
	CNetObj_Character *pPrevChar,
	CNetObj_Character *pPlayerChar,
	float *IntraTick,
	int ClientID) const
{
	const CClientData *pClientData = GetClientData(ClientID);
	if(!pClientData)
		return;

	pClientData->m_PrevPredicted.Write(pPrevChar);
	pClientData->m_Predicted.Write(pPlayerChar);
	*IntraTick = Client()->PredIntraGameTick();
}

vec2 CGameClient::GetCharPos(int ClientID, bool Predicted) const
{
	const CClientData *pClientData = GetClientData(ClientID);
	if(Predicted && pClientData)
	{
		return mix(
			pClientData->m_PrevPredicted.m_Pos,
			pClientData->m_Predicted.m_Pos,
			Client()->PredIntraGameTick());
	}
	else
	{
		const CSnapState::CCharacterInfo *pCharInfo = GetCharacterInfo(ClientID);
		if(!pCharInfo)
			return vec2(0.0f, 0.0f);
		return mix(
			vec2(pCharInfo->m_Prev.m_X, pCharInfo->m_Prev.m_Y),
			vec2(pCharInfo->m_Cur.m_X, pCharInfo->m_Cur.m_Y),
			Client()->IntraGameTick());
	}
}

void CGameClient::CClientData::UpdateBotRenderInfo(CGameClient *pGameClient, const CNetObj_TeeInfo *pTeeInfo)
{
	static const unsigned char s_aBotColors[][3] = {
		{0xff, 0x00, 0x00},
		{0xff, 0x66, 0x00},
		{0x4d, 0x9f, 0x45},
		{0xd5, 0x9e, 0x29},
		{0x9f, 0xd3, 0xa9},
		{0xbd, 0xd8, 0x5e},
		{0xc0, 0x7f, 0x94},
		{0xc3, 0xa2, 0x67},
		{0xf8, 0xa8, 0x3b},
		{0xcc, 0xe2, 0xbf},
		{0xe6, 0xb4, 0x98},
		{0x74, 0xc7, 0xa3},
	};

	if(pTeeInfo && pTeeInfo->m_Flag & TEEFLAG_BOT)
	{
		m_RenderInfo.m_BotTexture = pGameClient->m_pSkins->m_BotTexture;
		if(!m_RenderInfo.m_BotColor.a) // bot color has not been set; pick a random color once
		{
			const unsigned char *pBotColor = s_aBotColors[random_int() % (sizeof(s_aBotColors) / sizeof(s_aBotColors[0]))];
			m_RenderInfo.m_BotColor = vec4(pBotColor[0] / 255.f, pBotColor[1] / 255.f, pBotColor[2] / 255.f, 1.0f);
		}
	}
	else
	{
		m_RenderInfo.m_BotTexture.Invalidate();
		m_RenderInfo.m_BotColor = vec4(0.0f, 0.0f, 0.0f, 0.0f);
	}
}

void CGameClient::CClientData::UpdateRenderInfo(CGameClient *pGameClient, int ClientID, bool UpdateSkinInfo)
{
	// update skin info
	if(UpdateSkinInfo)
	{
		char *apSkinParts[NUM_SKINPARTS];
		for(int p = 0; p < NUM_SKINPARTS; p++)
			apSkinParts[p] = m_aaSkinPartNames[p];

		pGameClient->m_pSkins->ValidateSkinParts(apSkinParts, m_aUseCustomColors, m_aSkinPartColors, pGameClient->m_GameInfo.m_GameFlags);

		m_SkinInfo.m_Size = 64;
		if(pGameClient->IsXmas())
		{
			m_SkinInfo.m_HatTexture = pGameClient->m_pSkins->m_XmasHatTexture;
			m_SkinInfo.m_HatSpriteIndex = ClientID % CSkins::HAT_NUM;
		}
		else
			m_SkinInfo.m_HatTexture.Invalidate();

		for(int p = 0; p < NUM_SKINPARTS; p++)
		{
			int ID = pGameClient->m_pSkins->FindSkinPart(p, m_aaSkinPartNames[p], false);
			if(ID < 0)
			{
				if(p == SKINPART_MARKING || p == SKINPART_DECORATION)
					ID = pGameClient->m_pSkins->FindSkinPart(p, "", false);
				else
					ID = pGameClient->m_pSkins->FindSkinPart(p, "standard", false);

				if(ID < 0)
					m_SkinPartIDs[p] = 0;
				else
					m_SkinPartIDs[p] = ID;
			}
			else
			{
				if(m_SkinInfo.m_HatTexture.IsValid())
				{
					if(p == SKINPART_BODY && str_comp(m_aaSkinPartNames[p], "standard"))
						m_SkinInfo.m_HatSpriteIndex = CSkins::HAT_OFFSET_SIDE + (ClientID % CSkins::HAT_NUM);
					if(p == SKINPART_DECORATION && !str_comp(m_aaSkinPartNames[p], "twinbopp"))
						m_SkinInfo.m_HatSpriteIndex = CSkins::HAT_OFFSET_SIDE + (ClientID % CSkins::HAT_NUM);
				}
				m_SkinPartIDs[p] = ID;
			}

			const CSkins::CSkinPart *pSkinPart = pGameClient->m_pSkins->GetSkinPart(p, m_SkinPartIDs[p]);
			if(m_aUseCustomColors[p])
			{
				m_SkinInfo.m_aTextures[p] = pSkinPart->m_ColorTexture;
				m_SkinInfo.m_aColors[p] = pGameClient->m_pSkins->GetColorV4(m_aSkinPartColors[p], p == SKINPART_MARKING);
			}
			else
			{
				m_SkinInfo.m_aTextures[p] = pSkinPart->m_OrgTexture;
				m_SkinInfo.m_aColors[p] = vec4(1.0f, 1.0f, 1.0f, 1.0f);
			}
		}
	}

	m_RenderInfo = m_SkinInfo;

	// force team colors
	if(pGameClient->m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS)
	{
		for(int p = 0; p < NUM_SKINPARTS; p++)
		{
			m_RenderInfo.m_aTextures[p] = pGameClient->m_pSkins->GetSkinPart(p, m_SkinPartIDs[p])->m_ColorTexture;
			int ColorVal = pGameClient->m_pSkins->GetTeamColor(m_aUseCustomColors[p], m_aSkinPartColors[p], m_Team, p);
			m_RenderInfo.m_aColors[p] = pGameClient->m_pSkins->GetColorV4(ColorVal, p == SKINPART_MARKING);
		}
	}
}

void CGameClient::CClientData::Reset(CGameClient *pGameClient, int ClientID)
{
	m_aName[0] = 0;
	m_aClan[0] = 0;
	m_Country = -1;
	m_Team = 0;
	m_Angle = 0;
	m_Emoticon = 0;
	m_EmoticonStart = -1;
	m_Active = false;
	m_ChatIgnore = false;
	m_Friend = false;
	m_Evolved.m_Tick = -1;
	m_TeeInfoID = ClientID;
	m_Initialized = true;
	for(int p = 0; p < NUM_SKINPARTS; p++)
	{
		m_SkinPartIDs[p] = 0;
		m_SkinInfo.m_aTextures[p] = pGameClient->m_pSkins->GetSkinPart(p, 0)->m_ColorTexture;
		m_SkinInfo.m_aColors[p] = vec4(1.0f, 1.0f, 1.0f, 1.0f);
	}
	UpdateRenderInfo(pGameClient, ClientID, false);
}

void CGameClient::DoEnterMessage(const char *pName, int ClientID, int Team)
{
	char aBuf[128], aLabel[64];
	GetPlayerLabel(aLabel, sizeof(aLabel), ClientID, pName);
	switch(GetStrTeam(Team, m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS))
	{
		case STR_TEAM_GAME: str_format(aBuf, sizeof(aBuf), Localize("'%s' entered and joined the game"), aLabel); break;
		case STR_TEAM_RED: str_format(aBuf, sizeof(aBuf), Localize("'%s' entered and joined the red team"), aLabel); break;
		case STR_TEAM_BLUE: str_format(aBuf, sizeof(aBuf), Localize("'%s' entered and joined the blue team"), aLabel); break;
		case STR_TEAM_SPECTATORS: str_format(aBuf, sizeof(aBuf), Localize("'%s' entered and joined the spectators"), aLabel); break;
	}
	m_pChat->AddLine(aBuf);
}

void CGameClient::DoLeaveMessage(const char *pName, int ClientID, const char *pReason)
{
	char aBuf[128], aLabel[64];
	GetPlayerLabel(aLabel, sizeof(aLabel), ClientID, pName);
	if(pReason[0])
		str_format(aBuf, sizeof(aBuf), Localize("'%s' has left the game (%s)"), aLabel, pReason);
	else
		str_format(aBuf, sizeof(aBuf), Localize("'%s' has left the game"), aLabel);
	m_pChat->AddLine(aBuf);
}

void CGameClient::DoTeamChangeMessage(const char *pName, int ClientID, int Team)
{
	char aBuf[128];
	char aLabel[64];
	GetPlayerLabel(aLabel, sizeof(aLabel), ClientID, pName);
	switch(GetStrTeam(Team, m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS))
	{
		case STR_TEAM_GAME: str_format(aBuf, sizeof(aBuf), Localize("'%s' joined the game"), aLabel); break;
		case STR_TEAM_RED: str_format(aBuf, sizeof(aBuf), Localize("'%s' joined the red team"), aLabel); break;
		case STR_TEAM_BLUE: str_format(aBuf, sizeof(aBuf), Localize("'%s' joined the blue team"), aLabel); break;
		case STR_TEAM_SPECTATORS: str_format(aBuf, sizeof(aBuf), Localize("'%s' joined the spectators"), aLabel); break;
	}
	m_pChat->AddLine(aBuf);
}

// ----- send functions -----
void CGameClient::SendSwitchTeam(int Team)
{
	CNetMsg_Cl_SetTeam Msg;
	Msg.m_Team = Team;
	Client()->SendPackMsg(&Msg, MSGFLAG_VITAL);
}

void CGameClient::SendStartInfo()
{
	CNetMsg_Cl_StartInfo Msg;
	Msg.m_pName = Config()->m_PlayerName;
	Msg.m_pClan = Config()->m_PlayerClan;
	Msg.m_Country = Config()->m_PlayerCountry;
	for(int p = 0; p < NUM_SKINPARTS; p++)
	{
		Msg.m_apSkinPartNames[p] = CSkins::ms_apSkinVariables[p];
		Msg.m_aUseCustomColors[p] = *CSkins::ms_apUCCVariables[p];
		Msg.m_aSkinPartColors[p] = *CSkins::ms_apColorVariables[p];
	}
	Client()->SendPackMsg(&Msg, MSGFLAG_VITAL | MSGFLAG_FLUSH);
}

void CGameClient::SendKill()
{
	CNetMsg_Cl_Kill Msg;
	Client()->SendPackMsg(&Msg, MSGFLAG_VITAL);
}

void CGameClient::SendReadyChange()
{
	CNetMsg_Cl_ReadyChange Msg;
	Client()->SendPackMsg(&Msg, MSGFLAG_VITAL);
}

void CGameClient::SendSkinChange()
{
	CNetMsg_Cl_SkinChange Msg;
	for(int p = 0; p < NUM_SKINPARTS; p++)
	{
		Msg.m_apSkinPartNames[p] = CSkins::ms_apSkinVariables[p];
		Msg.m_aUseCustomColors[p] = *CSkins::ms_apUCCVariables[p];
		Msg.m_aSkinPartColors[p] = *CSkins::ms_apColorVariables[p];
	}
	Client()->SendPackMsg(&Msg, MSGFLAG_VITAL | MSGFLAG_NORECORD | MSGFLAG_FLUSH);
	m_LastSkinChangeTime = Client()->LocalTime();
}

void CGameClient::CopyScreenshot(const char *pPath)
{
	unsigned char *pFileData;
	unsigned FileSize;
	if(Storage()->ReadFile(pPath, IStorage::TYPE_SAVE, (void **) &pFileData, &FileSize))
	{
		Input()->SetClipboardImage(pFileData, FileSize);

		char aBuf[256];
		str_format(aBuf, sizeof(aBuf), Localize("Screenshot '%s' has been copied to clipboard!"), pPath);
		UI()->DoToast(aBuf);
	}
}

int CGameClient::GetClientID(const char *pName)
{
	for(int k = 0; k < m_aTeeIDs.size(); k++)
	{
		const int i = m_aTeeIDs[k];
		if(i == m_LocalClientID) // skip local user
			continue;

		if(!str_comp(m_aClients[i].m_aName, pName))
			return i;
	}

	return -1;
}

int CGameClient::GetRealClientID(int SnapClientID)
{
	// PlayerInfoExtra and its m_RealClientID were removed in 0.8: a TeeInfoID
	// maps directly to a Tee, so there is no separate real client id.
	return SnapClientID;
}

CGameClient::CClientData *CGameClient::GetClientData(int TeeInfoID)
{
	return m_aClients.get(TeeInfoID);
}

const CGameClient::CClientData *CGameClient::GetClientData(int TeeInfoID) const
{
	return m_aClients.get(TeeInfoID);
}

bool CGameClient::HasClientData(int TeeInfoID) const
{
	// An addressable slot may still be uninitialised, and such an entry reads
	// its m_TeeInfoID as 0; only m_Initialized marks a real identity.
	const CClientData *pClient = m_aClients.get(TeeInfoID);
	return pClient && pClient->m_Initialized;
}

CGameClient::CClientData *CGameClient::GetOrCreateClientData(int TeeInfoID)
{
	if(TeeInfoID < 0 || TeeInfoID >= MAX_TEES)
		return 0;

	// An empty entry must be initialised before use, and an addressable slot is
	// not necessarily initialised.
	if(HasClientData(TeeInfoID))
		return m_aClients.get(TeeInfoID);

	CClientData *pClient = &m_aClients[TeeInfoID];
	mem_zero(pClient, sizeof(*pClient));
	pClient->Reset(this, TeeInfoID);
	return pClient;
}

void CGameClient::RemoveIdentity(int Index)
{
	if(Index < 0 || Index >= m_aKnownTeeIDs.size())
		return;

	const int TeeInfoID = m_aKnownTeeIDs[Index];
	m_aKnownTeeIDs.remove_index(Index);

	// Only this entry is cleared: other tees may share its part, and
	// partial_array::remove_index would drop the whole part.
	CClientData *pClient = m_aClients.get(TeeInfoID);
	if(pClient)
	{
		mem_zero(pClient, sizeof(*pClient));
		pClient->m_TeeInfoID = -1;
	}
}

CGameClient::CSnapState::CCharacterInfo *CGameClient::GetCharacterInfo(int TeeInfoID)
{
	return m_aCharacters.get(TeeInfoID);
}

const CGameClient::CSnapState::CCharacterInfo *CGameClient::GetCharacterInfo(int TeeInfoID) const
{
	return m_aCharacters.get(TeeInfoID);
}

CGameClient::CSnapState::CCharacterInfo *CGameClient::GetOrCreateCharacterInfo(int TeeInfoID)
{
	if(TeeInfoID < 0 || TeeInfoID >= MAX_TEES)
		return 0;
	return &m_aCharacters[TeeInfoID];
}

const CNetObj_TeeInfo *CGameClient::GetTeeInfo(int TeeInfoID) const
{
	const CNetObj_TeeInfo *const *ppTeeInfo = m_apTeeInfos.get(TeeInfoID);
	return ppTeeInfo ? *ppTeeInfo : 0;
}

const CTuningParams *CGameClient::GetTuning(int TeeInfoID) const
{
	const CTuningInfo *pTuning = m_aTunings.get(TeeInfoID);
	return pTuning && pTuning->m_Present ? &pTuning->m_Params : &m_Tuning;
}

void CGameClient::CollectActiveTeeIDs(array<int> &IDs) const
{
	IDs.clear_size();

	// Only the Tees of the current snapshot are considered, which also skips
	// bot slots filled in an earlier one. A tee needs all three: character,
	// TeeInfo and identity.
	for(int i = 0; i < m_aTeeIDs.size(); i++)
	{
		const int TeeInfoID = m_aTeeIDs[i];
		const CSnapState::CCharacterInfo *pCharInfo = GetCharacterInfo(TeeInfoID);
		if(pCharInfo && pCharInfo->m_Active && GetTeeInfo(TeeInfoID) && GetClientData(TeeInfoID))
			IDs.add(TeeInfoID);
	}
}

static void FormatDemoTicks(char *pBuf, int Size, int Ticks)
{
	const int Seconds = maximum(0, Ticks) / SERVER_TICK_SPEED;
	str_format(pBuf, Size, "%d:%02d", Seconds / 60, Seconds % 60);
}

void CGameClient::ConTeam(IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_ONLINE || pClient->m_LocalClientID == -1)
		return;
	CMenus::CSwitchTeamInfo Info;
	pClient->m_pMenus->GetSwitchTeamInfo(&Info);
	int Team = pResult->GetInteger(0);
	if(pClient->m_aClients[pClient->m_LocalClientID].m_Team == Team || (Team == TEAM_SPECTATORS && !(Info.m_AllowSpec)) || (Team != TEAM_SPECTATORS && Info.m_aNotification[0]))
	{
		if(Info.m_aNotification[0])
			pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "gameclient", Info.m_aNotification);
		return;
	}
	pClient->SendSwitchTeam(Team);
}

void CGameClient::ConKill([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() == IClient::STATE_ONLINE)
		pClient->SendKill();
}

void CGameClient::ConReadyChange([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() == IClient::STATE_ONLINE)
		pClient->SendReadyChange();
}

void CGameClient::ConScreenshot(IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	char aName[64];
	if(pResult->NumArguments())
	{
		str_copy(aName, pResult->GetString(0), sizeof(aName));
		str_sanitize_filename(aName);
	}
	pClient->Graphics()->TakeScreenshot(pResult->NumArguments() ? aName : 0, ScreenshotCallback, pClient);
}

void CGameClient::ConDemoPause([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const bool Paused = pResult->NumArguments() ? pResult->GetInteger(0) != 0 : !pClient->DemoPlayer()->BaseInfo()->m_Paused;
	if(Paused)
		pClient->DemoPlayer()->Pause();
	else
		pClient->DemoPlayer()->Unpause();
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", Paused ? "paused" : "resumed");
}

void CGameClient::ConDemoSpeed(IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	char aBuf[64];
	if(pResult->NumArguments() == 0)
	{
		str_format(aBuf, sizeof(aBuf), "speed x%.2f", pClient->DemoPlayer()->BaseInfo()->m_Speed);
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
		return;
	}
	const float Speed = clamp(pResult->GetFloat(0), 0.05f, 8.0f);
	pClient->DemoPlayer()->SetSpeed(Speed);
	str_format(aBuf, sizeof(aBuf), "speed x%.2f", Speed);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
}

void CGameClient::ConDemoGoto(IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	char aPosition[16];
	char aLength[16];
	FormatDemoTicks(aPosition, sizeof(aPosition), pInfo->m_CurrentTick - pInfo->m_FirstTick);
	FormatDemoTicks(aLength, sizeof(aLength), pInfo->m_LastTick - pInfo->m_FirstTick);
	if(pResult->NumArguments() == 0)
	{
		char aBuf[64];
		str_format(aBuf, sizeof(aBuf), "position %s/%s", aPosition, aLength);
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
		return;
	}
	const char *pValue = pResult->GetString(0);
	int WantedTick;
	if(pValue[0] == '+' || pValue[0] == '-')
		WantedTick = pInfo->m_CurrentTick + (int) (pResult->GetFloat(0) * SERVER_TICK_SPEED);
	else
		WantedTick = pInfo->m_FirstTick + (int) (pResult->GetFloat(0) * SERVER_TICK_SPEED);
	pClient->DemoPlayer()->SetPos(clamp(WantedTick, pInfo->m_FirstTick, pInfo->m_LastTick));
	pInfo = pClient->DemoPlayer()->BaseInfo();
	FormatDemoTicks(aPosition, sizeof(aPosition), pInfo->m_CurrentTick - pInfo->m_FirstTick);
	char aBuf[64];
	str_format(aBuf, sizeof(aBuf), "position %s/%s", aPosition, aLength);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
}

void CGameClient::ConDemoInfo([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	char aName[64];
	pClient->DemoPlayer()->GetDemoName(aName, sizeof(aName));
	const char *pType = "unknown";
	if(pClient->DemoPlayer()->GetDemoType() == IDemoPlayer::DEMOTYPE_CLIENT)
		pType = "client";
	else if(pClient->DemoPlayer()->GetDemoType() == IDemoPlayer::DEMOTYPE_SERVER)
		pType = "server";
	char aPosition[16];
	char aLength[16];
	FormatDemoTicks(aPosition, sizeof(aPosition), pInfo->m_CurrentTick - pInfo->m_FirstTick);
	FormatDemoTicks(aLength, sizeof(aLength), pInfo->m_LastTick - pInfo->m_FirstTick);
	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "name='%s' type=%s position=%s/%s speed=x%.2f%s markers=%d", aName, pType, aPosition, aLength, pInfo->m_Speed, pInfo->m_Paused ? " paused" : "", pInfo->m_NumTimelineMarkers);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
}

void CGameClient::ConDemoMarkers([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	char aBuf[64];
	str_format(aBuf, sizeof(aBuf), "%d markers", pInfo->m_NumTimelineMarkers);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
	for(int i = 0; i < pInfo->m_NumTimelineMarkers; i++)
	{
		char aTime[16];
		FormatDemoTicks(aTime, sizeof(aTime), pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick);
		str_format(aBuf, sizeof(aBuf), "[%02d] %s", i + 1, aTime);
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
	}
}

void CGameClient::ConDemoGotoMarker(IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	const int Index = pResult->GetInteger(0) - 1;
	if(Index < 0 || Index >= pInfo->m_NumTimelineMarkers)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "no such marker");
		return;
	}
	pClient->DemoPlayer()->SetPos(pInfo->m_aTimelineMarkers[Index]);
	char aBuf[64];
	str_format(aBuf, sizeof(aBuf), "marker %d", Index + 1);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
}

void CGameClient::ConDemoNextMarker([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	for(int i = 0; i < pInfo->m_NumTimelineMarkers; i++)
	{
		if(pInfo->m_aTimelineMarkers[i] > pInfo->m_CurrentTick)
		{
			pClient->DemoPlayer()->SetPos(pInfo->m_aTimelineMarkers[i]);
			char aBuf[64];
			str_format(aBuf, sizeof(aBuf), "marker %d", i + 1);
			pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
			return;
		}
	}
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "no next marker");
}

void CGameClient::ConDemoPrevMarker([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_DEMOPLAYBACK)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "not playing a demo");
		return;
	}
	const IDemoPlayer::CInfo *pInfo = pClient->DemoPlayer()->BaseInfo();
	for(int i = pInfo->m_NumTimelineMarkers - 1; i >= 0; i--)
	{
		if(pInfo->m_aTimelineMarkers[i] < pInfo->m_CurrentTick)
		{
			pClient->DemoPlayer()->SetPos(pInfo->m_aTimelineMarkers[i]);
			char aBuf[64];
			str_format(aBuf, sizeof(aBuf), "marker %d", i + 1);
			pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", aBuf);
			return;
		}
	}
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo", "no previous marker");
}

void CGameClient::ConServerInfo([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() == IClient::STATE_OFFLINE)
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "serverinfo", "not connected");
		return;
	}
	CServerInfo Info;
	pClient->Client()->GetServerInfo(&Info);
	char aBuf[512];
	str_format(aBuf, sizeof(aBuf), "name='%s' gametype='%s' map='%s' address=%s ping=%d players=%d/%d clients=%d/%d version='%s'",
		Info.m_aName, Info.m_aGameType, Info.m_aMap, Info.m_aAddress, Info.m_Latency,
		Info.m_NumPlayers, Info.m_MaxPlayers, Info.m_NumClients, Info.m_MaxClients, Info.m_aVersion);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "serverinfo", aBuf);
}

void CGameClient::ConDemoSpec([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pSelf = static_cast<CGameClient *>(pUserData);
	char aBuf[256];
	if(pSelf->Client()->State() != IClient::STATE_DEMOPLAYBACK || pSelf->DemoPlayer()->GetDemoType() != IDemoPlayer::DEMOTYPE_SERVER)
	{
		pSelf->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo_spec", "only available while playing a server demo");
		return;
	}

	if(pResult->NumArguments() == 1)
	{
		const char *pName = pResult->GetString(0);
		if(!str_comp_nocase(pName, "free") || !str_comp_nocase(pName, "off"))
		{
			pSelf->m_DemoSpecMode = SPEC_FREEVIEW;
			pSelf->m_DemoSpecID = -1;
			pSelf->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo_spec", "following the free view");
			return;
		}

		const int ID = (*pName >= '0' && *pName <= '9') ? str_toint(pName) : pSelf->GetClientID(pName);
		const CClientData *pTarget = ID >= 0 && ID < MAX_CLIENTS ? pSelf->GetClientData(ID) : 0;
		if(!pTarget || !pTarget->m_Active)
		{
			str_format(aBuf, sizeof(aBuf), "no active player '%s' in this demo", pName);
			pSelf->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo_spec", aBuf);
			return;
		}

		pSelf->m_DemoSpecMode = SPEC_PLAYER;
		pSelf->m_DemoSpecID = ID;
		str_format(aBuf, sizeof(aBuf), "following id=%d '%s'", ID, pTarget->m_aName);
		pSelf->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo_spec", aBuf);
		return;
	}

	const int Current = pSelf->m_DemoSpecMode;
	if(Current == SPEC_PLAYER && pSelf->m_DemoSpecID >= 0 && pSelf->GetClientData(pSelf->m_DemoSpecID))
		str_format(aBuf, sizeof(aBuf), "following id=%d '%s'", pSelf->m_DemoSpecID, pSelf->GetClientData(pSelf->m_DemoSpecID)->m_aName);
	else
		str_copy(aBuf, "following the free view", sizeof(aBuf));
	pSelf->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "demo_spec", aBuf);
}

void CGameClient::ConMapInfo([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	const char *pName = pClient->Client()->GetCurrentMapName();
	const char *pPath = pClient->Client()->GetCurrentMapPath();
	if(!pName[0])
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "mapinfo", "no map loaded");
		return;
	}
	int Size = -1;
	IOHANDLE File = pClient->Storage()->OpenFile(pPath, IOFLAG_READ, IStorage::TYPE_ALL);
	if(File)
	{
		io_seek(File, 0, IOSEEK_END);
		Size = io_tell(File);
		io_close(File);
	}
	char aBuf[256];
	const CMapItemLayerTilemap *pGameLayer = pClient->Layers()->GameLayer();
	if(Size >= 0 && pGameLayer)
		str_format(aBuf, sizeof(aBuf), "name='%s' path='%s' size=%d KiB tiles=%dx%d", pName, pPath, Size / 1024, pGameLayer->m_Width, pGameLayer->m_Height);
	else if(Size >= 0)
		str_format(aBuf, sizeof(aBuf), "name='%s' path='%s' size=%d KiB", pName, pPath, Size / 1024);
	else
		str_format(aBuf, sizeof(aBuf), "name='%s' path='%s'", pName, pPath);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "mapinfo", aBuf);
}

static const char *gs_apEntityNames[NUM_ENTITIES] = {
	"none", "spawn", "spawn_red", "spawn_blue", "flagstand_red", "flagstand_blue",
	"armor", "health", "shotgun", "grenade", "ninja", "laser"};

void CGameClient::ConMapStats([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	CLayers *pLayers = pClient->Layers();
	if(!pLayers || !pLayers->GameLayer())
	{
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_stats", "no map loaded");
		return;
	}

	const int NumItems = pLayers->NumItems();
	int aTypeCount[MAPITEMTYPE_SOUND + 1] = {0};
	for(int i = 0; i < NumItems; i++)
	{
		int Type = 0;
		int ID = 0;
		if(!pLayers->GetItem(i, &Type, &ID))
			continue;
		if(Type >= 0 && Type <= MAPITEMTYPE_SOUND)
			aTypeCount[Type]++;
	}

	char aBuf[256];
	str_format(aBuf, sizeof(aBuf), "items=%d groups=%d layers=%d images=%d envelopes=%d sounds=%d",
		NumItems, pLayers->NumGroups(), pLayers->NumLayers(), aTypeCount[MAPITEMTYPE_IMAGE],
		aTypeCount[MAPITEMTYPE_ENVELOPE], aTypeCount[MAPITEMTYPE_SOUND]);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_stats", aBuf);

	int EntityCount = 0;
	int aEntityCount[NUM_ENTITIES] = {0};
	int TotalTiles = 0;
	for(int i = 0; i < NumItems; i++)
	{
		int Type = 0;
		int ID = 0;
		CMapItemLayer *pLayer = (CMapItemLayer *)pLayers->GetItem(i, &Type, &ID);
		if(!pLayer || Type != MAPITEMTYPE_LAYER)
			continue;

		if(pLayer->m_Type == LAYERTYPE_TILES)
		{
			CMapItemLayerTilemap *pTilemap = (CMapItemLayerTilemap *)pLayer;
			const bool IsGameLayer = (pTilemap->m_Flags & TILESLAYERFLAG_GAME) != 0;
			CTile *pTiles = (CTile *)pLayers->GetData(pTilemap->m_Data);
			int SetTiles = 0;
			if(pTiles)
			{
				const int NumTiles = pTilemap->m_Width * pTilemap->m_Height;
				for(int t = 0; t < NumTiles; t++)
				{
					if(pTiles[t].m_Index == 0)
						continue;
					SetTiles++;
					if(!IsGameLayer || pTiles[t].m_Index < ENTITY_OFFSET)
						continue;
					const int EntityType = pTiles[t].m_Index - ENTITY_OFFSET;
					if(EntityType > 0 && EntityType < NUM_ENTITIES)
					{
						aEntityCount[EntityType]++;
						EntityCount++;
					}
				}
			}
			TotalTiles += SetTiles;
			str_format(aBuf, sizeof(aBuf), "tile layer %d%s: %dx%d tiles=%d", i, IsGameLayer ? " (game)" : "",
				pTilemap->m_Width, pTilemap->m_Height, SetTiles);
		}
		else if(pLayer->m_Type == LAYERTYPE_QUADS)
		{
			CMapItemLayerQuads *pQuads = (CMapItemLayerQuads *)pLayer;
			str_format(aBuf, sizeof(aBuf), "quad layer %d: quads=%d", i, pQuads->m_NumQuads);
		}
		else if(pLayer->m_Type == LAYERTYPE_SOUNDS)
		{
			CMapItemLayerSounds *pSounds = (CMapItemLayerSounds *)pLayer;
			str_format(aBuf, sizeof(aBuf), "sound layer %d: sounds=%d", i, pSounds->m_NumSources);
		}
		else
			continue;
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_stats", aBuf);
	}

	str_format(aBuf, sizeof(aBuf), "tiles=%d entities=%d", TotalTiles, EntityCount);
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_stats", aBuf);
	if(EntityCount)
	{
		char aTypes[192];
		aTypes[0] = '\0';
		for(int i = 1; i < NUM_ENTITIES; i++)
		{
			if(!aEntityCount[i])
				continue;
			char aPart[48];
			str_format(aPart, sizeof(aPart), "%s%s=%d", aTypes[0] ? " " : "", gs_apEntityNames[i], aEntityCount[i]);
			str_append(aTypes, aPart, sizeof(aTypes));
		}
		str_format(aBuf, sizeof(aBuf), "entity types: %s", aTypes);
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_stats", aBuf);
	}
}

static const char *gs_apInfoFieldNames[] = {"author", "version", "credits", "license"};

void CGameClient::RenderDemoTimeline()
{
	if(Client()->State() != IClient::STATE_DEMOPLAYBACK)
		return;
	if(m_pMenus->IsActive())
		return;

	const IDemoPlayer::CInfo *pInfo = DemoPlayer()->BaseInfo();
	if(!pInfo || pInfo->m_LastTick <= pInfo->m_FirstTick)
		return;
	const int Length = pInfo->m_LastTick - pInfo->m_FirstTick;

	Graphics()->MapScreen(0.0f, 0.0f, Graphics()->ScreenWidth(), Graphics()->ScreenHeight());
	const CUIRect Screen = *UI()->Screen();

	CUIRect Bar;
	Bar.w = Screen.w * 0.5f;
	Bar.h = 10.0f;
	Bar.x = (Screen.w - Bar.w) / 2.0f;
	Bar.y = 76.0f;

	char aPosition[16];
	char aLength[16];
	char aBuf[64];
	FormatDemoTicks(aPosition, sizeof(aPosition), pInfo->m_CurrentTick - pInfo->m_FirstTick);
	FormatDemoTicks(aLength, sizeof(aLength), Length);
	str_format(aBuf, sizeof(aBuf), "%s / %s  x%.2f%s", aPosition, aLength, pInfo->m_Speed, pInfo->m_Paused ? " (paused)" : "");
	CUIRect Label = Bar;
	Label.h = 16.0f;
	Label.y -= 19.0f;
	UI()->DoLabel(&Label, aBuf, 12.0f, TEXTALIGN_MC);

	const vec2 Mouse(UI()->MouseX(), UI()->MouseY());
	const bool Hovered = Bar.Inside(Mouse);
	Bar.Draw(vec4(0.0f, 0.0f, 0.0f, Hovered ? 0.55f : 0.4f), 4.0f);
	const float Progress = clamp((pInfo->m_CurrentTick - pInfo->m_FirstTick) / (float)Length, 0.0f, 1.0f);
	if(Progress > 0.0f)
	{
		CUIRect Fill = Bar;
		Fill.w = Bar.w * Progress;
		Fill.Draw(vec4(1.0f, 1.0f, 1.0f, 0.8f), 4.0f);
	}

	int HoveredMarker = -1;
	for(int i = 0; i < pInfo->m_NumTimelineMarkers; i++)
	{
		const float MarkerPos = clamp((pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick) / (float)Length, 0.0f, 1.0f);
		const float MarkerX = Bar.x + Bar.w * MarkerPos;
		const bool MarkerHovered = absolute(Mouse.x - MarkerX) <= 4.0f && Mouse.y >= Bar.y - 5.0f && Mouse.y <= Bar.y + Bar.h + 5.0f;
		if(MarkerHovered)
			HoveredMarker = i;
		CUIRect Marker;
		Marker.x = MarkerX - (MarkerHovered ? 2.0f : 1.0f);
		Marker.y = Bar.y - 3.0f;
		Marker.w = MarkerHovered ? 4.0f : 2.0f;
		Marker.h = Bar.h + 6.0f;
		Marker.Draw(vec4(1.0f, 0.8f, 0.2f, MarkerHovered ? 1.0f : 0.9f), 1.0f);
		if(MarkerHovered)
		{
			char aTime[16];
			char aMarker[32];
			FormatDemoTicks(aTime, sizeof(aTime), pInfo->m_aTimelineMarkers[i] - pInfo->m_FirstTick);
			str_format(aMarker, sizeof(aMarker), Localize("Marker %d: %s"), i + 1, aTime);
			UI()->DoTooltip(&pInfo->m_aTimelineMarkers[i], &Marker, aMarker);
		}
	}

	CUIRect Knob;
	Knob.w = 12.0f;
	Knob.h = 12.0f;
	Knob.x = Bar.x + Bar.w * Progress - Knob.w / 2.0f;
	Knob.y = Bar.y + Bar.h / 2.0f - Knob.h / 2.0f;
	Knob.Draw(vec4(1.0f, 1.0f, 1.0f, Hovered ? 1.0f : 0.85f), 6.0f);

	if(Hovered && HoveredMarker < 0)
	{
		char aTime[16];
		char aTooltip[32];
		const int HoveredTick = pInfo->m_FirstTick + (int)(clamp((Mouse.x - Bar.x) / Bar.w, 0.0f, 1.0f) * Length);
		FormatDemoTicks(aTime, sizeof(aTime), HoveredTick - pInfo->m_FirstTick);
		str_format(aTooltip, sizeof(aTooltip), "%s", aTime);
		static int s_TimelineTooltip;
		UI()->DoTooltip(&s_TimelineTooltip, &Bar, aTooltip);
	}

	if(Hovered && UI()->MouseButton(0))
	{
		if(HoveredMarker >= 0)
		{
			DemoPlayer()->SetPos(pInfo->m_aTimelineMarkers[HoveredMarker]);
			DemoPlayer()->Pause();
		}
		else
			DemoPlayer()->SetPos(clamp((Mouse.x - Bar.x) / Bar.w, 0.0f, 1.0f));
	}
}

void CGameClient::ConMapCheck([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	CLayers *pLayers = pClient->Layers();
	IConsole *pConsole = pClient->Console();
	if(!pLayers || !pLayers->GameLayer())
	{
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", "no map loaded");
		return;
	}

	const CMapItemLayerTilemap *pGameLayer = pLayers->GameLayer();
	const int GameWidth = pGameLayer->m_Width;
	const int GameHeight = pGameLayer->m_Height;
	int Errors = 0;
	int Warnings = 0;
	char aBuf[256];

	str_format(aBuf, sizeof(aBuf), "checking '%s'", pClient->Client()->GetCurrentMapName());
	pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);

	int ImageStart = 0;
	int NumImages = 0;
	pLayers->GetType(MAPITEMTYPE_IMAGE, &ImageStart, &NumImages);

	int GameLayers = 0;
	int Spawns = 0;
	int RedSpawns = 0;
	int BlueSpawns = 0;
	int RedFlagstands = 0;
	int BlueFlagstands = 0;

	const int NumItems = pLayers->NumItems();
	for(int i = 0; i < NumItems; i++)
	{
		int Type = 0;
		int ID = 0;
		const CMapItemLayer *pLayer = (const CMapItemLayer *)pLayers->GetItem(i, &Type, &ID);
		if(!pLayer)
			continue;

		if(Type == MAPITEMTYPE_INFO)
		{
			const CMapItemInfo *pInfo = (const CMapItemInfo *)pLayer;
			const int aOffsets[] = {pInfo->m_Author, pInfo->m_MapVersion, pInfo->m_Credits, pInfo->m_License};
			char aMissing[64];
			aMissing[0] = '\0';
			for(int f = 0; f < 4; f++)
			{
				const char *pValue = aOffsets[f] > 0 ? (const char *)pLayers->GetData(aOffsets[f]) : 0;
				if(pValue && *pValue)
					continue;
				if(aMissing[0])
					str_append(aMissing, ", ", sizeof(aMissing));
				str_append(aMissing, gs_apInfoFieldNames[f], sizeof(aMissing));
			}
			if(aMissing[0])
			{
				Warnings++;
				str_format(aBuf, sizeof(aBuf), "warning: map info is missing %s", aMissing);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}
		}
		else if(Type == MAPITEMTYPE_LAYER && pLayer->m_Type == LAYERTYPE_TILES)
		{
			const CMapItemLayerTilemap *pTilemap = (const CMapItemLayerTilemap *)pLayer;
			const CTile *pTiles = (const CTile *)pLayers->GetData(pTilemap->m_Data);
			if(!pTiles)
			{
				Errors++;
				str_format(aBuf, sizeof(aBuf), "error: tile layer %d has no tile data", i);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}
			else if(pTilemap->m_Flags & TILESLAYERFLAG_GAME)
			{
				GameLayers++;
				const int NumTiles = pTilemap->m_Width * pTilemap->m_Height;
				for(int t = 0; t < NumTiles; t++)
				{
					if(pTiles[t].m_Index < ENTITY_OFFSET)
						continue;
					switch(pTiles[t].m_Index - ENTITY_OFFSET)
					{
					case ENTITY_SPAWN: Spawns++; break;
					case ENTITY_SPAWN_RED: RedSpawns++; break;
					case ENTITY_SPAWN_BLUE: BlueSpawns++; break;
					case ENTITY_FLAGSTAND_RED: RedFlagstands++; break;
					case ENTITY_FLAGSTAND_BLUE: BlueFlagstands++; break;
					}
				}
			}
			else if(pTilemap->m_Width != GameWidth || pTilemap->m_Height != GameHeight)
			{
				Warnings++;
				str_format(aBuf, sizeof(aBuf), "warning: tile layer %d is %dx%d but the game layer is %dx%d",
					i, pTilemap->m_Width, pTilemap->m_Height, GameWidth, GameHeight);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}

			if(pTilemap->m_Image >= NumImages)
			{
				Errors++;
				str_format(aBuf, sizeof(aBuf), "error: tile layer %d uses image %d of %d", i, pTilemap->m_Image, NumImages);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}
		}
		else if(Type == MAPITEMTYPE_LAYER && pLayer->m_Type == LAYERTYPE_QUADS)
		{
			const CMapItemLayerQuads *pQuads = (const CMapItemLayerQuads *)pLayer;
			if(pQuads->m_NumQuads > 0 && !pLayers->GetData(pQuads->m_Data))
			{
				Errors++;
				str_format(aBuf, sizeof(aBuf), "error: quad layer %d has no quad data", i);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}
			if(pQuads->m_Image >= NumImages)
			{
				Errors++;
				str_format(aBuf, sizeof(aBuf), "error: quad layer %d uses image %d of %d", i, pQuads->m_Image, NumImages);
				pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
			}
		}
	}

	if(GameLayers != 1)
	{
		Errors++;
		str_format(aBuf, sizeof(aBuf), "error: expected one game layer, found %d", GameLayers);
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
	}
	if(Spawns + RedSpawns + BlueSpawns == 0)
	{
		Errors++;
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", "error: no spawn points");
	}
	else
	{
		str_format(aBuf, sizeof(aBuf), "spawns=%d+%d+%d flagstands=%d+%d", Spawns, RedSpawns, BlueSpawns, RedFlagstands, BlueFlagstands);
		pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
	}

	str_format(aBuf, sizeof(aBuf), "%d error%s, %d warning%s", Errors, Errors == 1 ? "" : "s", Warnings, Warnings == 1 ? "" : "s");
	pConsole->Print(IConsole::OUTPUT_LEVEL_STANDARD, "map_check", aBuf);
}

void CGameClient::ConPlayers([[maybe_unused]] IConsole::IResult *pResult, void *pUserData)
{
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	static array<int> s_aIDs;
	pClient->CollectActiveTeeIDs(s_aIDs);
	char aBuf[256];
	char aCount[32];
	str_format(aCount, sizeof(aCount), "%d players", s_aIDs.size());
	pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "players", aCount);
	for(int k = 0; k < s_aIDs.size(); k++)
	{
		const int ID = s_aIDs[k];
		const CGameClient::CClientData *pData = pClient->GetClientData(ID);
		const CNetObj_TeeInfo *pInfo = pClient->GetTeeInfo(ID);
		if(!pData || !pInfo)
			continue;
		const char *pTeam = "game";
		if(pData->m_Team == TEAM_SPECTATORS)
			pTeam = "spec";
		else if((pClient->m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS) && pData->m_Team == TEAM_RED)
			pTeam = "red";
		else if((pClient->m_GameInfo.m_GameFlags & GAMEFLAG_TEAMS) && pData->m_Team == TEAM_BLUE)
			pTeam = "blue";
		str_format(aBuf, sizeof(aBuf), "[%d] name='%s' clan='%s' team=%s score=%d ping=%d",
			ID, pData->m_aName, pData->m_aClan, pTeam, pInfo->m_Score, (pInfo->m_LatencyAndCountry >> 16) & 0xffff);
		pClient->Console()->Print(IConsole::OUTPUT_LEVEL_STANDARD, "players", aBuf);
	}
}

void CGameClient::ConchainSkinChange(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() == IClient::STATE_ONLINE && pResult->NumArguments())
		pClient->SendSkinChange();
}

void CGameClient::ConchainFriendUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	for(int k = 0; k < pClient->m_aTeeIDs.size(); ++k)
	{
		const int i = pClient->m_aTeeIDs[k];
		pClient->m_aClients[i].m_Friend = pClient->Friends()->IsFriend(pClient->m_aClients[i].m_aName, pClient->m_aClients[i].m_aClan, true);
	}
}

void CGameClient::ConchainBlacklistUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	for(int k = 0; k < pClient->m_aTeeIDs.size(); ++k)
	{
		const int i = pClient->m_aTeeIDs[k];
		pClient->m_aClients[i].m_ChatIgnore = pClient->Blacklist()->IsIgnored(pClient->m_aClients[i].m_aName, pClient->m_aClients[i].m_aClan, true);
	}
}

void CGameClient::ConchainXmasHatUpdate(IConsole::IResult *pResult, void *pUserData, IConsole::FCommandCallback pfnCallback, void *pCallbackUserData)
{
	pfnCallback(pResult, pCallbackUserData);
	CGameClient *pClient = static_cast<CGameClient *>(pUserData);
	if(pClient->Client()->State() != IClient::STATE_ONLINE)
		return;

	for(int k = 0; k < pClient->m_aTeeIDs.size(); ++k)
	{
		const int i = pClient->m_aTeeIDs[k];
		pClient->m_aClients[i].UpdateRenderInfo(pClient, i, true);
	}
}

IGameClient *CreateGameClient()
{
	return new CGameClient();
}
