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

  Contact shading, soft darkening in corners and where objects touch (screen space ambient occlusion).

  After the lights are drawn, the depth is needed in an image. Copying a multisampled depth buffer is slow, so
  medium quality draws the depth of the view again with half the resolution. High quality makes the copy, which
  is exact at the edges of objects. For each pixel of an image with half the resolution,
  points on a spiral around it are compared with the plane of the surface. Points in front of it block a part of
  the light that comes from all directions. The result is blurred, but not over the edges of objects, and
  multiplied with the screen. Surfaces that emit light are drawn after this, so they are not darkened.

  The weapon of the player has its own depth range, see RB_EnterWeaponDepthHack, and is left out.

*/

static idCVar r_contactShading( "r_contactShading", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_INTEGER, "soft darkening in corners and below objects, 0 = off, 1 = medium, 2 = high quality", 0, 2, idCmdSystem::ArgCompletion_Integer<0,2> );
static idCVar r_contactShadingStrength( "r_contactShadingStrength", "1", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "darkness of r_contactShading", 0, 3 );
static idCVar r_contactShadingSize( "r_contactShadingSize", "24", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "distance in the world that r_contactShading reaches, the player is 74 high", 4, 64 );
static idCVar r_showContactShading( "r_showContactShading", "0", CVAR_RENDERER | CVAR_BOOL, "only show r_contactShading" );

static const int	MAX_CONTACT_VIEW_SIZES = 3;		// some effects draw a smaller view
static const int	NUM_CONTACT_QUALITIES = 2;

typedef enum {
	CONTACT_DEPTH,
	CONTACT_BLUR,
	CONTACT_DRAW,
	CONTACT_OCCLUSION,								// one for each quality
	NUM_CONTACT_PROGRAMS = CONTACT_OCCLUSION + NUM_CONTACT_QUALITIES
} contactProgramType_t;

typedef struct {
	GLuint			program;
	GLint			parms;
} contactProgram_t;

typedef struct {
	int				width, height;					// 0 if not created yet
	int				lastUsed;						// frame
	int				halfWidth, halfHeight;
	GLuint			depthImages[2];					// drawn with half the resolution, copy of the depth buffer
	GLuint			depthFramebuffer;				// for the first one
	GLuint			images[3];						// distance, occlusion and distance, blurred horizontally
	GLuint			framebuffers[3];
	bool			viewBuffer;					// format of depthImages[1]
} contactImages_t;

static bool				contactAvailable = false;
static contactProgram_t	contactPrograms[NUM_CONTACT_PROGRAMS];
static contactImages_t	contactImages[MAX_CONTACT_VIEW_SIZES];

static const char *contactFragmentShader =
	"uniform sampler2D image0, image1;\n"
	"// 0: xy = size of a pixel of the half resolution, zw = view position for the distance 1 at the right and top\n"
	"// 1: xy = offset of the projection, zw = depth to distance\n"
	"// 2: x = radius, y = radius in pixels at the distance 1, z = largest radius in pixels, w = strength\n"
	"// 3: xy = direction of the blur, z = 1 for r_showContactShading, w = size of a pixel in the depth image\n"
	"uniform vec4 parms[4];\n"
	"varying vec2 st;\n"
	"\n"
	"// 0 for the weapon of the player\n"
	"float DepthToDistance( float depth ) {\n"
	"	return depth < 0.5 ? 0.0 : parms[1].z / ( depth * 2.0 - 1.0 + parms[1].w );\n"
	"}\n"
	"\n"
	"#ifdef DEPTH\n"
	"// always the same one of the four pixels, or slanted walls would get stripes\n"
	"void main() {\n"
	"	ivec2 size = textureSize( image0, 0 );\n"
	"	ivec2 p = min( ivec2( gl_FragCoord.xy ) * int( parms[3].w ), size - 1 );\n"
	"	gl_FragColor = vec4( DepthToDistance( texelFetch( image0, p, 0 ).x ) );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef SAMPLES\n"
	"vec3 Position( vec2 p ) {\n"
	"	float dist = texture2D( image0, p ).x;\n"
	"	return vec3( ( p * 2.0 - 1.0 + parms[1].xy ) * parms[0].zw, 1.0 ) * dist;\n"
	"}\n"
	"// the side with the smallest difference is on the same surface\n"
	"vec3 Difference( vec3 a, vec3 b, vec3 c ) {\n"
	"	return a.z > 0.0 && ( c.z <= 0.0 || abs( a.z - b.z ) < abs( c.z - b.z ) ) ? b - a : c - b;\n"
	"}\n"
	"void main() {\n"
	"	vec2 center = ( floor( gl_FragCoord.xy ) + 0.5 ) * parms[0].xy;\n"
	"	vec3 p = Position( center );\n"
	"	float radius = parms[2].x;\n"
	"	float pixels = min( parms[2].y / max( p.z, 1.0 ), parms[2].z );\n"
	"	// far away it would only be noise\n"
	"	float fade = clamp( ( pixels - 2.0 ) * 0.25, 0.0, 1.0 );\n"
	"	if ( p.z <= 0.0 || fade == 0.0 ) {\n"
	"		gl_FragColor = vec4( 1.0, p.z, 0.0, 0.0 );\n"
	"		return;\n"
	"	}\n"
	"	vec2 dx = vec2( parms[0].x, 0.0 );\n"
	"	vec2 dy = vec2( 0.0, parms[0].y );\n"
	"	vec3 normal = normalize( cross( Difference( Position( center - dy ), p, Position( center + dy ) ),\n"
	"									Difference( Position( center - dx ), p, Position( center + dx ) ) ) );\n"
	"	float angle = 6.2831853 * fract( 52.9829189 * fract( dot( gl_FragCoord.xy, vec2( 0.06711056, 0.00583715 ) ) ) );\n"
	"	vec2 dir = vec2( cos( angle ), sin( angle ) );\n"
	"	const mat2 golden = mat2( -0.7373688, 0.6754903, -0.6754903, -0.7373688 );\n"
	"	float bias = 0.1 + p.z * 0.002;\n"
	"	float sum = 0.0;\n"
	"	for ( int i = 0; i < SAMPLES; i++ ) {\n"
	"		vec2 o = floor( dir * ( ( float( i ) + 0.5 ) / float( SAMPLES ) * pixels + 1.0 ) + 0.5 );\n"
	"		vec3 q = Position( center + o * parms[0].xy );\n"
	"		vec3 v = q - p;\n"
	"		float d2 = dot( v, v );\n"
	"		float weight = max( 1.0 - d2 / ( radius * radius ), 0.0 );\n"
	"		if ( q.z > 0.0 ) {\n"
	"			sum += weight * clamp( ( dot( v, normal ) - bias ) * inversesqrt( d2 + 0.01 ), 0.0, 1.0 );\n"
	"		}\n"
	"		dir = golden * dir;\n"
	"	}\n"
	"	float light = 1.0 - clamp( sum / float( SAMPLES ) * 2.0 * parms[2].w * fade, 0.0, 0.9 );\n"
	"	gl_FragColor = vec4( light, p.z, 0.0, 0.0 );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef BLUR\n"
	"void main() {\n"
	"	vec2 c = texture2D( image0, st ).xy;\n"
	"	float sum = c.x;\n"
	"	float total = 1.0;\n"
	"	float scale = 1.0 / ( 0.02 * c.y + 0.5 );\n"
	"	for ( int i = -3; i <= 3; i++ ) {\n"
	"		if ( i != 0 ) {\n"
	"			vec2 s = texture2D( image0, st + parms[3].xy * float( i ) ).xy;\n"
	"			float weight = ( 1.0 - abs( float( i ) ) * 0.2 ) * max( 1.0 - abs( s.y - c.y ) * scale, 0.0 );\n"
	"			sum += s.x * weight;\n"
	"			total += weight;\n"
	"		}\n"
	"	}\n"
	"	gl_FragColor = vec4( sum / total, c.y, 0.0, 0.0 );\n"
	"}\n"
	"#endif\n"
	"\n"
	"#ifdef DRAW\n"				// image0 = occlusion, image1 = depth
	"void main() {\n"
	"	float dist = DepthToDistance( texture2D( image1, st ).x );\n"
	"	// the pixels of the smaller image that are at the same distance\n"
	"	vec2 p = st / parms[0].xy - 0.5;\n"
	"	vec2 f = fract( p );\n"
	"	p = ( floor( p ) + 0.5 ) * parms[0].xy;\n"
	"	vec2 a = texture2D( image0, p ).xy;\n"
	"	vec2 b = texture2D( image0, p + vec2( parms[0].x, 0.0 ) ).xy;\n"
	"	vec2 c = texture2D( image0, p + vec2( 0.0, parms[0].y ) ).xy;\n"
	"	vec2 d = texture2D( image0, p + parms[0].xy ).xy;\n"
	"	vec4 weight = vec4( ( 1.0 - f.x ) * ( 1.0 - f.y ), f.x * ( 1.0 - f.y ), ( 1.0 - f.x ) * f.y, f.x * f.y );\n"
	"	weight *= max( 1.0 - abs( vec4( a.y, b.y, c.y, d.y ) - dist ) / ( 0.02 * dist + 0.5 ), 0.001 );\n"
	"	float light = dot( weight, vec4( a.x, b.x, c.x, d.x ) ) / dot( weight, vec4( 1.0 ) );\n"
	"	if ( dist <= 0.0 ) {\n"
	"		light = 1.0;\n"
	"	}\n"
	"	if ( light > 0.998 && parms[3].z == 0.0 ) {\n"
	"		discard;\n"			// much faster with multisampling
	"	}\n"
	"	gl_FragColor = vec4( light );\n"
	"}\n"
	"#endif\n";

/*
==================
R_InitContactShading

Called for each new OpenGL context
==================
*/
void R_InitContactShading( bool glslAvailable ) {
	static const char *defines[NUM_CONTACT_PROGRAMS] = { "#define DEPTH\n", "#define BLUR\n", "#define DRAW\n", "#define SAMPLES 8\n", "#define SAMPLES 16\n" };

	contactAvailable = false;
	memset( contactImages, 0, sizeof( contactImages ) );
	memset( contactPrograms, 0, sizeof( contactPrograms ) );
	if ( !glslAvailable ) {
		common->Printf( "contact shading needs OpenGL 3.3\n" );
		return;
	}

	for ( int i = 0 ; i < NUM_CONTACT_PROGRAMS ; i++ ) {
		contactProgram_t &prog = contactPrograms[i];
		prog.program = R_CreateGLSLProgram( "contact shading", defines[i], screenVertexShader, contactFragmentShader );
		if ( !prog.program ) {
			return;
		}
		prog.parms = qglGetUniformLocation( prog.program, "parms" );
		qglUseProgram( prog.program );
		qglUniform1i( qglGetUniformLocation( prog.program, "image0" ), 0 );
		qglUniform1i( qglGetUniformLocation( prog.program, "image1" ), 1 );
		qglUseProgram( 0 );
	}
	contactAvailable = true;
	common->Printf( "contact shading available\n" );
}

/*
==================
RB_GetContactImages

The active texture unit must be 0. Its binding is changed.
==================
*/
static const contactImages_t *RB_GetContactImages( int width, int height ) {
	int		i;
	contactImages_t *contact = &contactImages[0];

	for ( i = 0 ; i < MAX_CONTACT_VIEW_SIZES ; i++ ) {
		if ( contactImages[i].width == width && contactImages[i].height == height && contactImages[i].viewBuffer == RB_ViewBufferActive() ) {
			contactImages[i].lastUsed = backEnd.frameCount;
			return &contactImages[i];
		}
		if ( contactImages[i].lastUsed < contact->lastUsed ) {
			contact = &contactImages[i];
		}
	}

	// replace the size that was not used for the longest time
	if ( contact->width ) {
		qglDeleteTextures( 2, contact->depthImages );
		qglDeleteFramebuffers( 1, &contact->depthFramebuffer );
		qglDeleteTextures( 3, contact->images );
		qglDeleteFramebuffers( 3, contact->framebuffers );
	}
	contact->width = width;
	contact->height = height;
	contact->lastUsed = backEnd.frameCount;
	contact->halfWidth = ( width + 1 ) / 2;
	contact->halfHeight = ( height + 1 ) / 2;
	contact->depthImages[0] = RB_CreateScreenImage( GL_DEPTH_COMPONENT24_, GL_DEPTH_COMPONENT, GL_NEAREST, contact->halfWidth, contact->halfHeight );
	contact->depthImages[1] = RB_CreateScreenImage( GL_DEPTH_COMPONENT24_, GL_DEPTH_COMPONENT, GL_NEAREST, width, height );
	contact->viewBuffer = RB_ViewBufferActive();
	if ( contact->viewBuffer ) {
		// it can only be copied with the same format
		qglTexImage2D( GL_TEXTURE_2D, 0, 0x88F0, width, height, 0, 0x84F9, 0x84FA, NULL );	// GL_DEPTH24_STENCIL8, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8
	}
	qglGenFramebuffers( 1, &contact->depthFramebuffer );
	qglBindFramebuffer( GL_FRAMEBUFFER_, contact->depthFramebuffer );
	qglFramebufferTexture2D( GL_FRAMEBUFFER_, GL_DEPTH_ATTACHMENT_, GL_TEXTURE_2D, contact->depthImages[0], 0 );
	qglDrawBuffer( GL_NONE );
	qglReadBuffer( GL_NONE );
	if ( qglCheckFramebufferStatus( GL_FRAMEBUFFER_ ) != GL_FRAMEBUFFER_COMPLETE_ ) {
		common->Warning( "contact shading not available, depth image of size %i x %i failed", contact->halfWidth, contact->halfHeight );
		contactAvailable = false;
	}
	qglGenFramebuffers( 3, contact->framebuffers );
	for ( i = 0 ; i < 3 ; i++ ) {
		contact->images[i] = RB_CreateScreenImage( i == 0 ? GL_R32F_ : GL_RG16F_, GL_RGB, GL_NEAREST, contact->halfWidth, contact->halfHeight );
		qglBindFramebuffer( GL_FRAMEBUFFER_, contact->framebuffers[i] );
		qglFramebufferTexture2D( GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, contact->images[i], 0 );
		if ( qglCheckFramebufferStatus( GL_FRAMEBUFFER_ ) != GL_FRAMEBUFFER_COMPLETE_ ) {
			common->Warning( "contact shading not available, image of size %i x %i failed", contact->halfWidth, contact->halfHeight );
			contactAvailable = false;
		}
	}
	RB_BindViewTarget();
	return contact;
}

/*
==================
RB_DrawContactPass
==================
*/
static void RB_DrawContactPass( int type, GLuint image, const idVec4 parms[4] ) {
	qglBindTexture( GL_TEXTURE_2D, image );
	qglUseProgram( contactPrograms[type].program );
	qglUniform4fv( contactPrograms[type].parms, 4, parms[0].ToFloatPtr() );
	RB_DrawScreenTriangle();
}

/*
==================
RB_ContactShading

Called after the lights are drawn, before the surfaces that emit light
==================
*/
void RB_ContactShading( void ) {
	const viewDef_t *view = backEnd.viewDef;

	if ( !contactAvailable || r_contactShading.GetInteger() < 1 || r_contactShadingStrength.GetFloat() <= 0.0f ) {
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

	RB_LogComment( "---------- RB_ContactShading ----------\n" );

	RB_GPUTime( "contact depth" );
	RB_BeginScreenTextures();
	const contactImages_t *contact = RB_GetContactImages( width, height );
	if ( !contactAvailable ) {
		RB_EndScreenTextures();
		return;
	}

	bool copyDepth = r_contactShading.GetInteger() > 1;
	GLuint depthImage = contact->depthImages[copyDepth];
	if ( !copyDepth ) {
		RB_EndScreenTextures();
		qglBindFramebuffer( GL_FRAMEBUFFER_, contact->depthFramebuffer );
		qglViewport( 0, 0, contact->halfWidth, contact->halfHeight );
		qglDisable( GL_SCISSOR_TEST );
		GL_State( GLS_DEFAULT );
		qglClear( GL_DEPTH_BUFFER_BIT );
		backEnd.currentSpace = NULL;
		RB_STD_FillDepthBuffer( (drawSurf_t **)&view->drawSurfs[0], view->numDrawSurfs );
		qglStencilFunc( GL_ALWAYS, 128, 255 );
		RB_BeginScreenTextures();
	} else {
		qglBindTexture( GL_TEXTURE_2D, depthImage );
		RB_CopyViewToImage( depthImage, true, tr.viewportOffset[0] + view->viewport.x1, tr.viewportOffset[1] + view->viewport.y1, width, height );
	}

	RB_GPUTime( "contact" );
	const float *m = view->projectionMatrix;
	float radius = r_contactShadingSize.GetFloat();
	idVec4 parms[4];
	parms[0].Set( 1.0f / contact->halfWidth, 1.0f / contact->halfHeight, 1.0f / m[0], 1.0f / m[5] );
	parms[1].Set( m[8], m[9], m[14], m[10] );
	parms[2].Set( radius, radius * m[5] * 0.5f * contact->halfHeight, contact->halfHeight * 0.15f, r_contactShadingStrength.GetFloat() * 1.5f );
	parms[3].Set( 0.0f, 0.0f, 0.0f, copyDepth ? 2.0f : 1.0f );

	RB_BeginScreenPasses();
	GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ZERO | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	qglViewport( 0, 0, contact->halfWidth, contact->halfHeight );
	qglBindFramebuffer( GL_FRAMEBUFFER_, contact->framebuffers[0] );
	RB_DrawContactPass( CONTACT_DEPTH, depthImage, parms );
	qglBindFramebuffer( GL_FRAMEBUFFER_, contact->framebuffers[1] );
	RB_DrawContactPass( CONTACT_OCCLUSION + r_contactShading.GetInteger() - 1, contact->images[0], parms );
	parms[3].Set( parms[0].x, 0.0f, 0.0f, 0.0f );
	qglBindFramebuffer( GL_FRAMEBUFFER_, contact->framebuffers[2] );
	RB_DrawContactPass( CONTACT_BLUR, contact->images[1], parms );
	parms[3].Set( 0.0f, parms[0].y, 0.0f, 0.0f );
	qglBindFramebuffer( GL_FRAMEBUFFER_, contact->framebuffers[1] );
	RB_DrawContactPass( CONTACT_BLUR, contact->images[2], parms );

	RB_GPUTime( "contact draw" );
	RB_BindViewFramebuffer();
	if ( r_showContactShading.GetBool() ) {
		parms[3].z = 1.0f;
	} else {
		GL_State( GLS_SRCBLEND_ZERO | GLS_DSTBLEND_SRC_COLOR | GLS_DEPTHMASK | GLS_DEPTHFUNC_ALWAYS );
	}
	GL_SelectTexture( 1 );
	qglBindTexture( GL_TEXTURE_2D, depthImage );
	GL_SelectTexture( 0 );
	RB_DrawContactPass( CONTACT_DRAW, contact->images[1], parms );
	GL_SelectTexture( 1 );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	GL_SelectTexture( 0 );

	RB_EndScreenTextures();
	RB_EndScreenPasses();
}
