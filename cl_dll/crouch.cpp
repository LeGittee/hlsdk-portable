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
// crouch.cpp
//
// implementation of CHudCrouch class - PS2-style posture indicator
//

#include "hud.h"
#include "cl_util.h"
#include "parsemsg.h"
#include "pm_defs.h"
#include "const.h"
#include "cdll_dll.h"
#include <math.h>
#include <string.h>

extern "C" playermove_t *pmove;

enum
{
	STATE_STAND = 0,
	STATE_RUN,
	STATE_CROUCH,
	STATE_JUMP,
	STATE_COUNT
};

int CHudCrouch::Init( void )
{
	CVAR_CREATE( "hud_ps2_crouch", "1", FCVAR_ARCHIVE );

	m_iFlags = 0;
	m_iState = STATE_STAND;
	m_bHasJump = false;
	memset( m_hSprites, 0, sizeof( m_hSprites ) );
	memset( m_prcSprites, 0, sizeof( m_prcSprites ) );

	gHUD.AddHudElem( this );
	return 1;
}

void CHudCrouch::Reset( void )
{
	m_iState = STATE_STAND;
}

int CHudCrouch::VidInit( void )
{
	m_iFlags = 0;
	m_bHasJump = false;
	memset( m_hSprites, 0, sizeof( m_hSprites ) );
	memset( m_prcSprites, 0, sizeof( m_prcSprites ) );

	// Priority 1: Decay PC 4-state format (hud_mode.spr)
	int iStand = gHUD.GetSpriteIndex( "mode_stand" );
	int iRun = gHUD.GetSpriteIndex( "mode_run" );
	int iCrouch = gHUD.GetSpriteIndex( "mode_crouch" );
	int iJump = gHUD.GetSpriteIndex( "mode_jump" );

	if( iStand != -1 && iRun != -1 && iCrouch != -1 )
	{
		m_hSprites[STATE_STAND] = gHUD.GetSprite( iStand );
		m_prcSprites[STATE_STAND] = &gHUD.GetSpriteRect( iStand );
		m_hSprites[STATE_RUN] = gHUD.GetSprite( iRun );
		m_prcSprites[STATE_RUN] = &gHUD.GetSpriteRect( iRun );
		m_hSprites[STATE_CROUCH] = gHUD.GetSprite( iCrouch );
		m_prcSprites[STATE_CROUCH] = &gHUD.GetSpriteRect( iCrouch );

		if( iJump != -1 )
		{
			m_hSprites[STATE_JUMP] = gHUD.GetSprite( iJump );
			m_prcSprites[STATE_JUMP] = &gHUD.GetSpriteRect( iJump );
			m_bHasJump = true;
		}
		else
		{
			// fallback: use run sprite for jump state
			m_hSprites[STATE_JUMP] = m_hSprites[STATE_RUN];
			m_prcSprites[STATE_JUMP] = m_prcSprites[STATE_RUN];
			m_bHasJump = false;
		}

		m_iFlags |= HUD_ACTIVE;
		return 1;
	}

	// Priority 2: original PS2 3-state format
	int iWalk = gHUD.GetSpriteIndex( "walk" );
	int iRun2 = gHUD.GetSpriteIndex( "run" );
	int iCrouch2 = gHUD.GetSpriteIndex( "crouch_on" );

	if( iWalk != -1 && iRun2 != -1 && iCrouch2 != -1 )
	{
		m_hSprites[STATE_STAND] = gHUD.GetSprite( iWalk );
		m_prcSprites[STATE_STAND] = &gHUD.GetSpriteRect( iWalk );
		m_hSprites[STATE_RUN] = gHUD.GetSprite( iRun2 );
		m_prcSprites[STATE_RUN] = &gHUD.GetSpriteRect( iRun2 );
		m_hSprites[STATE_CROUCH] = gHUD.GetSprite( iCrouch2 );
		m_prcSprites[STATE_CROUCH] = &gHUD.GetSpriteRect( iCrouch2 );

		// no dedicated jump sprite in this set, use run
		m_hSprites[STATE_JUMP] = m_hSprites[STATE_RUN];
		m_prcSprites[STATE_JUMP] = m_prcSprites[STATE_RUN];
		m_bHasJump = false;

		m_iFlags |= HUD_ACTIVE;
		return 1;
	}

	// No matching sprites found: disable silently
	m_iFlags &= ~HUD_ACTIVE;
	return 1;
}

int CHudCrouch::Draw( float flTime )
{
	if( CVAR_GET_FLOAT( "hud_ps2_crouch" ) == 0.0f )
		return 1;

	if( gHUD.m_iHideHUDDisplay & HIDEHUD_ALL )
		return 1;

	if( gHUD.m_fPlayerDead )
		return 1;

	if( !( gHUD.m_iWeaponBits & ( 1 << ( WEAPON_SUIT ) ) ) )
		return 1;

	if( !pmove )
		return 1;

	// Determine posture state (strict priority)
	bool bCrouched = ( pmove->flags & FL_DUCKING ) != 0
		|| pmove->usehull == 1
		|| ( pmove->cmd.buttons & IN_DUCK ) != 0;

	bool bOnGround = ( pmove->flags & FL_ONGROUND ) != 0 || pmove->onground != -1;

	if( bCrouched )
	{
		m_iState = STATE_CROUCH;
	}
	else if( !bOnGround )
	{
		m_iState = STATE_JUMP;
	}
	else
	{
		float speed = sqrtf( pmove->velocity[0] * pmove->velocity[0] + pmove->velocity[1] * pmove->velocity[1] );
		if( speed > 150.0f )
			m_iState = STATE_RUN;
		else
			m_iState = STATE_STAND;
	}

	int state = m_iState;
	if( state < 0 || state >= STATE_COUNT )
		state = STATE_STAND;

	wrect_t *prc = m_prcSprites[state];
	HSPRITE hspr = m_hSprites[state];
	if( !prc || !hspr )
		return 1;

	int width = prc->right - prc->left;
	int height = prc->bottom - prc->top;
	int x = ScreenWidth - width - ( width / 2 ) - 8;
	int y = ( height / 2 ) + 56;

	int r, g, b;
#ifdef MOBILE_HACKS
	UnpackRGB( r, g, b, g_iHudColor );
#else
	UnpackRGB( r, g, b, RGB_YELLOWISH );
#endif
	ScaleColors( r, g, b, 225 );

	SPR_Set( hspr, r, g, b );
	SPR_DrawAdditive( 0, x, y, prc );

	return 1;
}
