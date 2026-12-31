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
