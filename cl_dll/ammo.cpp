/***
*
*	Copyright (c) 1996-2002, Valve LLC. All rights reserved.
*	
*	This product contains software technology licensed from Id 
*	Software, Inc. ("Id Technology").  Id Technology (c) 1996 Id Software, Inc. 
*	All Rights Reserved.
*
*   Use, distribution, and modification of this source code and/or resulting
*   object code is restricted to non-commercial enhancements to products from
*   Valve LLC.  All other use, distribution, or modification is prohibited
*   without written permission from Valve LLC.
*
****/
//
// Ammo.cpp
//
// implementation of CHudAmmo class
//

#include "hud.h"
#include "cl_util.h"
#include "parsemsg.h"
#include "pm_shared.h"
#include "cdll_int.h"
#include "triangleapi.h"

#include <string.h>
#include <stdio.h>

#include "ammohistory.h"
#include "vgui_TeamFortressViewport.h"

WEAPON *gpActiveSel;	// NULL means off, 1 means just the menu bar, otherwise
						// this points to the active weapon menu item
WEAPON *gpLastSel;		// Last weapon menu selection 

client_sprite_t *GetSpriteList(client_sprite_t *pList, const char *psz, int iRes, int iCount);

WeaponsResource gWR;

int g_weaponselect = 0;

//
// Authentic PS2 crosshairs from the PS2-to-PC port. The sprite is optional:
// a standard Half-Life installation without it keeps the untouched PC
// crosshairs. Its frame layout is the same as the PC 640 crosshairs atlas,
// so only the sprite handle is swapped; all rectangles stay in weapon_*.txt.
//
// Important: HSPRITE handles are invalidated on every level change. The cache
// must be reset in VidInit() so weapons reload a fresh handle for the new map.
//
static const char *PS2_CROSSHAIR_SPRITE = "sprites/ps2_crosshairs.spr";
static HSPRITE g_hPs2Crosshairs = 0;
static bool g_bPs2CrosshairsChecked = false;
// PS2 autoaim reticle is a separate 34x34 tile (lock.spr), not part of the
// crosshairs atlas. Converted for Xash3D transparency.
static const char *PS2_AUTOAIM_SPRITE = "sprites/lock.spr";
static HSPRITE g_hPs2Autoaim = 0;
static bool g_bPs2AutoaimChecked = false;
// Global variables for PS2 autoaim rhombus (to be drawn in Draw() for additive blending)
static HSPRITE g_hPs2Rhombus = 0;
static wrect_t g_rcPs2Rhombus = {0,};
static int g_iPs2RhombusColor[3] = {0,};
static bool g_bPs2RhombusActive = false;
static cvar_t *g_pCvarPs2Crosshair2x = NULL;

// PS2 target lock variables (from input.cpp) - used for rhombus positioning
extern bool s_bPs2TargetLock;
extern float s_flPs2TargetX;
extern float s_flPs2TargetY;
extern float s_flPs2TargetBottomZ;
extern float s_flPs2TargetTopZ;

// PS2 autoaim rhombus: camera state captured in V_CalcRefdef (view.cpp) so
// the rhombus can be positioned like the engine crosshair (crosshairangle +
// view angles) when there is no server lock-on target.
extern vec3_t g_vecPs2CrosshairAngle;
extern vec3_t g_vecPs2ViewAngles;
extern vec3_t g_vecPs2ViewOrg;

static void PS2_ResetCrosshairs( void )
{
	g_hPs2Crosshairs = 0;
	g_bPs2CrosshairsChecked = false;
	g_hPs2Autoaim = 0;
	g_bPs2AutoaimChecked = false;
}

static void PS2_ResetRhombus( void )
{
	g_hPs2Rhombus = 0;
	g_rcPs2Rhombus = {0,};
	g_iPs2RhombusColor[0] = 0;
	g_iPs2RhombusColor[1] = 0;
	g_iPs2RhombusColor[2] = 0;
	g_bPs2RhombusActive = false;
}

static HSPRITE PS2_LoadAutoaim( void )
{
	if( !g_bPs2AutoaimChecked )
	{
		g_bPs2AutoaimChecked = true;
		g_hPs2Autoaim = 0;

		int iLength = 0;
		byte *pbuf = gEngfuncs.COM_LoadFile( PS2_AUTOAIM_SPRITE, 0, &iLength );
		if( pbuf && iLength > 0 )
		{
			gEngfuncs.COM_FreeFile( pbuf );
			g_hPs2Autoaim = SPR_Load( PS2_AUTOAIM_SPRITE );
		}
	}

	return g_hPs2Autoaim;
}

// Apply the PS2 autoaim reticle for the active weapon. Weapons whose PC
// sprite table has no autoaim entry (or no crosshair entry at all, such as
// weapon_crowbar) still get the 34x34 lock.spr reticle. State: 2 = enemy,
// 3 = ally, anything else = HUD colour.
// Note: Stores rhombus state in globals (to be drawn in Draw() with SPR_DrawAdditive)
// and clears the standard crosshair when active.
static void PS2_ApplyAutoaimCrosshair( WEAPON *pWeapon, int iState )
{
	wrect_t nullrc = {0,};
	HSPRITE hAutoaim = 0;
	wrect_t rcAutoaim = {0,};

	if( pWeapon && pWeapon->hAutoaim )
	{
		hAutoaim = pWeapon->hAutoaim;
		rcAutoaim = pWeapon->rcAutoaim;
	}

	if( !hAutoaim )
	{
		hAutoaim = PS2_LoadAutoaim();
		if( hAutoaim )
		{
			rcAutoaim.left = 0;
			rcAutoaim.top = 0;
			rcAutoaim.right = 34;
			rcAutoaim.bottom = 34;
		}
	}

	if( !hAutoaim )
	{
		SetCrosshair( 0, nullrc, 0, 0, 0 );
		g_bPs2RhombusActive = false;
		return;
	}

	int r, g, b;
	if( iState == 3 )
	{
		r = 0; g = 255; b = 0;
	}
	else if( iState == 2 )
	{
		r = 192; g = 0; b = 0;
	}
	else
	{
		UnpackRGB( r, g, b, g_iHudColor );
	}

	// Store rhombus state for drawing in Draw()
	g_hPs2Rhombus = hAutoaim;
	g_rcPs2Rhombus = rcAutoaim;
	g_iPs2RhombusColor[0] = r;
	g_iPs2RhombusColor[1] = g;
	g_iPs2RhombusColor[2] = b;
	g_bPs2RhombusActive = true;

	// Clear the standard crosshair (engine will draw it, but we want only rhombus)
	SetCrosshair( 0, nullrc, 0, 0, 0 );
}

static HSPRITE PS2_LoadCrosshairs( void )
{
	if( !g_bPs2CrosshairsChecked )
	{
		g_bPs2CrosshairsChecked = true;
		g_hPs2Crosshairs = 0;

		int iLength = 0;
		byte *pbuf = gEngfuncs.COM_LoadFile( PS2_CROSSHAIR_SPRITE, 0, &iLength );
		if( pbuf && iLength > 0 )
		{
			gEngfuncs.COM_FreeFile( pbuf );
			g_hPs2Crosshairs = SPR_Load( PS2_CROSSHAIR_SPRITE );
		}
	}

	return g_hPs2Crosshairs;
}

void WeaponsResource::LoadAllWeaponSprites( void )
{
	for( int i = 0; i < MAX_WEAPONS; i++ )
	{
		if( rgWeapons[i].iId )
			LoadWeaponSprites( &rgWeapons[i] );
	}
}

int WeaponsResource::CountAmmo( int iId ) 
{ 
	if( iId < 0 )
		return 0;

	return riAmmo[iId];
}

int WeaponsResource::HasAmmo( WEAPON *p )
{
	if( !p )
		return FALSE;

	// weapons with no max ammo can always be selected
	if( p->iMax1 == -1 )
		return TRUE;

	return ( p->iAmmoType == -1 ) || p->iClip > 0 || CountAmmo( p->iAmmoType ) 
		|| CountAmmo( p->iAmmo2Type ) || ( p->iFlags & WEAPON_FLAGS_SELECTONEMPTY );
}

void WeaponsResource::LoadWeaponSprites( WEAPON *pWeapon )
{
	int i, iRes;
	HSPRITE hPs2Crosshairs = PS2_LoadCrosshairs();
	HSPRITE hPs2Autoaim = PS2_LoadAutoaim();

	iRes = GetSpriteRes( ScreenWidth, ScreenHeight );
	// The PS2 atlas has the same rects as the 640 PC atlas. Force that
	// resolution for crosshair lookups on HD displays when it is installed.
	int iCrosshairRes = hPs2Crosshairs ? 640 : iRes;

	char sz[256];

	if( !pWeapon )
		return;

	memset( &pWeapon->rcActive, 0, sizeof(wrect_t) );
	memset( &pWeapon->rcInactive, 0, sizeof(wrect_t) );
	memset( &pWeapon->rcAmmo, 0, sizeof(wrect_t) );
	memset( &pWeapon->rcAmmo2, 0, sizeof(wrect_t) );
	pWeapon->hInactive = 0;
	pWeapon->hActive = 0;
	pWeapon->hAmmo = 0;
	pWeapon->hAmmo2 = 0;

	sprintf( sz, "sprites/%s.txt", pWeapon->szName );
	client_sprite_t *pList = SPR_GetList( sz, &i );

	if( !pList )
		return;

	client_sprite_t *p;

	p = GetSpriteList( pList, "crosshair", iCrosshairRes, i );
	if( p )
	{
		if( hPs2Crosshairs )
			pWeapon->hCrosshair = hPs2Crosshairs;
		else
		{
			sprintf( sz, "sprites/%s.spr", p->szSprite );
			pWeapon->hCrosshair = SPR_Load( sz );
		}
		pWeapon->rcCrosshair = p->rc;
	}
	else
		pWeapon->hCrosshair = 0;

	p = GetSpriteList( pList, "autoaim", iCrosshairRes, i );
	if( p )
	{
		if( hPs2Autoaim )
		{
			pWeapon->hAutoaim = hPs2Autoaim;
			pWeapon->rcAutoaim.left = 0;
			pWeapon->rcAutoaim.top = 0;
			pWeapon->rcAutoaim.right = 34;
			pWeapon->rcAutoaim.bottom = 34;
		}
		else if( hPs2Crosshairs )
		{
			pWeapon->hAutoaim = hPs2Crosshairs;
			pWeapon->rcAutoaim = p->rc;
		}
		else
		{
			sprintf( sz, "sprites/%s.spr", p->szSprite );
			pWeapon->hAutoaim = SPR_Load( sz );
			pWeapon->rcAutoaim = p->rc;
		}
	}
	else
		pWeapon->hAutoaim = 0;

	p = GetSpriteList( pList, "zoom", iCrosshairRes, i );
	if( p )
	{
		if( hPs2Crosshairs )
			pWeapon->hZoomedCrosshair = hPs2Crosshairs;
		else
		{
			sprintf( sz, "sprites/%s.spr", p->szSprite );
			pWeapon->hZoomedCrosshair = SPR_Load( sz );
		}
		pWeapon->rcZoomedCrosshair = p->rc;
	}
	else
	{
		pWeapon->hZoomedCrosshair = pWeapon->hCrosshair; //default to non-zoomed crosshair
		pWeapon->rcZoomedCrosshair = pWeapon->rcCrosshair;
	}

	p = GetSpriteList( pList, "zoom_autoaim", iCrosshairRes, i );
	if( p )
	{
		if( hPs2Crosshairs )
			pWeapon->hZoomedAutoaim = hPs2Crosshairs;
		else
		{
			sprintf( sz, "sprites/%s.spr", p->szSprite );
			pWeapon->hZoomedAutoaim = SPR_Load( sz );
		}
		pWeapon->rcZoomedAutoaim = p->rc;
	}
	else
	{
		pWeapon->hZoomedAutoaim = pWeapon->hZoomedCrosshair;  //default to zoomed crosshair
		pWeapon->rcZoomedAutoaim = pWeapon->rcZoomedCrosshair;
	}

	p = GetSpriteList( pList, "weapon", iRes, i );
	if( p )
	{
		sprintf( sz, "sprites/%s.spr", p->szSprite );
		pWeapon->hInactive = SPR_Load( sz );
		pWeapon->rcInactive = p->rc;

		gHR.iHistoryGap = Q_max( gHR.iHistoryGap, pWeapon->rcActive.bottom - pWeapon->rcActive.top );
	}
	else
		pWeapon->hInactive = 0;

	p = GetSpriteList( pList, "weapon_s", iRes, i );
	if( p )
	{
		sprintf( sz, "sprites/%s.spr", p->szSprite );
		pWeapon->hActive = SPR_Load( sz );
		pWeapon->rcActive = p->rc;
	}
	else
		pWeapon->hActive = 0;

	p = GetSpriteList( pList, "ammo", iRes, i );
	if( p )
	{
		sprintf( sz, "sprites/%s.spr", p->szSprite );
		pWeapon->hAmmo = SPR_Load( sz );
		pWeapon->rcAmmo = p->rc;

		gHR.iHistoryGap = Q_max( gHR.iHistoryGap, pWeapon->rcActive.bottom - pWeapon->rcActive.top );
	}
	else
		pWeapon->hAmmo = 0;

	p = GetSpriteList( pList, "ammo2", iRes, i );
	if( p )
	{
		sprintf( sz, "sprites/%s.spr", p->szSprite );
		pWeapon->hAmmo2 = SPR_Load( sz );
		pWeapon->rcAmmo2 = p->rc;

		gHR.iHistoryGap = Q_max( gHR.iHistoryGap, pWeapon->rcActive.bottom - pWeapon->rcActive.top );
	}
	else
		pWeapon->hAmmo2 = 0;
}

// Returns the first weapon for a given slot.
WEAPON *WeaponsResource::GetFirstPos( int iSlot )
{
	WEAPON *pret = NULL;

	for( int i = 0; i < MAX_WEAPON_POSITIONS; i++ )
	{
		if ( rgSlots[iSlot][i] && HasAmmo( rgSlots[iSlot][i] ) )
		{
			pret = rgSlots[iSlot][i];
			break;
		}
	}

	return pret;
}

WEAPON* WeaponsResource::GetNextActivePos( int iSlot, int iSlotPos )
{
	if ( iSlotPos >= MAX_WEAPON_POSITIONS || iSlot >= MAX_WEAPON_SLOTS )
		return NULL;

	WEAPON *p = gWR.rgSlots[iSlot][iSlotPos + 1];
	
	if ( !p || !gWR.HasAmmo( p ) )
		return GetNextActivePos( iSlot, iSlotPos + 1 );

	return p;
}

int giBucketHeight, giBucketWidth, giABHeight, giABWidth; // Ammo Bar width and height

HSPRITE ghsprBuckets;					// Sprite for top row of weapons menu

DECLARE_MESSAGE( m_Ammo, CurWeapon )	// Current weapon and clip
DECLARE_MESSAGE( m_Ammo, WeaponList )	// new weapon type
DECLARE_MESSAGE( m_Ammo, AmmoX )		// update known ammo type's count
DECLARE_MESSAGE( m_Ammo, AmmoPickup )	// flashes an ammo pickup record
DECLARE_MESSAGE( m_Ammo, WeapPickup )    // flashes a weapon pickup record
DECLARE_MESSAGE( m_Ammo, HideWeapon )	// hides the weapon, ammo, and crosshair displays temporarily
DECLARE_MESSAGE( m_Ammo, ItemPickup )

DECLARE_COMMAND( m_Ammo, Slot1 )
DECLARE_COMMAND( m_Ammo, Slot2 )
DECLARE_COMMAND( m_Ammo, Slot3 )
DECLARE_COMMAND( m_Ammo, Slot4 )
DECLARE_COMMAND( m_Ammo, Slot5 )
DECLARE_COMMAND( m_Ammo, Slot6 )
DECLARE_COMMAND( m_Ammo, Slot7 )
DECLARE_COMMAND( m_Ammo, Slot8 )
DECLARE_COMMAND( m_Ammo, Slot9 )
DECLARE_COMMAND( m_Ammo, Slot10 )
DECLARE_COMMAND( m_Ammo, Close )
DECLARE_COMMAND( m_Ammo, NextWeapon )
DECLARE_COMMAND( m_Ammo, PrevWeapon )
DECLARE_COMMAND( m_Ammo, NextSlot )
DECLARE_COMMAND( m_Ammo, PrevSlot )

// width of ammo fonts
#define AMMO_SMALL_WIDTH 10
#define AMMO_LARGE_WIDTH 20

#define HISTORY_DRAW_TIME	"5"

int CHudAmmo::Init( void )
{
	gHUD.AddHudElem( this );

	HOOK_MESSAGE( CurWeapon );
	HOOK_MESSAGE( WeaponList );
	HOOK_MESSAGE( AmmoPickup );
	HOOK_MESSAGE( WeapPickup );
	HOOK_MESSAGE( ItemPickup );
	HOOK_MESSAGE( HideWeapon );
	HOOK_MESSAGE( AmmoX );

	HOOK_COMMAND( "slot1", Slot1 );
	HOOK_COMMAND( "slot2", Slot2 );
	HOOK_COMMAND( "slot3", Slot3 );
	HOOK_COMMAND( "slot4", Slot4 );
	HOOK_COMMAND( "slot5", Slot5 );
	HOOK_COMMAND( "slot6", Slot6 );
	HOOK_COMMAND( "slot7", Slot7 );
	HOOK_COMMAND( "slot8", Slot8 );
	HOOK_COMMAND( "slot9", Slot9 );
	HOOK_COMMAND( "slot10", Slot10 );
	HOOK_COMMAND( "cancelselect", Close );
	HOOK_COMMAND( "invnext", NextWeapon );
	HOOK_COMMAND( "invprev", PrevWeapon );
	HOOK_COMMAND( "ps2_slotnext", NextSlot );
	HOOK_COMMAND( "ps2_slotprev", PrevSlot );

	Reset();

	CVAR_CREATE( "hud_drawhistory_time", HISTORY_DRAW_TIME, 0 );
	CVAR_CREATE( "hud_fastswitch", "0", FCVAR_ARCHIVE );		// controls whether or not weapons can be selected in one keypress

	bool bHasPs2Assets = ( PS2_LoadCrosshairs() != 0 || PS2_LoadAutoaim() != 0 );
	const char *pszGameDir = gEngfuncs.pfnGetGameDirectory();
	if( pszGameDir && !stricmp( pszGameDir, "decay" ) )
		bHasPs2Assets = true;
	g_pCvarPs2Crosshair2x = CVAR_CREATE( "cl_ps2_crosshair_2x", bHasPs2Assets ? "1" : "0", FCVAR_ARCHIVE );

	m_iFlags |= HUD_ACTIVE; //!!!

	gWR.Init();
	gHR.Init();

	return 1;
}

void CHudAmmo::Reset( void )
{
	m_fFade = 0;
	m_iFlags |= HUD_ACTIVE; //!!!

	gpActiveSel = NULL;
	gHUD.m_iHideHUDDisplay = 0;

	gWR.Reset();
	gHR.Reset();

	//VidInit();
	wrect_t nullrc = {0,};
	SetCrosshair( 0, nullrc, 0, 0, 0 ); // reset crosshair
	m_pWeapon = NULL; // reset last weapon
}

int CHudAmmo::VidInit( void )
{
	// Load sprites for buckets (top row of weapon menu)
	m_HUD_bucket0 = gHUD.GetSpriteIndex( "bucket1" );
	m_HUD_selection = gHUD.GetSpriteIndex( "selection" );

	ghsprBuckets = gHUD.GetSprite( m_HUD_bucket0 );
	giBucketWidth = gHUD.GetSpriteRect( m_HUD_bucket0 ).right - gHUD.GetSpriteRect( m_HUD_bucket0 ).left;
	giBucketHeight = gHUD.GetSpriteRect( m_HUD_bucket0 ).bottom - gHUD.GetSpriteRect( m_HUD_bucket0 ).top;

	gHR.iHistoryGap = gHUD.GetSpriteRect( m_HUD_bucket0 ).bottom - gHUD.GetSpriteRect( m_HUD_bucket0 ).top;

	// PS2 crosshair sprite handle is invalid after a level change: reset and reload.
	PS2_ResetCrosshairs();
	PS2_ResetRhombus();

	// Reset PS2 rhombus state
	g_hPs2Rhombus = 0;
	g_rcPs2Rhombus = {0,};
	g_iPs2RhombusColor[0] = 0;
	g_iPs2RhombusColor[1] = 0;
	g_iPs2RhombusColor[2] = 0;
	g_bPs2RhombusActive = false;

	// If we've already loaded weapons, let's get new sprites
	gWR.LoadAllWeaponSprites();

	// Re-apply autoaim reticle for the current weapon immediately so it is
	// visible right after map load (without waiting for the first state update).
	if( m_pWeapon && !( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		PS2_ApplyAutoaimCrosshair( m_pWeapon, 1 );

	const int res = GetSpriteRes( ScreenWidth, ScreenHeight );
	int factor;
	if( res >= 2560 )
		factor = 4;
	else if( res >= 1280 )
		factor = 3;
	else if( res >= 640 )
		factor = 2;
	else
		factor = 1;

	giABWidth = 10 * factor;
	giABHeight = 2 * factor;

	return 1;
}

//
// Think:
//  Used for selection of weapon menu item.
//
void CHudAmmo::Think( void )
{
	if( gHUD.m_fPlayerDead )
		return;

	if( gHUD.m_iWeaponBits != gWR.iOldWeaponBits )
	{
		gWR.iOldWeaponBits = gHUD.m_iWeaponBits;

		for( int i = MAX_WEAPONS-1; i > 0; i-- )
		{
			WEAPON *p = gWR.GetWeapon( i );

			if( p && p->iId )
			{
				if( gHUD.m_iWeaponBits & ( 1 << p->iId ) )
					gWR.PickupWeapon( p );
				else
					gWR.DropWeapon( p );
			}
		}
	}

	if( !gpActiveSel )
		return;

	// has the player selected one?
	if( gHUD.m_iKeyBits & IN_ATTACK )
	{
		if( gpActiveSel != (WEAPON *) 1 )
		{
			ServerCmd( gpActiveSel->szName );
			g_weaponselect = gpActiveSel->iId;
		}

		gpLastSel = gpActiveSel;
		gpActiveSel = NULL;
		gHUD.m_iKeyBits &= ~IN_ATTACK;

		PlaySound( "common/wpn_select.wav", 1 );
	}

}

//
// Helper function to return a Ammo pointer from id
//
HSPRITE* WeaponsResource::GetAmmoPicFromWeapon( int iAmmoId, wrect_t& rect )
{
	for( int i = 0; i < MAX_WEAPONS; i++ )
	{
		if( rgWeapons[i].iAmmoType == iAmmoId )
		{
			rect = rgWeapons[i].rcAmmo;
			return &rgWeapons[i].hAmmo;
		}
		else if( rgWeapons[i].iAmmo2Type == iAmmoId )
		{
			rect = rgWeapons[i].rcAmmo2;
			return &rgWeapons[i].hAmmo2;
		}
	}

	return NULL;
}

// Menu Selection Code
void WeaponsResource::SelectSlot( int iSlot, int fAdvance, int iDirection )
{
	if( gHUD.m_Menu.m_fMenuDisplayed && ( fAdvance  == FALSE ) && ( iDirection == 1 ) )	
	{
		// menu is overriding slot use commands
		gHUD.m_Menu.SelectMenuItem( iSlot + 1 );  // slots are one off the key numbers
		return;
	}

	if( iSlot > MAX_WEAPON_SLOTS )
		return;

	if( gHUD.m_fPlayerDead || gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) )
		return;

	if ( !( gHUD.m_iWeaponBits & ( 1 << ( WEAPON_SUIT ) ) ) )
		return;

	if( ! ( gHUD.m_iWeaponBits & ~( 1 << ( WEAPON_SUIT ) ) ) )
		return;

	WEAPON *p = NULL;
	bool fastSwitch = CVAR_GET_FLOAT( "hud_fastswitch" ) != 0;

	if ( ( gpActiveSel == NULL ) || ( gpActiveSel == (WEAPON *) 1 ) || ( iSlot != gpActiveSel->iSlot ) )
	{
		PlaySound( "common/wpn_hudon.wav", 1 );
		p = GetFirstPos( iSlot );

		if ( p && fastSwitch ) // check for fast weapon switch mode
		{
			// if fast weapon switch is on, then weapons can be selected in a single keypress
			// but only if there is only one item in the bucket
			WEAPON *p2 = GetNextActivePos( p->iSlot, p->iSlotPos );
			if ( !p2 )
			{
				// only one active item in bucket, so change directly to weapon
				ServerCmd( p->szName );
				g_weaponselect = p->iId;
				return;
			}
		}
	}
	else
	{
		PlaySound( "common/wpn_moveselect.wav", 1 );
		if ( gpActiveSel )
			p = GetNextActivePos( gpActiveSel->iSlot, gpActiveSel->iSlotPos );
		if ( !p )
			p = GetFirstPos( iSlot );
	}

	
	if ( !p )  // no selection found
	{
		// just display the weapon list, unless fastswitch is on just ignore it
		if ( !fastSwitch )
			gpActiveSel = (WEAPON *)1;
		else
			gpActiveSel = NULL;
	}
	else 
		gpActiveSel = p;
}

//------------------------------------------------------------------------
// Message Handlers
//------------------------------------------------------------------------

//
// AmmoX  -- Update the count of a known type of ammo
// 
int CHudAmmo::MsgFunc_AmmoX( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );

	int iIndex = READ_BYTE();
	int iCount = READ_BYTE();

	gWR.SetAmmo( iIndex, abs( iCount ) );

	return 1;
}

int CHudAmmo::MsgFunc_AmmoPickup( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	int iIndex = READ_BYTE();
	int iCount = READ_BYTE();

	// Add ammo to the history
	gHR.AddToHistory( HISTSLOT_AMMO, iIndex, abs( iCount ) );

	return 1;
}

int CHudAmmo::MsgFunc_WeapPickup( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	int iIndex = READ_BYTE();

	// Add the weapon to the history
	gHR.AddToHistory( HISTSLOT_WEAP, iIndex );

	return 1;
}

int CHudAmmo::MsgFunc_ItemPickup( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	const char *szName = READ_STRING();

	// Add the weapon to the history
	gHR.AddToHistory( HISTSLOT_ITEM, szName );

	return 1;
}

int CHudAmmo::MsgFunc_HideWeapon( const char *pszName, int iSize, void *pbuf )
{
	wrect_t nullrc = {0,};

	BEGIN_READ( pbuf, iSize );
	
	gHUD.m_iHideHUDDisplay = READ_BYTE();

	if( gEngfuncs.IsSpectateOnly() )
		return 1;

	if( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) )
	{
		gpActiveSel = NULL;
		SetCrosshair( 0, nullrc, 0, 0, 0 );
	}
	else
	{
		PS2_ApplyAutoaimCrosshair( m_pWeapon, 1 );
	}

	return 1;
}

// 
//  CurWeapon: Update hud state with the current weapon and clip count. Ammo
//  counts are updated with AmmoX. Server assures that the Weapon ammo type 
//  numbers match a real ammo type.
//
int CHudAmmo::MsgFunc_CurWeapon( const char *pszName, int iSize, void *pbuf )
{
	wrect_t nullrc = {0,};

	BEGIN_READ( pbuf, iSize );

	int iState = READ_BYTE();
	int iId = READ_CHAR();
	int iClip = READ_CHAR();

	// Is player dead? (PS2 sends -1/-1 and clears the crosshair)
	if( ( iId == -1 ) && ( iClip == -1 ) )
	{
		SetCrosshair( 0, nullrc, 0, 0, 0 );
		m_pWeapon = NULL;
		gpActiveSel = NULL;
		if( g_iUser1 != OBS_IN_EYE )
			gHUD.m_fPlayerDead = TRUE;
		return 1;
	}

	if( g_iUser1 != OBS_IN_EYE )
		gHUD.m_fPlayerDead = FALSE;

	if( iId < 1 )
	{
		SetCrosshair( 0, nullrc, 0, 0, 0 );
		// Clear out the weapon so we don't keep drawing the last active weapon's ammo. - Solokiller
		m_pWeapon = 0;
		return 0;
	}

	WEAPON *pWeapon = gWR.GetWeapon( iId );

	if( !pWeapon )
		return 0;

	if( iClip < -1 )
		pWeapon->iClip = abs( iClip );
	else
		pWeapon->iClip = iClip;

	if( iState == 0 )	// we're not the current weapon, so update no more
		return 1;

	m_pWeapon = pWeapon;

	if( !( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
	{
		// Fall back to lock.spr for active weapons without their own
		// crosshair/autoaim entry (notably weapon_crowbar).
		PS2_ApplyAutoaimCrosshair( m_pWeapon, iState );
	}

	m_fFade = 200.0f; //!!!
	m_iFlags |= HUD_ACTIVE;
	
	return 1;
}

//
// WeaponList -- Tells the hud about a new weapon type.
//
int CHudAmmo::MsgFunc_WeaponList( const char *pszName, int iSize, void *pbuf )
{
	BEGIN_READ( pbuf, iSize );
	
	WEAPON Weapon;

	strlcpy( Weapon.szName, READ_STRING(), sizeof( Weapon.szName ));

	Weapon.iAmmoType = (int)READ_CHAR();	
	
	Weapon.iMax1 = READ_BYTE();
	if( Weapon.iMax1 == 255 )
		Weapon.iMax1 = -1;

	Weapon.iAmmo2Type = READ_CHAR();
	Weapon.iMax2 = READ_BYTE();
	if( Weapon.iMax2 == 255 )
		Weapon.iMax2 = -1;

	Weapon.iSlot = READ_CHAR();
	Weapon.iSlotPos = READ_CHAR();
	Weapon.iId = READ_CHAR();
	Weapon.iFlags = READ_BYTE();
	Weapon.iClip = 0;

	if( Weapon.iId < 0 || Weapon.iId >= MAX_WEAPONS )
		return 0;
	if( Weapon.iSlot < 0 || Weapon.iSlot >= MAX_WEAPON_SLOTS + 1 )
		return 0;
	if( Weapon.iSlotPos < 0 || Weapon.iSlotPos >= MAX_WEAPON_POSITIONS + 1 )
		return 0;
	if( Weapon.iAmmoType < -1 || Weapon.iAmmoType >= MAX_AMMO_TYPES )
		return 0;
	if( Weapon.iAmmo2Type < -1 || Weapon.iAmmo2Type >= MAX_AMMO_TYPES )
		return 0;
	/*if( Weapon.iAmmoType >= 0 && Weapon.iMax1 == 0 )
		return 0;
	if( Weapon.iAmmo2Type >= 0 && Weapon.iMax2 == 0 )
		return 0;*/

	gWR.AddWeapon( &Weapon );

	return 1;
}

//------------------------------------------------------------------------
// Command Handlers
//------------------------------------------------------------------------
// Slot button pressed
void CHudAmmo::SlotInput( int iSlot )
{
	// Let the Viewport use it first, for menus
	if( gViewPort && gViewPort->SlotInput( iSlot ) )
		return;
	gWR.SelectSlot(iSlot, FALSE, 1);
}

void CHudAmmo::UserCmd_Slot1( void )
{
	SlotInput( 0 );
}

void CHudAmmo::UserCmd_Slot2( void )
{
	SlotInput( 1 );
}

void CHudAmmo::UserCmd_Slot3( void )
{
	SlotInput( 2 );
}

void CHudAmmo::UserCmd_Slot4( void )
{
	SlotInput( 3 );
}

void CHudAmmo::UserCmd_Slot5( void )
{
	SlotInput( 4 );
}

void CHudAmmo::UserCmd_Slot6( void )
{
	SlotInput( 5 );
}

void CHudAmmo::UserCmd_Slot7( void )
{
	SlotInput( 6 );
}

void CHudAmmo::UserCmd_Slot8( void )
{
	SlotInput( 7 );
}

void CHudAmmo::UserCmd_Slot9( void )
{
	SlotInput( 8 );
}

void CHudAmmo::UserCmd_Slot10( void )
{
	SlotInput( 9 );
}

void CHudAmmo::UserCmd_Close( void )
{
	if( gpActiveSel )
	{
		gpLastSel = gpActiveSel;
		gpActiveSel = NULL;
		PlaySound( "common/wpn_hudoff.wav", 1 );
	}
	else
		ClientCmd( "escape" );
}


// Selects the next item in the weapon menu
void CHudAmmo::UserCmd_NextWeapon( void )
{
	if( gHUD.m_fPlayerDead || ( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		return;

	if( !gpActiveSel || gpActiveSel == (WEAPON*)1 )
		gpActiveSel = m_pWeapon;

	int pos = 0;
	int slot = 0;
	if ( gpActiveSel )
	{
		pos = gpActiveSel->iSlotPos + 1;
		slot = gpActiveSel->iSlot;
	}

	for( int loop = 0; loop <= 1; loop++ )
	{
		for( ; slot < MAX_WEAPON_SLOTS; slot++ )
		{
			for( ; pos < MAX_WEAPON_POSITIONS; pos++ )
			{
				WEAPON *wsp = gWR.GetWeaponSlot( slot, pos );

				if( wsp && gWR.HasAmmo( wsp ) )
				{
					gpActiveSel = wsp;
					return;
				}
			}

			pos = 0;
		}

		slot = 0;  // start looking from the first slot again
	}

	gpActiveSel = NULL;
}

// Selects the previous item in the menu
void CHudAmmo::UserCmd_PrevWeapon( void )
{
	if( gHUD.m_fPlayerDead || ( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		return;

	if( !gpActiveSel || gpActiveSel == (WEAPON*) 1 )
		gpActiveSel = m_pWeapon;

	int pos = MAX_WEAPON_POSITIONS - 1;
	int slot = MAX_WEAPON_SLOTS - 1;
	if( gpActiveSel )
	{
		pos = gpActiveSel->iSlotPos - 1;
		slot = gpActiveSel->iSlot;
	}
	
	for( int loop = 0; loop <= 1; loop++ )
	{
		for( ; slot >= 0; slot-- )
		{
			for( ; pos >= 0; pos-- )
			{
				WEAPON *wsp = gWR.GetWeaponSlot( slot, pos );

				if( wsp && gWR.HasAmmo( wsp ) )
				{
					gpActiveSel = wsp;
					return;
				}
			}

			pos = MAX_WEAPON_POSITIONS - 1;
		}
		
		slot = MAX_WEAPON_SLOTS - 1;
	}

	gpActiveSel = NULL;
}

// PS2 D-pad right: open the weapon bar if needed and jump to the first
// available weapon of the next non-empty category (iSlot), wrapping around.
void CHudAmmo::UserCmd_NextSlot( void )
{
	if( gHUD.m_fPlayerDead || ( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		return;

	if( !gpActiveSel || gpActiveSel == (WEAPON *)1 )
		gpActiveSel = m_pWeapon;

	int pos = 0;
	int slot = 0;
	if( gpActiveSel )
	{
		pos = 0;
		slot = gpActiveSel->iSlot + 1;
	}

	for( int loop = 0; loop <= 1; loop++ )
	{
		for( ; slot < MAX_WEAPON_SLOTS; slot++ )
		{
			for( ; pos < MAX_WEAPON_POSITIONS; pos++ )
			{
				WEAPON *wsp = gWR.GetWeaponSlot( slot, pos );

				if( wsp && gWR.HasAmmo( wsp ) )
				{
					gpActiveSel = wsp;
					return;
				}
			}

			pos = 0;
		}

		slot = 0;  // start looking from the first slot again
	}

	gpActiveSel = NULL;
}

// PS2 D-pad left: open the weapon bar if needed and jump to the first
// available weapon of the previous non-empty category (iSlot), wrapping around.
void CHudAmmo::UserCmd_PrevSlot( void )
{
	if( gHUD.m_fPlayerDead || ( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		return;

	if( !gpActiveSel || gpActiveSel == (WEAPON *)1 )
		gpActiveSel = m_pWeapon;

	int slot = MAX_WEAPON_SLOTS - 1;
	if( gpActiveSel )
		slot = gpActiveSel->iSlot - 1;

	for( int loop = 0; loop <= 1; loop++ )
	{
		for( ; slot >= 0; slot-- )
		{
			for( int pos = 0; pos < MAX_WEAPON_POSITIONS; pos++ )
			{
				WEAPON *wsp = gWR.GetWeaponSlot( slot, pos );

				if( wsp && gWR.HasAmmo( wsp ) )
				{
					gpActiveSel = wsp;
					return;
				}
			}
		}

		slot = MAX_WEAPON_SLOTS - 1;
	}

	gpActiveSel = NULL;
}

//-------------------------------------------------------------------------
// Drawing code
//-------------------------------------------------------------------------
int CHudAmmo::Draw( float flTime )
{
	int a, x, y, r, g, b;
	int AmmoWidth;

	if( !( gHUD.m_iWeaponBits & ( 1 << ( WEAPON_SUIT ) ) ) )
		return 1;

	if( ( gHUD.m_iHideHUDDisplay & ( HIDEHUD_WEAPONS | HIDEHUD_ALL ) ) )
		return 1;

	// Draw Weapon Menu
	DrawWList( flTime );

	// Draw ammo pickup history
	gHR.DrawAmmoHistory( flTime );

	if( !( m_iFlags & HUD_ACTIVE ) )
		return 0;

	if( !m_pWeapon )
		return 0;

	// PS2 autoaim rhombus: draw additively for transparency (like PS2 and lock-on brackets).
	// Position: on the server lock-on target when locked; otherwise along the aim
	// direction (viewangles + crosshairangle, same math as the engine crosshair,
	// CL_DrawCrosshair). At screen centre when neither applies or the projection
	// is behind the camera. WorldToScreen returns 1 only when the point is behind
	// the camera (garbage screen coords); 0 means a valid projection.
	if( g_bPs2RhombusActive && g_hPs2Rhombus )
	{
		int sx = ScreenWidth / 2;
		int sy = ScreenHeight / 2;

		if( s_bPs2TargetLock )
		{
			// Lock-on: target position from the server, Z at the middle of the
			// server-sent vertical bounds.
			vec3_t target, screen;
			target[0] = s_flPs2TargetX;
			target[1] = s_flPs2TargetY;
			target[2] = ( s_flPs2TargetBottomZ + s_flPs2TargetTopZ ) * 0.5f;
			if( !gEngfuncs.pTriAPI->WorldToScreen( target, screen ) )
			{
				// Convert to logical screen coordinates. R_WorldToScreen
				// returns standard OpenGL NDC (+1 = top of screen), so
				// YPROJECT maps it to screen coordinates (0 = top).
				sx = XPROJECT( screen[0] );
				sy = YPROJECT( screen[1] );
			}
		}
		else if( g_vecPs2CrosshairAngle[0] != 0.0f ||
				 g_vecPs2CrosshairAngle[1] != 0.0f ||
				 g_vecPs2CrosshairAngle[2] != 0.0f )
		{
			// Passive autoaim: point along viewangles + crosshairangle (same math
			// as CL_DrawCrosshair). Use 256 units so the point stays in front of
			// the near plane (znear = 4.0); one unit would make WorldToScreen
			// fail and skip the draw entirely.
			// Note: crosshairangle[0] (pitch) is sign-flipped on the server
			// (SET_CROSSHAIRANGLE sends viewPitch - targetPitch), so it must
			// be subtracted here; yaw/roll are plain offsets and are added.
			vec3_t angles, forward, point, screen;
			angles[0] = g_vecPs2ViewAngles[0] - g_vecPs2CrosshairAngle[0];
			angles[1] = g_vecPs2ViewAngles[1] + g_vecPs2CrosshairAngle[1];
			angles[2] = g_vecPs2ViewAngles[2] + g_vecPs2CrosshairAngle[2];
			AngleVectors( angles, forward, NULL, NULL );
			VectorMA( g_vecPs2ViewOrg, 256.0f, forward, point );
			if( !gEngfuncs.pTriAPI->WorldToScreen( point, screen ) )
			{
				// Convert to logical screen coordinates. R_WorldToScreen
				// returns standard OpenGL NDC (+1 = top of screen), so
				// YPROJECT maps it to screen coordinates (0 = top).
				sx = XPROJECT( screen[0] );
				sy = YPROJECT( screen[1] );
			}
		}

		int scale = ( g_pCvarPs2Crosshair2x && g_pCvarPs2Crosshair2x->value != 0.0f ) ? 2 : 1;

		SPR_Set( g_hPs2Rhombus, g_iPs2RhombusColor[0], g_iPs2RhombusColor[1], g_iPs2RhombusColor[2] );
		if( scale == 2 )
		{
			// PS2: draw the autoaim rhombus at 2x size. When prc is given,
			// SPR_DrawGeneric takes the final draw size from prc and uses
			// width/height only to normalize texcoords against the full sprite
			// sheet; double both the sub-rect and the full sprite dimensions so
			// the UVs stay identical while the rect is drawn twice as large.
			int iSprW = SPR_Width( g_hPs2Rhombus, 0 );
			int iSprH = SPR_Height( g_hPs2Rhombus, 0 );
			wrect_t rc2;
			rc2.left = g_rcPs2Rhombus.left * 2;
			rc2.top = g_rcPs2Rhombus.top * 2;
			rc2.right = g_rcPs2Rhombus.right * 2;
			rc2.bottom = g_rcPs2Rhombus.bottom * 2;
			int w2 = rc2.right - rc2.left;
			int h2 = rc2.bottom - rc2.top;
			int cx = sx - w2 / 2;
			int cy = sy - h2 / 2;

			gEngfuncs.pTriAPI->RenderMode( kRenderTransAdd );
			gEngfuncs.pfnSPR_DrawGeneric( 0, cx, cy, &rc2, 0, 0, iSprW * 2, iSprH * 2 );
			gEngfuncs.pTriAPI->RenderMode( kRenderNormal );
		}
		else
		{
			int w = g_rcPs2Rhombus.right - g_rcPs2Rhombus.left;
			int h = g_rcPs2Rhombus.bottom - g_rcPs2Rhombus.top;
			int cx = sx - w / 2;
			int cy = sy - h / 2;
			SPR_DrawAdditive( 0, cx, cy, &g_rcPs2Rhombus );
		}
	}

	// PS2: fixed centre crosshair (the engine draws the autoaim reticle from
	// SetCrosshair crosshairangle, this one stays at the screen centre).
	// Only weapons with a real crosshair sprite draw this inner reticle;
	// weapons without one (e.g. crowbar) keep only the outer lock.spr diamond.
	if( m_pWeapon->hCrosshair &&
		m_pWeapon->rcCrosshair.right > m_pWeapon->rcCrosshair.left &&
		m_pWeapon->rcCrosshair.bottom > m_pWeapon->rcCrosshair.top )
	{
		int scale = ( g_pCvarPs2Crosshair2x && g_pCvarPs2Crosshair2x->value != 0.0f ) ? 2 : 1;
		SPR_Set( m_pWeapon->hCrosshair, 255, 255, 255 );
		if( scale == 2 )
		{
			// PS2: draw the weapon reticle at 2x size. When prc is given,
			// SPR_DrawGeneric takes the final draw size from prc and uses
			// width/height only to normalize texcoords against the full sprite
			// sheet; double both the sub-rect and the full sprite dimensions so
			// the UVs stay identical while the rect is drawn twice as large.
			int iSprW = SPR_Width( m_pWeapon->hCrosshair, 0 );
			int iSprH = SPR_Height( m_pWeapon->hCrosshair, 0 );
			wrect_t rc2;
			rc2.left = m_pWeapon->rcCrosshair.left * 2;
			rc2.top = m_pWeapon->rcCrosshair.top * 2;
			rc2.right = m_pWeapon->rcCrosshair.right * 2;
			rc2.bottom = m_pWeapon->rcCrosshair.bottom * 2;
			int w2 = rc2.right - rc2.left;
			int h2 = rc2.bottom - rc2.top;
			int cx = ScreenWidth / 2 - w2 / 2;
			int cy = ScreenHeight / 2 - h2 / 2;
			gEngfuncs.pTriAPI->RenderMode( kRenderTransColor );
			gEngfuncs.pfnSPR_DrawGeneric( 0, cx, cy, &rc2, 0, 0, iSprW * 2, iSprH * 2 );
			gEngfuncs.pTriAPI->RenderMode( kRenderNormal );
		}
		else
		{
			int w = m_pWeapon->rcCrosshair.right - m_pWeapon->rcCrosshair.left;
			int h = m_pWeapon->rcCrosshair.bottom - m_pWeapon->rcCrosshair.top;
			int cx = ScreenWidth / 2 - w / 2;
			int cy = ScreenHeight / 2 - h / 2;
			SPR_DrawHoles( 0, cx, cy, &m_pWeapon->rcCrosshair );
		}
	}

	WEAPON *pw = m_pWeapon; // shorthand

	// SPR_Draw Ammo
	if( ( pw->iAmmoType < 0 ) && ( pw->iAmmo2Type < 0 ) )
		return 0;

	int iFlags = DHN_DRAWZERO; // draw 0 values

	AmmoWidth = gHUD.GetSpriteRect( gHUD.m_HUD_number_0 ).right - gHUD.GetSpriteRect( gHUD.m_HUD_number_0 ).left;

	a = (int)Q_max( MIN_ALPHA, m_fFade );

	if( m_fFade > 0 )
		m_fFade -= ( (float)gHUD.m_flTimeDelta * 20.0f );

#ifdef MOBILE_HACKS
	UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
	UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

	ScaleColors( r, g, b, a );

	// Does this weapon have a clip?
	y = ScreenHeight - gHUD.m_iFontHeight - gHUD.m_iFontHeight / 2;
	y += gHUD.m_iHudNumbersYOffset; // a1ba: fix HL25 HUD vertical inconsistensy

	// Does weapon have any ammo at all?
	if( m_pWeapon->iAmmoType > 0 )
	{
		int iIconWidth = m_pWeapon->rcAmmo.right - m_pWeapon->rcAmmo.left;

		if( pw->iClip >= 0 )
		{
			// room for the number and the '|' and the current ammo
			x = ScreenWidth - ( 8 * AmmoWidth ) - iIconWidth;
			x = gHUD.DrawHudNumber( x, y, iFlags | DHN_3DIGITS, pw->iClip, r, g, b );

			/*wrect_t rc;
			rc.top = 0;
			rc.left = 0;
			rc.right = AmmoWidth;
			rc.bottom = 100;*/

			int iBarWidth =  AmmoWidth / 10;

			x += AmmoWidth / 2;

#ifdef MOBILE_HACKS
			UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
			UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

			// draw the | bar
			FillRGBA( x, y, iBarWidth, gHUD.m_iFontHeight, r, g, b, a );

			x += iBarWidth + AmmoWidth / 2;

			// GL Seems to need this
			ScaleColors( r, g, b, a );
			x = gHUD.DrawHudNumber( x, y, iFlags | DHN_3DIGITS, gWR.CountAmmo( pw->iAmmoType ), r, g, b );
		}
		else
		{
			// SPR_Draw a bullets only line
			x = ScreenWidth - 4 * AmmoWidth - iIconWidth;
			x = gHUD.DrawHudNumber( x, y, iFlags | DHN_3DIGITS, gWR.CountAmmo( pw->iAmmoType ), r, g, b );
		}

		// Draw the ammo Icon
		int iOffset = ( m_pWeapon->rcAmmo.bottom - m_pWeapon->rcAmmo.top ) / 8;
		SPR_Set( m_pWeapon->hAmmo, r, g, b );
		SPR_DrawAdditive( 0, x, y - iOffset, &m_pWeapon->rcAmmo );
	}

	// Does weapon have seconday ammo?
	if( pw->iAmmo2Type > 0 )
	{
		int iIconWidth = m_pWeapon->rcAmmo2.right - m_pWeapon->rcAmmo2.left;

		// Do we have secondary ammo?
		if( ( pw->iAmmo2Type != 0 ) && ( gWR.CountAmmo( pw->iAmmo2Type ) > 0 ) )
		{
			y -= gHUD.m_iFontHeight + gHUD.m_iFontHeight / 4;
			x = ScreenWidth - 4 * AmmoWidth - iIconWidth;
			x = gHUD.DrawHudNumber( x, y, iFlags | DHN_3DIGITS, gWR.CountAmmo( pw->iAmmo2Type ), r, g, b );

			// Draw the ammo Icon
			SPR_Set( m_pWeapon->hAmmo2, r, g, b );
			int iOffset = ( m_pWeapon->rcAmmo2.bottom - m_pWeapon->rcAmmo2.top) / 8;
			SPR_DrawAdditive(0, x, y - iOffset, &m_pWeapon->rcAmmo2 );
		}
	}
	return 1;
}

//
// Draws the ammo bar on the hud
//
int DrawBar( int x, int y, int width, int height, float f )
{
	int r, g, b;

	if( f < 0 )
		f = 0;
	if( f > 1 )
		f = 1;

	if( f )
	{
		int w = f * width;

		// Always show at least one pixel if we have ammo.
		if( w <= 0 )
			w = 1;
		UnpackRGB( r, g, b, RGB_GREENISH );
		FillRGBA( x, y, w, height, r, g, b, 255 );
		x += w;
		width -= w;
	}

#ifdef MOBILE_HACKS
	UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
	UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

	FillRGBA( x, y, width, height, r, g, b, 128 );

	return ( x + width );
}

void DrawAmmoBar( WEAPON *p, int x, int y, int width, int height )
{
	if( !p )
		return;

	if( p->iAmmoType != -1 )
	{
		if( !gWR.CountAmmo( p->iAmmoType ) )
			return;

		float f = (float)gWR.CountAmmo( p->iAmmoType ) / (float)p->iMax1;
		
		x = DrawBar( x, y, width, height, f );

		// Do we have secondary ammo too?
		if( p->iAmmo2Type != -1 )
		{
			f = (float)gWR.CountAmmo( p->iAmmo2Type ) / (float)p->iMax2;

			x += 5; //!!!

			DrawBar( x, y, width, height, f );
		}
	}
}

//
// Draw Weapon Menu
//
int CHudAmmo::DrawWList( float flTime )
{
	int r, g, b, x, y, a, i;

	if( !gpActiveSel )
		return 0;

	int iActiveSlot;

	if( gpActiveSel == (WEAPON *) 1 )
		iActiveSlot = -1;	// current slot has no weapons
	else 
		iActiveSlot = gpActiveSel->iSlot;

	x = 10; //!!!
	y = 10; //!!!

	// Ensure that there are available choices in the active slot
	if( iActiveSlot > 0 )
	{
		if( !gWR.GetFirstPos( iActiveSlot ) )
		{
			gpActiveSel = (WEAPON *) 1;
			iActiveSlot = -1;
		}
	}

	// Draw top line
	for( i = 0; i < MAX_WEAPON_SLOTS; i++ )
	{
		int iWidth;

#ifdef MOBILE_HACKS
		UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
		UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

		if( iActiveSlot == i )
			a = 255;
		else
			a = 192;

		ScaleColors( r, g, b, 255 );
		SPR_Set( gHUD.GetSprite( m_HUD_bucket0 + i ), r, g, b );

		// make active slot wide enough to accomodate gun pictures
		if( i == iActiveSlot )
		{
			WEAPON *p = gWR.GetFirstPos( iActiveSlot );
			if( p )
				iWidth = p->rcActive.right - p->rcActive.left;
			else
				iWidth = giBucketWidth;
		}
		else
			iWidth = giBucketWidth;

		SPR_DrawAdditive( 0, x, y, &gHUD.GetSpriteRect( m_HUD_bucket0 + i ) );
		
		x += iWidth + 5;
	}

	a = 128; //!!!
	x = 10;

	// Draw all of the buckets
	for( i = 0; i < MAX_WEAPON_SLOTS; i++ )
	{
		y = giBucketHeight + 10;

		// If this is the active slot, draw the bigger pictures,
		// otherwise just draw boxes
		if( i == iActiveSlot )
		{
			WEAPON *p = gWR.GetFirstPos( i );
			int iWidth = giBucketWidth;
			if( p )
				iWidth = p->rcActive.right - p->rcActive.left;

			for( int iPos = 0; iPos < MAX_WEAPON_POSITIONS; iPos++ )
			{
				p = gWR.GetWeaponSlot( i, iPos );

				if( !p || !p->iId )
					continue;

#ifdef MOBILE_HACKS
				UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
				UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

				// if active, then we must have ammo.
				if( gpActiveSel == p )
				{
					SPR_Set( p->hActive, r, g, b );
					SPR_DrawAdditive( 0, x, y, &p->rcActive );

					SPR_Set( gHUD.GetSprite( m_HUD_selection ), r, g, b );
					SPR_DrawAdditive( 0, x, y, &gHUD.GetSpriteRect( m_HUD_selection ) );
				}
				else
				{
					// Draw Weapon if Red if no ammo
					if( gWR.HasAmmo( p ) )
						ScaleColors( r, g, b, 192 );
					else
					{
						UnpackRGB( r, g, b, RGB_REDISH );
						ScaleColors( r, g, b, 128 );
					}

					SPR_Set( p->hInactive, r, g, b );
					SPR_DrawAdditive( 0, x, y, &p->rcInactive );
				}

				// Draw Ammo Bar
				DrawAmmoBar( p, x + giABWidth / 2, y, giABWidth, giABHeight );
				
				y += p->rcActive.bottom - p->rcActive.top + 5;
			}

			x += iWidth + 5;
		}
		else
		{
			// Draw Row of weapons.
#ifdef MOBILE_HACKS
			UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
			UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS

			for( int iPos = 0; iPos < MAX_WEAPON_POSITIONS; iPos++ )
			{
				WEAPON *p = gWR.GetWeaponSlot( i, iPos );

				if( !p || !p->iId )
					continue;

				if( gWR.HasAmmo( p ) )
				{
#ifdef MOBILE_HACKS
					UnpackRGB( r, g, b, g_iHudColor );
#else // MOBILE_HACKS
					UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif // MOBILE_HACKS
					a = 128;
				}
				else
				{
					UnpackRGB( r, g, b, RGB_REDISH );
					a = 96;
				}

				FillRGBA( x, y, giBucketWidth, giBucketHeight, r, g, b, a );

				y += giBucketHeight + 5;
			}

			x += giBucketWidth + 5;
		}
	}

	return 1;
}

/* =================================
	GetSpriteList

Finds and returns the matching 
sprite name 'psz' and resolution 'iRes'
in the given sprite list 'pList'
iCount is the number of items in the pList
================================= */
client_sprite_t *GetSpriteList( client_sprite_t *pList, const char *psz, int iRes, int iCount )
{
	if( !pList )
		return NULL;

	int i = iCount;
	client_sprite_t *p = pList;

	while( i-- )
	{
		if( p->iRes == iRes && !strcmp( psz, p->szName ))
			return p;
		p++;
	}

	return NULL;
}
