//========= Copyright (c) 1996-2002, Valve LLC, All rights reserved. ============
//
// Purpose: 
//
// $NoKeywords: $
//=============================================================================

// Triangle rendering, if any

#include "hud.h"
#include "cl_util.h"

// Triangle rendering apis are in gEngfuncs.pTriAPI

#include "const.h"
#include "entity_state.h"
#include "cl_entity.h"
#include "triangleapi.h"
#include "pm_defs.h"
#include "event_api.h"
#include "com_model.h"
#include "r_efx.h"
#include "../../common/render_api.h"

static bool s_ps2UseActive = false;
static vec3_t s_ps2UseOrigin;
static float s_ps2UseColor[3] = { 1.0f, 0.627f, 0.0f };
static float s_ps2UseScale = 1.0f;
static HSPRITE s_ps2UseSprite = 0;
static const model_s *s_ps2UseModel = NULL;
static int s_ps2UseSpriteFailed = 0;

typedef void (*ps2_gl_cap_fn_t)( unsigned int cap );
static ps2_gl_cap_fn_t s_ps2GlDisable = NULL;
static ps2_gl_cap_fn_t s_ps2GlEnable = NULL;
static const unsigned int PS2_GL_DEPTH_TEST = 0x0B71;

void PS2_UseBracket_VidInit( void )
{
	s_ps2UseActive = false;
	s_ps2UseSprite = 0;
	s_ps2UseModel = NULL;
	s_ps2UseSpriteFailed = 0;

	// Reload immediately on every VidInit (including after changelevel) so
	// sprites/bracket_02.spr persists across map changes.
	s_ps2UseSprite = SPR_Load( "sprites/bracket_02.spr" );
	if( s_ps2UseSprite )
	{
		s_ps2UseModel = gEngfuncs.GetSpritePointer( s_ps2UseSprite );
		if( !s_ps2UseModel )
			s_ps2UseSprite = 0; // allow lazy retry on first draw
	}
}

void PS2_SetUseBracketData( float x, float y, float z, int r, int g, int b, float scale )
{
	s_ps2UseActive = true;
	s_ps2UseOrigin[0] = x;
	s_ps2UseOrigin[1] = y;
	s_ps2UseOrigin[2] = z;
	s_ps2UseColor[0] = r / 255.0f;
	s_ps2UseColor[1] = g / 255.0f;
	s_ps2UseColor[2] = b / 255.0f;
	if( scale <= 0.0f ) scale = 1.0f;
	if( scale < 0.0625f ) scale = 0.0625f;
	if( scale > 8.0f ) scale = 8.0f;
	s_ps2UseScale = scale;
}

void PS2_ClearUseBracket( void )
{
	s_ps2UseActive = false;
}

static void PS2_DrawUseBracket( void )
{
	if( !s_ps2UseActive )
		return;

	if( !s_ps2UseModel && !s_ps2UseSpriteFailed )
	{
		s_ps2UseSprite = SPR_Load( "sprites/bracket_02.spr" );
		if( s_ps2UseSprite )
			s_ps2UseModel = gEngfuncs.GetSpritePointer( s_ps2UseSprite );
		if( !s_ps2UseModel )
		{
			s_ps2UseSpriteFailed = 1;
			return;
		}
	}
	if( !s_ps2UseModel )
		return;
	if( !gEngfuncs.pTriAPI->SpriteTexture( (struct model_s *)s_ps2UseModel, 0 ) )
		return;

	vec3_t viewangles, forward, right, up;
	gEngfuncs.GetViewAngles( viewangles );
	AngleVectors( viewangles, forward, right, up );

	vec3_t camOrigin = { 0.0f, 0.0f, 0.0f };
	cl_entity_t *player = gEngfuncs.GetLocalPlayer();
	if( player )
	{
		camOrigin[0] = player->origin[0];
		camOrigin[1] = player->origin[1];
		camOrigin[2] = player->origin[2];
		if( gEngfuncs.pEventAPI )
		{
			vec3_t view_ofs;
			gEngfuncs.pEventAPI->EV_LocalPlayerViewheight( view_ofs );
			camOrigin[0] += view_ofs[0];
			camOrigin[1] += view_ofs[1];
			camOrigin[2] += view_ofs[2];
		}
	}

	vec3_t to;
	to[0] = s_ps2UseOrigin[0] - camOrigin[0];
	to[1] = s_ps2UseOrigin[1] - camOrigin[1];
	to[2] = s_ps2UseOrigin[2] - camOrigin[2];
	float dist = DotProduct( to, forward );
	if( dist <= 0.1f )
		return;

	// Nudge the billboard toward the camera to avoid clipping into wall-mounted
	// targets.
	float push = 6.0f;
	if( push > dist - 0.1f )
		push = dist - 0.1f;
	if( push < 0.0f )
		push = 0.0f;

	vec3_t org;
	org[0] = s_ps2UseOrigin[0] - forward[0] * push;
	org[1] = s_ps2UseOrigin[1] - forward[1] * push;
	org[2] = s_ps2UseOrigin[2] - forward[2] * push;

	// Fixed world-space size (natural 3D perspective), modulated by the
	// CUseableGraphic scale factor sent by the server (0.25 / 0.50 / 1.00).
	float half = 0.5f * 32.0f * s_ps2UseScale;

	// Full 3-axis billboard: quad faces camera (uses camera right/up).
	vec3_t p1, p2, p3, p4;
	p1[0] = org[0] - right[0] * half + up[0] * half;
	p1[1] = org[1] - right[1] * half + up[1] * half;
	p1[2] = org[2] - right[2] * half + up[2] * half;

	p2[0] = org[0] - right[0] * half - up[0] * half;
	p2[1] = org[1] - right[1] * half - up[1] * half;
	p2[2] = org[2] - right[2] * half - up[2] * half;

	p3[0] = org[0] + right[0] * half - up[0] * half;
	p3[1] = org[1] + right[1] * half - up[1] * half;
	p3[2] = org[2] + right[2] * half - up[2] * half;

	p4[0] = org[0] + right[0] * half + up[0] * half;
	p4[1] = org[1] + right[1] * half + up[1] * half;
	p4[2] = org[2] + right[2] * half + up[2] * half;

	// kRenderGlow matches the PS2 sprite setup. Disable the depth test while
	// drawing the bracket so walls cannot clip it; line-of-sight is checked
	// server-side before the bracket is sent.
	bool bDepthDisabled = false;
	if( s_ps2GlDisable && s_ps2GlEnable )
	{
		s_ps2GlDisable( PS2_GL_DEPTH_TEST );
		bDepthDisabled = true;
	}

	gEngfuncs.pTriAPI->RenderMode( kRenderGlow );
	gEngfuncs.pTriAPI->CullFace( TRI_NONE );
	gEngfuncs.pTriAPI->Begin( TRI_QUADS );
	gEngfuncs.pTriAPI->Color4f( s_ps2UseColor[0], s_ps2UseColor[1], s_ps2UseColor[2], 1.0f );
	gEngfuncs.pTriAPI->Brightness( 1.0f );

	gEngfuncs.pTriAPI->TexCoord2f( 0.0f, 0.0f );
	gEngfuncs.pTriAPI->Vertex3fv( p1 );
	gEngfuncs.pTriAPI->TexCoord2f( 0.0f, 1.0f );
	gEngfuncs.pTriAPI->Vertex3fv( p2 );
	gEngfuncs.pTriAPI->TexCoord2f( 1.0f, 1.0f );
	gEngfuncs.pTriAPI->Vertex3fv( p3 );
	gEngfuncs.pTriAPI->TexCoord2f( 1.0f, 0.0f );
	gEngfuncs.pTriAPI->Vertex3fv( p4 );

	gEngfuncs.pTriAPI->End();
	gEngfuncs.pTriAPI->RenderMode( kRenderNormal );

	if( bDepthDisabled )
		s_ps2GlEnable( PS2_GL_DEPTH_TEST );
}

extern "C"
{
	void DLLEXPORT HUD_DrawNormalTriangles( void );
	void DLLEXPORT HUD_DrawTransparentTriangles( void );
	int DLLEXPORT HUD_GetRenderInterface( int version, render_api_t *renderfuncs, render_interface_t *callback );
}

/*
=================
HUD_GetRenderInterface

Xash3D extended renderer interface: used only to resolve glDisable/glEnable
for depth-test control.
=================
*/
int DLLEXPORT HUD_GetRenderInterface( int version, render_api_t *renderfuncs, render_interface_t *callback )
{
	(void)callback;
	if( version != CL_RENDER_INTERFACE_VERSION || !renderfuncs )
		return 0;

	if( renderfuncs->GL_GetProcAddress )
	{
		s_ps2GlDisable = (ps2_gl_cap_fn_t)renderfuncs->GL_GetProcAddress( "glDisable" );
		s_ps2GlEnable = (ps2_gl_cap_fn_t)renderfuncs->GL_GetProcAddress( "glEnable" );
	}

	return 1;
}

/*
=================
HUD_DrawNormalTriangles

Non-transparent triangles-- add them here
=================
*/
void DLLEXPORT HUD_DrawNormalTriangles( void )
{
	gHUD.m_Spectator.DrawOverview();
}

/*
=================
HUD_DrawTransparentTriangles

Render any triangles with transparent rendermode needs here
=================
*/
void DLLEXPORT HUD_DrawTransparentTriangles( void )
{
	PS2_DrawUseBracket();
}
