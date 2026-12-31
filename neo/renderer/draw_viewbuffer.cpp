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

  Off-screen buffer with multisampling for the 3D views.

  With a multisampled window, each effect that needs a copy of the screen has to resolve all samples, everything
  drawn afterwards has to be written to all samples again, and the driver resolves the window once more when the
  frame is shown. With this buffer the main view is resolved once, and the window has no multisampling, so the last
  effects, the hud and the menus are drawn at the normal cost.

  Views of mirrors and cameras stay in the buffer, and are resolved when they are copied to an image. A model in a
  menu has to be drawn over the menu, so that part of the window is copied to the buffer first.

*/

#define GL_RENDERBUFFER_				0x8D41
#define GL_READ_FRAMEBUFFER_			0x8CA8
#define GL_DRAW_FRAMEBUFFER_			0x8CA9
#define GL_DEPTH_STENCIL_ATTACHMENT_	0x821A
#define GL_DEPTH24_STENCIL8_			0x88F0
#define GL_MAX_SAMPLES_					0x8D57

static bool		viewBufferAvailable = false;
static GLuint	viewFramebuffer;				// with multisampling
static GLuint	viewRenderbuffers[2];			// color, depth and stencil
static GLuint	resolveFramebuffer;				// one sample, for idImage::CopyFramebuffer
static GLuint	resolveImage;
static GLuint	copyFramebuffers[2];			// for RB_CopyViewToImage, color and depth
static GLuint	currentTarget = 0;				// framebuffer of the current view, 0 is the window
static bool		lastViewInBuffer = false;		// the last view was a mirror or camera, and is not in the window

/*
==================
R_InitViewBuffer

Called for each new OpenGL context
==================
*/
void R_InitViewBuffer( bool glslAvailable ) {
	GLint	samples = 0;

	viewBufferAvailable = false;
	currentTarget = 0;
	lastViewInBuffer = false;
	if ( glConfig.viewBufferSamples < 2 ) {
		return;
	}
	if ( !glslAvailable ) {
		common->Warning( "no antialiasing, set r_viewBuffer to 0 and restart the video system" );
		return;
	}
	qglGetIntegerv( GL_MAX_SAMPLES_, &samples );
	samples = Min( (int)samples, glConfig.viewBufferSamples );

	qglGenRenderbuffers( 2, viewRenderbuffers );
	qglGenFramebuffers( 1, &viewFramebuffer );
	qglBindFramebuffer( GL_FRAMEBUFFER_, viewFramebuffer );
	for ( int i = 0 ; i < 2 ; i++ ) {
		qglBindRenderbuffer( GL_RENDERBUFFER_, viewRenderbuffers[i] );
		qglRenderbufferStorageMultisample( GL_RENDERBUFFER_, samples, i ? GL_DEPTH24_STENCIL8_ : GL_RGBA8, glConfig.vidWidth, glConfig.vidHeight );
		qglFramebufferRenderbuffer( GL_FRAMEBUFFER_, i ? GL_DEPTH_STENCIL_ATTACHMENT_ : GL_COLOR_ATTACHMENT0_, GL_RENDERBUFFER_, viewRenderbuffers[i] );
	}
	qglBindRenderbuffer( GL_RENDERBUFFER_, 0 );
	bool complete = qglCheckFramebufferStatus( GL_FRAMEBUFFER_ ) == GL_FRAMEBUFFER_COMPLETE_;

	GL_SelectTexture( 0 );
	globalImages->BindNull();
	resolveImage = RB_CreateScreenImage( GL_RGBA8, GL_RGB, GL_NEAREST, glConfig.vidWidth, glConfig.vidHeight );
	qglBindTexture( GL_TEXTURE_2D, 0 );
	qglGenFramebuffers( 1, &resolveFramebuffer );
	qglBindFramebuffer( GL_FRAMEBUFFER_, resolveFramebuffer );
	qglFramebufferTexture2D( GL_FRAMEBUFFER_, GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, resolveImage, 0 );
	complete &= qglCheckFramebufferStatus( GL_FRAMEBUFFER_ ) == GL_FRAMEBUFFER_COMPLETE_;

	qglGenFramebuffers( 2, copyFramebuffers );
	qglBindFramebuffer( GL_FRAMEBUFFER_, copyFramebuffers[1] );
	qglDrawBuffer( GL_NONE );
	qglReadBuffer( GL_NONE );
	qglBindFramebuffer( GL_FRAMEBUFFER_, 0 );

	if ( !complete || qglGetError() != GL_NO_ERROR ) {
		common->Warning( "view buffer failed, set r_viewBuffer to 0 and restart the video system for antialiasing" );
		return;
	}
	viewBufferAvailable = true;
	common->Printf( "view buffer with %i samples\n", (int)samples );
}

/*
==================
RB_ViewBufferActive

True if the current view is drawn to the buffer, and not to the window
==================
*/
bool RB_ViewBufferActive( void ) {
	return currentTarget != 0;
}

/*
==================
RB_BindViewTarget

Only call this if R_InitGLSL succeeded
==================
*/
void RB_BindViewTarget( void ) {
	qglBindFramebuffer( GL_FRAMEBUFFER_, currentTarget );
}

/*
==================
RB_BlitView
==================
*/
static void RB_BlitView( GLuint from, GLuint to, int x, int y, int width, int height, int toX, int toY, GLbitfield bits ) {
	bool scissor = qglIsEnabled( GL_SCISSOR_TEST ) != 0;

	if ( scissor ) {
		qglDisable( GL_SCISSOR_TEST );
	}
	qglBindFramebuffer( GL_READ_FRAMEBUFFER_, from );
	qglBindFramebuffer( GL_DRAW_FRAMEBUFFER_, to );
	if ( !from ) {
		qglReadBuffer( GL_BACK );		// screenshots change it
	}
	qglBlitFramebuffer( x, y, x + width, y + height, toX, toY, toX + width, toY + height, bits, GL_NEAREST );
	if ( scissor ) {
		qglEnable( GL_SCISSOR_TEST );
	}
}

/*
==================
RB_ViewBuffer_BeginView
==================
*/
void RB_ViewBuffer_BeginView( void ) {
	const viewDef_t		*view = backEnd.viewDef;
	const idScreenRect	&viewport = view->viewport;

	lastViewInBuffer = false;
	if ( !viewBufferAvailable || !view->viewEntitys || r_skipRenderContext.GetBool() || r_frontBuffer.GetBool() || com_editors ) {
		return;
	}
	// debug tools that read the screen
	if ( r_showOverDraw.GetInteger() || r_showDepth.GetBool() || r_showIntensity.GetBool() || r_showLightCount.GetInteger()
			|| r_showShadowCount.GetInteger() || r_testGamma.GetInteger() || r_testGammaBias.GetInteger() ) {
		return;
	}
	// the parts of large screenshots
	if ( tr.viewportOffset[0] || tr.viewportOffset[1] || viewport.x1 < 0 || viewport.y1 < 0
			|| viewport.x2 >= glConfig.vidWidth || viewport.y2 >= glConfig.vidHeight ) {
		return;
	}

	currentTarget = viewFramebuffer;
	if ( !backEnd.colorUndefined && !view->isSubview ) {
		RB_BlitView( 0, currentTarget, viewport.x1, viewport.y1, viewport.x2 - viewport.x1 + 1, viewport.y2 - viewport.y1 + 1,
					viewport.x1, viewport.y1, GL_COLOR_BUFFER_BIT );
	}
	RB_BindViewTarget();
}

/*
==================
RB_ViewBuffer_ToWindow

The caller will write the whole view to the window
==================
*/
void RB_ViewBuffer_ToWindow( void ) {
	currentTarget = 0;
	RB_BindViewTarget();
}

/*
==================
RB_ViewBuffer_EndView
==================
*/
void RB_ViewBuffer_EndView( void ) {
	const idScreenRect &viewport = backEnd.viewDef->viewport;

	if ( !currentTarget ) {
		return;
	}
	if ( backEnd.viewDef->isSubview ) {
		lastViewInBuffer = true;
	} else {
		RB_BlitView( currentTarget, 0, viewport.x1, viewport.y1, viewport.x2 - viewport.x1 + 1, viewport.y2 - viewport.y1 + 1,
					viewport.x1, viewport.y1, GL_COLOR_BUFFER_BIT );
	}
	RB_ViewBuffer_ToWindow();
}

/*
==================
RB_CopyViewToImage

The image has to be bound, see draw_glsl.h for the formats
==================
*/
void RB_CopyViewToImage( GLuint image, bool depth, int x, int y, int width, int height ) {
	if ( !currentTarget ) {
		qglReadBuffer( GL_BACK );		// screenshots change it
		qglCopyTexSubImage2D( GL_TEXTURE_2D, 0, 0, 0, x, y, width, height );
		return;
	}
	qglBindFramebuffer( GL_FRAMEBUFFER_, copyFramebuffers[depth] );
	qglFramebufferTexture2D( GL_FRAMEBUFFER_, depth ? GL_DEPTH_STENCIL_ATTACHMENT_ : GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, image, 0 );
	RB_BlitView( currentTarget, copyFramebuffers[depth], x, y, width, height, 0, 0, depth ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT );
	// the image may be deleted
	qglBindFramebuffer( GL_FRAMEBUFFER_, copyFramebuffers[depth] );
	qglFramebufferTexture2D( GL_FRAMEBUFFER_, depth ? GL_DEPTH_STENCIL_ATTACHMENT_ : GL_COLOR_ATTACHMENT0_, GL_TEXTURE_2D, 0, 0 );
	RB_BindViewTarget();
}

/*
==================
RB_BeginReadView

Makes a part of the last or current view available for reading, at the same position
==================
*/
void RB_BeginReadView( int x, int y, int width, int height ) {
	if ( !currentTarget && !lastViewInBuffer ) {
		qglReadBuffer( GL_BACK );
		return;
	}
	int x2 = Min( x + width, glConfig.vidWidth );
	int y2 = Min( y + height, glConfig.vidHeight );
	x = Max( x, 0 );
	y = Max( y, 0 );
	if ( x2 > x && y2 > y ) {
		RB_BlitView( viewFramebuffer, resolveFramebuffer, x, y, x2 - x, y2 - y, x, y, GL_COLOR_BUFFER_BIT );
	}
	qglBindFramebuffer( GL_FRAMEBUFFER_, resolveFramebuffer );
}

/*
==================
RB_EndReadView
==================
*/
void RB_EndReadView( void ) {
	if ( currentTarget || lastViewInBuffer ) {
		RB_BindViewTarget();
	}
}
