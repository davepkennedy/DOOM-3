/*
===========================================================================

Doom 3 GPL Source Code
Copyright (C) 1999-2011 id Software LLC, a ZeniMax Media company. 

This file is part of the Doom 3 GPL Source Code (?Doom 3 Source Code?).  

Doom 3 Source Code is free software: you can redistribute it and/or modify
it under the terms of the GNU General Public License as published by
the Free Software Foundation, either version 3 of the License, or
(at your option) any later version.

Doom 3 Source Code is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with Doom 3 Source Code.  If not, see <http://www.gnu.org/licenses/>.

In addition, the Doom 3 Source Code is also subject to certain additional terms. You should have received a copy of these additional terms immediately following the terms and conditions of the GNU General Public License which accompanied the Doom 3 Source Code.  If not, please request a copy in writing from id Software at the address below.

If you have questions concerning this license or the applicable additional terms, you may contact in writing id Software LLC, c/o ZeniMax Media Inc., Suite 120, Rockville, Maryland 20850 USA.

===========================================================================
*/

#include "../idlib/precompiled.h"
#pragma hdrstop

#include "tr_local.h"
#include "draw_glsl.h"

/*

  Glow around lamps, screens, flames and other things that give light.

  The screen is copied before and after the shader passes that don't depend on lights. The difference is what the
  surfaces emit, so a white wall in a bright light doesn't glow. Very bright highlights are added with a smaller
  weight. The result is blurred by scaling it down to smaller and smaller images, and adding them together again
  on the way back up, which gives a wide and smooth glow for the cost of a small filter.

  This is done before the fog, so the glow of far lights disappears in it, and never for the hud and menus.

*/

static idCVar r_glow( "r_glow", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_BOOL, "glow around lights, screens and effects" );
static idCVar r_glowStrength( "r_glowStrength", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "brightness of r_glow", 0, 4 );
static idCVar r_glowSize( "r_glowSize", "0.8", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "size of r_glow, larger values make it wider and weaker close to the light", 0, 0.9f );
static idCVar r_glowHighlights( "r_glowHighlights", "0.3", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "how much r_glow adds to very bright highlights", 0, 1 );
static idCVar r_showGlow( "r_showGlow", "0", CVAR_RENDERER | CVAR_BOOL, "only show what r_glow adds" );

static const int	MAX_GLOW_LEVELS = 7;
static const int	MIN_GLOW_HEIGHT = 12;		// of the smallest image, so the glow has the same size in all resolutions
static const int	MAX_GLOW_VIEW_SIZES = 3;	// some effects draw a smaller view

typedef struct {
	int				width, height;				// 0 if not created yet
	int				lastUsed;					// frame
	GLuint			sceneImages[2];				// before and after the shader passes
	int				numLevels;
	int				levelSize[MAX_GLOW_LEVELS][2];
	GLuint			levelImages[MAX_GLOW_LEVELS];
	GLuint			framebuffers[MAX_GLOW_LEVELS];
} glowImages_t;

typedef enum {
	GLOW_EXTRACT,
	GLOW_DOWN,
	GLOW_UP,
	GLOW_DRAW,
	NUM_GLOW_PROGRAMS
} glowProgramType_t;

typedef struct {
	GLuint			program;
	GLint			parms;
} glowProgram_t;

static bool				glowAvailable = false;
static glowProgram_t	glowPrograms[NUM_GLOW_PROGRAMS];
static glowImages_t		glowImages[MAX_GLOW_VIEW_SIZES];
static glowImages_t *	currentGlow;			// images with a copy of the current view

static const char *glowVertexShader =
	"varying vec2 st;\n"
	"void main() {\n"
	"	st = gl_Vertex.xy * 0.5 + 0.5;\n"
	"	gl_Position = gl_Vertex;\n"
	"}\n";

static const char *glowFragmentShader =
	"uniform sampler2D image0, image1;\n"
	"uniform vec4 parms;\n"			// x, y = size of a pixel of image0, z, w = see below
	"varying vec2 st;\n"
	"vec3 Image( float x, float y ) { return texture2D( image0, st + parms.xy * vec2( x, y ) ).xyz; }\n"
	"float Brightness( vec3 c ) { return max( c.x, max( c.y, c.z ) ); }\n"
	"\n"
	"#ifdef EXTRACT\n"				// image0 = before, image1 = after the shader passes, z = highlights
	"vec4 Extract( float x, float y ) {\n"
	"	vec2 p = st + parms.xy * vec2( x, y );\n"
	"	vec3 after = texture2D( image1, p ).xyz;\n"
	"	vec3 light = max( after - texture2D( image0, p ).xyz, 0.0 );\n"
	"	// dark smoke, and lights that are hardly on, don't glow\n"
	"	light *= smoothstep( 0.1, 0.6, Brightness( light ) );\n"
	"	light = max( light, after * ( smoothstep( 0.75, 1.0, dot( after, vec3( 0.3, 0.59, 0.11 ) ) ) * parms.z ) );\n"
	"	// less weight for single bright pixels, or they would flicker in motion\n"
	"	return vec4( light, 1.0 ) / ( 1.0 + Brightness( light ) );\n"
	"}\n"
	"void main() {\n"
	"	vec4 sum = Extract( -1.0, -1.0 ) + Extract( 1.0, -1.0 ) + Extract( -1.0, 1.0 ) + Extract( 1.0, 1.0 );\n"
	"	gl_FragColor = vec4( sum.xyz / sum.w, 1.0 );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef DOWN\n"					// five overlapping boxes, so moving lights don't flicker
	"void main() {\n"
	"	vec3 c = ( Image( -1.0, -1.0 ) + Image( 1.0, -1.0 ) + Image( -1.0, 1.0 ) + Image( 1.0, 1.0 ) ) * 0.125;\n"
	"	c += Image( 0.0, 0.0 ) * 0.125;\n"
	"	c += ( Image( -2.0, 0.0 ) + Image( 2.0, 0.0 ) + Image( 0.0, -2.0 ) + Image( 0.0, 2.0 ) ) * 0.0625;\n"
	"	c += ( Image( -2.0, -2.0 ) + Image( 2.0, -2.0 ) + Image( -2.0, 2.0 ) + Image( 2.0, 2.0 ) ) * 0.03125;\n"
	"	gl_FragColor = vec4( c, 1.0 );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef UP\n"					// z = weight of the smaller image
	"void main() {\n"
	"	vec3 c = Image( 0.0, 0.0 ) * 0.25;\n"
	"	c += ( Image( -1.0, 0.0 ) + Image( 1.0, 0.0 ) + Image( 0.0, -1.0 ) + Image( 0.0, 1.0 ) ) * 0.125;\n"
	"	c += ( Image( -1.0, -1.0 ) + Image( 1.0, -1.0 ) + Image( -1.0, 1.0 ) + Image( 1.0, 1.0 ) ) * 0.0625;\n"
	"	gl_FragColor = vec4( c, parms.z );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef DRAW\n"					// z = strength, w = 1 for r_showGlow
	"void main() {\n"
	"	vec3 c = Image( 0.0, 0.0 ) * parms.z;\n"
	"	// noise, because a smooth gradient in a dark room would show the steps between the colors\n"
	"	float noise = fract( 52.9829189 * fract( dot( gl_FragCoord.xy, vec2( 0.06711056, 0.00583715 ) ) ) ) - 0.5;\n"
	"	c = clamp( c + noise * min( Brightness( c ), 1.0 / 255.0 ), 0.0, 1.0 );\n"
	"	// most of a dark room has no glow, and this is much faster with multisampling\n"
	"	if ( Brightness( c ) < 0.5 / 255.0 && parms.w == 0.0 ) {\n"
	"		discard;\n"
	"	}\n"
	"	gl_FragColor = vec4( c, 1.0 );\n"
	"}\n"
	"#endif\n";

/*
==================
R_InitGlow

Called for each new OpenGL context
==================
*/
void R_InitGlow( bool glslAvailable ) {
	static const char *defines[NUM_GLOW_PROGRAMS] = { "#define EXTRACT\n", "#define DOWN\n", "#define UP\n", "#define DRAW\n" };

	glowAvailable = false;
	currentGlow = NULL;
	memset( glowImages, 0, sizeof( glowImages ) );
	memset( glowPrograms, 0, sizeof( glowPrograms ) );
	if ( !glslAvailable ) {
		common->Printf( "glow needs OpenGL 3.3\n" );
		return;
	}

	for ( int i = 0 ; i < NUM_GLOW_PROGRAMS ; i++ ) {
		glowProgram_t &prog = glowPrograms[i];
		prog.program = R_CreateGLSLProgram( "glow", defines[i], glowVertexShader, glowFragmentShader );
		if ( !prog.program ) {
			return;
		}
		prog.parms = qglGetUniformLocation( prog.program, "parms" );
		qglUseProgram( prog.program );
		qglUniform1i( qglGetUniformLocation( prog.program, "image0" ), 0 );
		qglUniform1i( qglGetUniformLocation( prog.program, "image1" ), 1 );
		qglUseProgram( 0 );
	}
	glowAvailable = true;
	common->Printf( "glow available\n" );
}

/*
==================
RB_CreateGlowImage
==================
*/
static GLuint RB_CreateGlowImage( int format, int width, int height ) {
	GLuint image;

	qglGenTextures( 1, &image );
	qglBindTexture( GL_TEXTURE_2D, image );
	qglTexImage2D( GL_TEXTURE_2D, 0, format, width, height, 0, GL_RGB, GL_UNSIGNED_BYTE, NULL );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE_ );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE_ );
	return image;
}

/*
==================
RB_GetGlowImages

The active texture unit must be 0. Its binding is changed.
==================
*/
static glowImages_t *RB_GetGlowImages( int width, int height ) {
	int		i;
	glowImages_t *glow = &glowImages[0];

	for ( i = 0 ; i < MAX_GLOW_VIEW_SIZES ; i++ ) {
		if ( glowImages[i].width == width && glowImages[i].height == height ) {
			glowImages[i].lastUsed = backEnd.frameCount;
			return &glowImages[i];
		}
		if ( glowImages[i].lastUsed < glow->lastUsed ) {
			glow = &glowImages[i];
		}
	}

	// replace the size that was not used for the longest time
	if ( glow->width ) {
		qglDeleteTextures( 2, glow->sceneImages );
		qglDeleteTextures( glow->numLevels, glow->levelImages );
		qglDeleteFramebuffers( glow->numLevels, glow->framebuffers );
	}
	memset( glow, 0, sizeof( *glow ) );
	glow->width = width;
	glow->height = height;
	glow->lastUsed = backEnd.frameCount;
	for ( i = 0 ; i < 2 ; i++ ) {
		glow->sceneImages[i] = RB_CreateGlowImage( GL_RGBA8, width, height );
	}
	for ( i = 0 ; i < MAX_GLOW_LEVELS ; i++ ) {
		width = Max( ( width + 1 ) / 2, 1 );
		height = Max( ( height + 1 ) / 2, 1 );
		if ( i > 0 && height < MIN_GLOW_HEIGHT ) {
			break;
		}
		glow->levelSize[i][0] = width;
		glow->levelSize[i][1] = height;
		glow->levelImages[i] = RB_CreateGlowImage( GL_R11F_G11F_B10F_, width, height );
	}
	glow->numLevels = i;

	qglGenFramebuffers( glow->numLevels, glow->framebuffers );
	for ( i = 0 ; i < glow->numLevels ; i++ ) {
		qglBindFramebuffer( GL_FRAMEBUFFER_, glow->framebuffers[i] );
		qglFramebufferTexture2D( GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, glow->levelImages[i], 0 );
		if ( qglCheckFramebufferStatus( GL_FRAMEBUFFER_ ) != GL_FRAMEBUFFER_COMPLETE_ ) {
			common->Warning( "glow not available, image of size %i x %i failed", glow->levelSize[i][0], glow->levelSize[i][1] );
			glowAvailable = false;
			break;
		}
	}
	qglBindFramebuffer( GL_FRAMEBUFFER_, 0 );
	return glow;
}

/*
==================
RB_CopyGlowScene
==================
*/
static void RB_CopyGlowScene( int index ) {
	const idScreenRect &viewport = backEnd.viewDef->viewport;

	qglBindTexture( GL_TEXTURE_2D, currentGlow->sceneImages[index] );
	qglReadBuffer( GL_BACK );		// screenshots change it
	qglCopyTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, tr.viewportOffset[0] + viewport.x1, tr.viewportOffset[1] + viewport.y1,
							currentGlow->width, currentGlow->height );
}

/*
==================
RB_BeginGlowTextures

The images of the glow are not known to the image manager
==================
*/
static void RB_BeginGlowTextures( void ) {
	GL_SelectTexture( 1 );
	globalImages->BindNull();
	GL_SelectTexture( 0 );
	globalImages->BindNull();
}

/*
==================
RB_EndGlowTextures
==================
*/
static void RB_EndGlowTextures( void ) {
	qglBindTexture( GL_TEXTURE_2D, 0 );
	globalImages->BindNull();
}

/*
==================
RB_Glow_BeginEmissive

Called before the shader passes that don't depend on lights
==================
*/
void RB_Glow_BeginEmissive( void ) {
	const viewDef_t *view = backEnd.viewDef;

	currentGlow = NULL;
	if ( !glowAvailable || !r_glow.GetBool() || r_glowStrength.GetFloat() <= 0.0f || r_skipAmbient.GetBool() ) {
		return;
	}
	// not for 2D views, and mirrors and cameras are a part of the main view
	if ( !view->viewEntitys || view->isSubview ) {
		return;
	}
	int width = view->viewport.x2 - view->viewport.x1 + 1;
	int height = view->viewport.y2 - view->viewport.y1 + 1;
	if ( width < 32 || height < 32 ) {
		return;
	}

	RB_BeginGlowTextures();
	currentGlow = RB_GetGlowImages( width, height );
	if ( glowAvailable ) {
		RB_CopyGlowScene( 0 );
	} else {
		currentGlow = NULL;
	}
	RB_EndGlowTextures();
}

/*
==================
RB_DrawGlowPass

Covers the current viewport
==================
*/
static void RB_DrawGlowPass( glowProgramType_t type, int imageWidth, int imageHeight, float parm ) {
	idVec4 parms( 1.0f / imageWidth, 1.0f / imageHeight, parm, r_showGlow.GetBool() ? 1.0f : 0.0f );

	qglUseProgram( glowPrograms[type].program );
	qglUniform4fv( glowPrograms[type].parms, 1, parms.ToFloatPtr() );
	qglBegin( GL_TRIANGLES );
	qglVertex2f( -1.0f, -1.0f );
	qglVertex2f( 3.0f, -1.0f );
	qglVertex2f( -1.0f, 3.0f );
	qglEnd();
}

/*
==================
RB_Glow_EndEmissive

Called after the shader passes, adds the glow to the screen
==================
*/
void RB_Glow_EndEmissive( void ) {
	const glowImages_t *glow = currentGlow;
	int		i;

	if ( !glow ) {
		return;
	}

	RB_LogComment( "---------- RB_Glow_EndEmissive ----------\n" );

	RB_BeginGlowTextures();
	RB_CopyGlowScene( 1 );

	qglDisable( GL_STENCIL_TEST );
	qglDisable( GL_SCISSOR_TEST );
	qglDisable( GL_CULL_FACE );
	GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );

	// find the lights
	GL_SelectTexture( 1 );
	qglBindTexture( GL_TEXTURE_2D, glow->sceneImages[1] );
	GL_SelectTexture( 0 );
	qglBindTexture( GL_TEXTURE_2D, glow->sceneImages[0] );
	qglBindFramebuffer( GL_FRAMEBUFFER_, glow->framebuffers[0] );
	qglViewport( 0, 0, glow->levelSize[0][0], glow->levelSize[0][1] );
	RB_DrawGlowPass( GLOW_EXTRACT, glow->width, glow->height, r_glowHighlights.GetFloat() );
	GL_SelectTexture( 1 );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	GL_SelectTexture( 0 );

	// blur
	for ( i = 1 ; i < glow->numLevels ; i++ ) {
		qglBindTexture( GL_TEXTURE_2D, glow->levelImages[i-1] );
		qglBindFramebuffer( GL_FRAMEBUFFER_, glow->framebuffers[i] );
		qglViewport( 0, 0, glow->levelSize[i][0], glow->levelSize[i][1] );
		RB_DrawGlowPass( GLOW_DOWN, glow->levelSize[i-1][0], glow->levelSize[i-1][1], 0.0f );
	}
	GL_State( GLS_SRCBLEND_SRC_ALPHA | GLS_DSTBLEND_ONE_MINUS_SRC_ALPHA | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	for ( i = glow->numLevels - 1 ; i > 0 ; i-- ) {
		qglBindTexture( GL_TEXTURE_2D, glow->levelImages[i] );
		qglBindFramebuffer( GL_FRAMEBUFFER_, glow->framebuffers[i-1] );
		qglViewport( 0, 0, glow->levelSize[i-1][0], glow->levelSize[i-1][1] );
		// the sharpest image is not used, it would only make the light itself brighter
		RB_DrawGlowPass( GLOW_UP, glow->levelSize[i][0], glow->levelSize[i][1], i == 1 ? 1.0f : r_glowSize.GetFloat() );
	}

	// add it to the view, but never above white, so the text on screens stays readable
	const viewDef_t *view = backEnd.viewDef;
	qglBindFramebuffer( GL_FRAMEBUFFER_, 0 );
	qglViewport( tr.viewportOffset[0] + view->viewport.x1, tr.viewportOffset[1] + view->viewport.y1, glow->width, glow->height );
	if ( r_showGlow.GetBool() ) {
		GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	} else {
		GL_State( GLS_SRCBLEND_ONE_MINUS_DST_COLOR | GLS_DSTBLEND_ONE | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	}
	qglBindTexture( GL_TEXTURE_2D, glow->levelImages[0] );
	RB_DrawGlowPass( GLOW_DRAW, glow->levelSize[0][0], glow->levelSize[0][1], r_glowStrength.GetFloat() * 1.75f );

	// back to the view
	qglUseProgram( 0 );
	RB_EndGlowTextures();
	qglEnable( GL_STENCIL_TEST );
	qglEnable( GL_SCISSOR_TEST );
	backEnd.glState.faceCulling = CT_TWO_SIDED;
	GL_Cull( CT_FRONT_SIDED );
	backEnd.currentSpace = NULL;
	currentGlow = NULL;
}
