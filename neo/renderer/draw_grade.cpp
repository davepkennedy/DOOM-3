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

  Color grading of the finished 3D view, before the hud and menus are drawn.

  The contrast curve keeps black, white and the point around which it turns (GRADE_PIVOT). That is a dark gray,
  because most of the game is dark, and a curve around the middle would make it even darker.

*/

static idCVar r_colorGrading( "r_colorGrading", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_BOOL, "adjust the contrast and colors of the view" );
static idCVar r_colorGradingContrast( "r_colorGradingContrast", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "contrast of r_colorGrading, 0 = original", 0, 2 );
static idCVar r_colorGradingSaturation( "r_colorGradingSaturation", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "how much r_colorGrading adds to weak colors, 0 = original, -4 = black and white", -4, 4 );
static idCVar r_colorGradingTint( "r_colorGradingTint", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "how much r_colorGrading makes dark areas cooler and bright areas warmer, 0 = original", 0, 4 );

static bool		gradeAvailable = false;
static GLuint	gradePrograms[3];					// drawn over the view, to the window, to the window with glow
static GLint	gradeParms[3];
static GLuint	gradeImage;							// copy of the view
static int		gradeImageSize[2];					// large enough for all views, 0 if not created yet

static const char *gradeFragmentShader =
	"#define GRADE_PIVOT 0.11\n"
	"uniform sampler2D image0, image1;\n"
	"uniform vec4 parms[3];\n"						// contrast, saturation, tint, unused, offset of the view on the screen, glow
	"varying vec2 st;\n"
	"const vec3 luminance = vec3( 0.3, 0.59, 0.11 );\n"
	"void main() {\n"
	"	vec3 original = texelFetch( image0, ivec2( gl_FragCoord.xy - parms[1].xy ), 0 ).xyz;\n"
	"	float noise = fract( 52.9829189 * fract( dot( gl_FragCoord.xy, vec2( 0.06711056, 0.00583715 ) ) ) ) - 0.5;\n"
	"#ifdef GLOW\n"
	"	// same as GLOW_DRAW in draw_glow.cpp\n"
	"	vec3 glow = texture2D( image1, st ).xyz * parms[2].z;\n"
	"	glow = clamp( glow + noise * min( max( glow.x, max( glow.y, glow.z ) ), 1.0 / 255.0 ), 0.0, 1.0 );\n"
	"	original += glow * ( 1.0 - original );\n"
	"#endif\n"
	"	vec3 c = original;\n"
	"	float light = dot( c, luminance );\n"
	"\n"
	"	// the same factor for all colors, and none gets too bright, so the hue doesn't change\n"
	"	float curve = light + parms[0].x * light * ( 1.0 - light ) * ( light - GRADE_PIVOT );\n"
	"	float strongest = max( c.x, max( c.y, c.z ) );\n"
	"	float scale = min( curve / max( light, 0.0001 ), 1.0 / max( strongest, 0.0001 ) );\n"
	"	c *= scale;\n"
	"	curve = light * scale;\n"
	"	strongest *= scale;\n"
	"\n"
	"	// strong colors, like hell and warning lights, don't need more\n"
	"	float saturation = 1.0 - min( c.x, min( c.y, c.z ) ) / max( strongest, 0.0001 );\n"
	"	c = mix( vec3( curve ), c, 1.0 + parms[0].y * ( parms[0].y > 0.0 ? ( 1.0 - saturation ) : 1.0 ) );\n"
	"\n"
	"	// white stays white\n"
	"	c *= 1.0 + parms[0].z * ( 1.0 - curve ) * mix( vec3( -0.5, 0.05, 0.6 ), vec3( 0.4, 0.0, -0.5 ), smoothstep( 0.0, 0.6, curve ) );\n"
	"\n"
	"	c = clamp( c, 0.0, 1.0 );\n"
	"\n"
	"	// noise, because the curve would show steps between dark colors\n"
	"	c = floor( c * 255.0 + 0.5 + noise * min( abs( c - original ) * 255.0, 1.0 ) ) / 255.0;\n"
	"#ifndef WINDOW\n"
	"	vec3 change = abs( c - original );\n"
	"	if ( max( change.x, max( change.y, change.z ) ) < 0.5 / 255.0 ) {\n"
	"		discard;\n"									// faster with multisampling
	"	}\n"
	"#endif\n"
	"	gl_FragColor = vec4( c, 1.0 );\n"
	"}\n";

/*
==================
R_InitColorGrading

Called for each new OpenGL context
==================
*/
void R_InitColorGrading( bool glslAvailable ) {
	gradeAvailable = false;
	gradeImage = 0;
	gradeImageSize[0] = gradeImageSize[1] = 0;
	if ( !glslAvailable ) {
		common->Printf( "color grading needs OpenGL 3.3\n" );
		return;
	}

	static const char *defines[3] = { "", "#define WINDOW\n", "#define WINDOW\n#define GLOW\n" };
	for ( int i = 0 ; i < 3 ; i++ ) {
		gradePrograms[i] = R_CreateGLSLProgram( "color grading", defines[i], screenVertexShader, gradeFragmentShader );
		if ( !gradePrograms[i] ) {
			return;
		}
		gradeParms[i] = qglGetUniformLocation( gradePrograms[i], "parms" );
		qglUseProgram( gradePrograms[i] );
		qglUniform1i( qglGetUniformLocation( gradePrograms[i], "image0" ), 0 );
		qglUniform1i( qglGetUniformLocation( gradePrograms[i], "image1" ), 1 );
		qglUseProgram( 0 );
	}
	gradeAvailable = true;
	common->Printf( "color grading available\n" );
}

/*
==================
RB_ColorGradingEnabled

For the current view
==================
*/
bool RB_ColorGradingEnabled( void ) {
	const viewDef_t *view = backEnd.viewDef;

	// not for 2D views, and mirrors and cameras are a part of the main view
	return gradeAvailable && r_colorGrading.GetBool() && view->viewEntitys && !view->isSubview
		&& view->viewport.x2 >= view->viewport.x1 && view->viewport.y2 >= view->viewport.y1;
}

/*
==================
RB_ColorGrading

Called after everything in the view is drawn
==================
*/
void RB_ColorGrading( void ) {
	const viewDef_t *view = backEnd.viewDef;

	if ( !RB_ColorGradingEnabled() ) {
		return;
	}
	int x = tr.viewportOffset[0] + view->viewport.x1;
	int y = tr.viewportOffset[1] + view->viewport.y1;
	int width = view->viewport.x2 - view->viewport.x1 + 1;
	int height = view->viewport.y2 - view->viewport.y1 + 1;

	RB_LogComment( "---------- RB_ColorGrading ----------\n" );

	RB_GPUTime( "grade copy" );
	RB_BeginScreenTextures();
	idVec4 parms[3];
	GLuint sceneImage, glowImage;
	int program = RB_ViewBufferActive() ? 1 : 0;
	if ( RB_Glow_GetFinished( sceneImage, glowImage, parms[2] ) ) {
		// it has made a copy of the view
		program = 2;
		GL_SelectTexture( 1 );
		qglBindTexture( GL_TEXTURE_2D, glowImage );
		GL_SelectTexture( 0 );
		qglBindTexture( GL_TEXTURE_2D, sceneImage );
	} else {
		if ( width > gradeImageSize[0] || height > gradeImageSize[1] ) {
			if ( gradeImage ) {
				qglDeleteTextures( 1, &gradeImage );
			}
			gradeImageSize[0] = Max( width, gradeImageSize[0] );
			gradeImageSize[1] = Max( height, gradeImageSize[1] );
			gradeImage = RB_CreateScreenImage( GL_RGBA8, GL_RGB, GL_NEAREST, gradeImageSize[0], gradeImageSize[1] );
		}
		qglBindTexture( GL_TEXTURE_2D, gradeImage );
		RB_CopyViewToImage( gradeImage, false, x, y, width, height );
	}

	RB_GPUTime( "grade draw" );
	parms[0].Set( r_colorGradingContrast.GetFloat() * 0.9f, r_colorGradingSaturation.GetFloat() * 0.25f, r_colorGradingTint.GetFloat() * 0.1f, 0.0f );
	parms[1].Set( x, y, 0.0f, 0.0f );

	RB_BeginScreenPasses();
	GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	if ( program > 0 ) {
		RB_ViewBuffer_ToWindow();
	}
	RB_BindViewFramebuffer();
	qglUseProgram( gradePrograms[program] );
	qglUniform4fv( gradeParms[program], program == 2 ? 3 : 2, parms[0].ToFloatPtr() );
	RB_DrawScreenTriangle();
	if ( program == 2 ) {
		GL_SelectTexture( 1 );
		qglBindTexture( GL_TEXTURE_2D, 0 );
		GL_SelectTexture( 0 );
	}
	RB_EndScreenTextures();
	RB_EndScreenPasses();
}
