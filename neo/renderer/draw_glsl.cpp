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

GLuint	(APIENTRY *qglCreateShader)( GLenum type );
void		(APIENTRY *qglShaderSource)( GLuint shader, GLsizei count, const char **string, const GLint *length );
void		(APIENTRY *qglCompileShader)( GLuint shader );
void		(APIENTRY *qglGetShaderiv)( GLuint shader, GLenum pname, GLint *params );
void		(APIENTRY *qglGetShaderInfoLog)( GLuint shader, GLsizei size, GLsizei *length, char *log );
GLuint	(APIENTRY *qglCreateProgram)( void );
void		(APIENTRY *qglAttachShader)( GLuint program, GLuint shader );
void		(APIENTRY *qglBindAttribLocation)( GLuint program, GLuint index, const char *name );
void		(APIENTRY *qglLinkProgram)( GLuint program );
void		(APIENTRY *qglGetProgramiv)( GLuint program, GLenum pname, GLint *params );
void		(APIENTRY *qglGetProgramInfoLog)( GLuint program, GLsizei size, GLsizei *length, char *log );
void		(APIENTRY *qglUseProgram)( GLuint program );
GLint	(APIENTRY *qglGetUniformLocation)( GLuint program, const char *name );
void		(APIENTRY *qglUniform1i)( GLint location, GLint v );
void		(APIENTRY *qglUniform4fv)( GLint location, GLsizei count, const GLfloat *v );
void		(APIENTRY *qglGenFramebuffers)( GLsizei n, GLuint *ids );
void		(APIENTRY *qglBindFramebuffer)( GLenum target, GLuint framebuffer );
void		(APIENTRY *qglFramebufferTexture2D)( GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level );
GLenum	(APIENTRY *qglCheckFramebufferStatus)( GLenum target );
void		(APIENTRY *qglGenSamplers)( GLsizei n, GLuint *samplers );
void		(APIENTRY *qglBindSampler)( GLuint unit, GLuint sampler );
void		(APIENTRY *qglSamplerParameteri)( GLuint sampler, GLenum pname, GLint param );
void		(APIENTRY *qglDeleteFramebuffers)( GLsizei n, const GLuint *ids );

static const struct {
	void **			pointer;
	const char *	name;
} glslFunctions[] = {
	{ (void **)&qglCreateShader, "glCreateShader" },
	{ (void **)&qglShaderSource, "glShaderSource" },
	{ (void **)&qglCompileShader, "glCompileShader" },
	{ (void **)&qglGetShaderiv, "glGetShaderiv" },
	{ (void **)&qglGetShaderInfoLog, "glGetShaderInfoLog" },
	{ (void **)&qglCreateProgram, "glCreateProgram" },
	{ (void **)&qglAttachShader, "glAttachShader" },
	{ (void **)&qglBindAttribLocation, "glBindAttribLocation" },
	{ (void **)&qglLinkProgram, "glLinkProgram" },
	{ (void **)&qglGetProgramiv, "glGetProgramiv" },
	{ (void **)&qglGetProgramInfoLog, "glGetProgramInfoLog" },
	{ (void **)&qglUseProgram, "glUseProgram" },
	{ (void **)&qglGetUniformLocation, "glGetUniformLocation" },
	{ (void **)&qglUniform1i, "glUniform1i" },
	{ (void **)&qglUniform4fv, "glUniform4fv" },
	{ (void **)&qglGenFramebuffers, "glGenFramebuffers" },
	{ (void **)&qglBindFramebuffer, "glBindFramebuffer" },
	{ (void **)&qglFramebufferTexture2D, "glFramebufferTexture2D" },
	{ (void **)&qglCheckFramebufferStatus, "glCheckFramebufferStatus" },
	{ (void **)&qglGenSamplers, "glGenSamplers" },
	{ (void **)&qglBindSampler, "glBindSampler" },
	{ (void **)&qglSamplerParameteri, "glSamplerParameteri" },
	{ (void **)&qglDeleteFramebuffers, "glDeleteFramebuffers" }
};

/*
==================
R_InitGLSL
==================
*/
bool R_InitGLSL( void ) {
	if ( !glConfig.allowARB2Path || atof( glConfig.version_string ) < 3.3 ) {
		return false;
	}
	for ( int i = 0 ; i < sizeof( glslFunctions ) / sizeof( glslFunctions[0] ) ; i++ ) {
		*glslFunctions[i].pointer = (void *)GLimp_ExtensionPointer( glslFunctions[i].name );
		if ( !*glslFunctions[i].pointer ) {
			common->Printf( "%s is missing\n", glslFunctions[i].name );
			return false;
		}
	}
	return true;
}

/*
==================
R_CreateGLSLProgram
==================
*/
GLuint R_CreateGLSLProgram( const char *name, const char *defines, const char *vertexShader, const char *fragmentShader ) {
	const char	*source[3];
	char		log[2048];
	GLint		ok;

	source[0] = "#version 130\n";
	source[1] = defines;

	GLuint program = qglCreateProgram();
	for ( int i = 0 ; i < 2 ; i++ ) {
		GLuint shader = qglCreateShader( i ? GL_FRAGMENT_SHADER_ : GL_VERTEX_SHADER_ );
		source[2] = i ? fragmentShader : vertexShader;
		qglShaderSource( shader, 3, source, NULL );
		qglCompileShader( shader );
		qglGetShaderiv( shader, GL_COMPILE_STATUS_, &ok );
		if ( !ok ) {
			log[0] = '\0';
			qglGetShaderInfoLog( shader, sizeof( log ), NULL, log );
			common->Printf( "%s shader: %s\n", name, log );
			return 0;
		}
		qglAttachShader( program, shader );
	}

	// same numbers as for the ARB programs
	qglBindAttribLocation( program, 8, "attrTexCoord" );
	qglBindAttribLocation( program, 9, "attrTangent" );
	qglBindAttribLocation( program, 10, "attrBitangent" );
	qglBindAttribLocation( program, 11, "attrNormal" );
	qglLinkProgram( program );
	qglGetProgramiv( program, GL_LINK_STATUS_, &ok );
	if ( !ok ) {
		log[0] = '\0';
		qglGetProgramInfoLog( program, sizeof( log ), NULL, log );
		common->Printf( "%s program: %s\n", name, log );
		return 0;
	}
	return program;
}

const char *screenVertexShader =
	"varying vec2 st;\n"
	"void main() {\n"
	"	st = gl_Vertex.xy * 0.5 + 0.5;\n"
	"	gl_Position = gl_Vertex;\n"
	"}\n";

/*
==================
RB_CreateScreenImage

Leaves the image bound to the active texture unit
==================
*/
GLuint RB_CreateScreenImage( int internalFormat, int format, int filter, int width, int height ) {
	GLuint image;

	qglGenTextures( 1, &image );
	qglBindTexture( GL_TEXTURE_2D, image );
	qglTexImage2D( GL_TEXTURE_2D, 0, internalFormat, width, height, 0, format, format == GL_DEPTH_COMPONENT ? GL_UNSIGNED_INT : GL_UNSIGNED_BYTE, NULL );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, filter );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, filter );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE_ );
	qglTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE_ );
	return image;
}

/*
==================
RB_BeginScreenTextures
==================
*/
void RB_BeginScreenTextures( void ) {
	GL_SelectTexture( 1 );
	globalImages->BindNull();
	GL_SelectTexture( 0 );
	globalImages->BindNull();
}

/*
==================
RB_EndScreenTextures
==================
*/
void RB_EndScreenTextures( void ) {
	qglBindTexture( GL_TEXTURE_2D, 0 );
	globalImages->BindNull();
}

/*
==================
RB_BeginScreenPasses
==================
*/
void RB_BeginScreenPasses( void ) {
	qglDisable( GL_STENCIL_TEST );
	qglDisable( GL_SCISSOR_TEST );
	qglDisable( GL_CULL_FACE );
}

/*
==================
RB_EndScreenPasses
==================
*/
void RB_EndScreenPasses( void ) {
	qglUseProgram( 0 );
	qglEnable( GL_STENCIL_TEST );
	qglEnable( GL_SCISSOR_TEST );
	backEnd.glState.faceCulling = CT_TWO_SIDED;
	GL_Cull( CT_FRONT_SIDED );
	backEnd.currentSpace = NULL;
}

/*
==================
RB_BindViewFramebuffer
==================
*/
void RB_BindViewFramebuffer( void ) {
	const idScreenRect &viewport = backEnd.viewDef->viewport;

	qglBindFramebuffer( GL_FRAMEBUFFER_, 0 );
	qglViewport( tr.viewportOffset[0] + viewport.x1, tr.viewportOffset[1] + viewport.y1,
				viewport.x2 - viewport.x1 + 1, viewport.y2 - viewport.y1 + 1 );
}

/*
==================
RB_DrawScreenTriangle

Covers the current viewport
==================
*/
void RB_DrawScreenTriangle( void ) {
	qglBegin( GL_TRIANGLES );
	qglVertex2f( -1.0f, -1.0f );
	qglVertex2f( 3.0f, -1.0f );
	qglVertex2f( -1.0f, 3.0f );
	qglEnd();
}
