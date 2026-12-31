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
void		(APIENTRY *qglGenRenderbuffers)( GLsizei n, GLuint *ids );
void		(APIENTRY *qglBindRenderbuffer)( GLenum target, GLuint renderbuffer );
void		(APIENTRY *qglRenderbufferStorageMultisample)( GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height );
void		(APIENTRY *qglFramebufferRenderbuffer)( GLenum target, GLenum attachment, GLenum renderbufferTarget, GLuint renderbuffer );
void		(APIENTRY *qglBlitFramebuffer)( GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter );

static void		(APIENTRY *qglGenQueries_)( GLsizei n, GLuint *ids );
static void		(APIENTRY *qglQueryCounter)( GLuint id, GLenum target );
static void		(APIENTRY *qglGetQueryObjectui64v)( GLuint id, GLenum pname, unsigned long long *params );

static const struct {
	void **			pointer;
	const char *	name;
} glslFunctions[] = {
	{ (void **)&qglGenQueries_, "glGenQueries" },
	{ (void **)&qglQueryCounter, "glQueryCounter" },
	{ (void **)&qglGetQueryObjectui64v, "glGetQueryObjectui64v" },
	{ (void **)&qglCreateShader, "glCreateShader" },
	{ (void **)&qglGenRenderbuffers, "glGenRenderbuffers" },
	{ (void **)&qglBindRenderbuffer, "glBindRenderbuffer" },
	{ (void **)&qglRenderbufferStorageMultisample, "glRenderbufferStorageMultisample" },
	{ (void **)&qglFramebufferRenderbuffer, "glFramebufferRenderbuffer" },
	{ (void **)&qglBlitFramebuffer, "glBlitFramebuffer" },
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

  r_showGPUTimes: a time stamp is written at the start of each part of the frame, and read a few frames later so
  the graphics card doesn't have to wait. Parts with the same name are added together.

*/

static idCVar r_showGPUTimes( "r_showGPUTimes", "0", CVAR_RENDERER | CVAR_INTEGER, "print the average time the graphics card needs for the parts of a frame, every this many frames", 0, 1000 );

static const int	GPU_TIME_FRAMES = 4;
static const int	MAX_GPU_TIMES = 512;			// in a frame
static const int	MAX_GPU_TIME_PARTS = 32;

typedef struct {
	int				num;
	const char *	names[MAX_GPU_TIMES];
	GLuint			queries[MAX_GPU_TIMES];
} gpuTimeFrame_t;

static bool				gpuTimesAvailable = false;
static gpuTimeFrame_t	gpuTimeFrames[GPU_TIME_FRAMES];
static int				gpuTimeFrame;
static int				numGPUTimeParts;
static const char *		gpuTimePartNames[MAX_GPU_TIME_PARTS];
static double			gpuTimePartSums[MAX_GPU_TIME_PARTS];
static int				numGPUTimeSums;				// frames

/*
==================
R_InitGPUTimes

Called for each new OpenGL context
==================
*/
static void R_InitGPUTimes( bool available ) {
	gpuTimesAvailable = available;
	memset( gpuTimeFrames, 0, sizeof( gpuTimeFrames ) );
	gpuTimeFrame = numGPUTimeParts = numGPUTimeSums = 0;
}

/*
==================
RB_GPUTime

The name has to be a constant, a part ends where the next one starts
==================
*/
void RB_GPUTime( const char *name ) {
	if ( !gpuTimesAvailable || r_showGPUTimes.GetInteger() <= 0 ) {
		return;
	}
	gpuTimeFrame_t &frame = gpuTimeFrames[gpuTimeFrame];
	if ( frame.num >= MAX_GPU_TIMES - ( name ? 1 : 0 ) ) {
		return;
	}
	if ( !frame.queries[0] ) {
		qglGenQueries_( MAX_GPU_TIMES, frame.queries );
	}
	frame.names[frame.num] = name;
	qglQueryCounter( frame.queries[frame.num], 0x8E28 );	// GL_TIMESTAMP
	frame.num++;
}

/*
==================
RB_EndGPUTimes

Called at the end of a frame
==================
*/
void RB_EndGPUTimes( void ) {
	int		i, j;

	if ( !gpuTimesAvailable || r_showGPUTimes.GetInteger() <= 0 ) {
		return;
	}
	RB_GPUTime( NULL );

	gpuTimeFrame = ( gpuTimeFrame + 1 ) % GPU_TIME_FRAMES;
	gpuTimeFrame_t &frame = gpuTimeFrames[gpuTimeFrame];
	if ( frame.num < 2 ) {
		frame.num = 0;
		return;
	}

	unsigned long long last = 0;
	for ( i = 0 ; i < frame.num ; i++ ) {
		unsigned long long time = 0;
		qglGetQueryObjectui64v( frame.queries[i], 0x8866, &time );	// GL_QUERY_RESULT
		if ( i > 0 ) {
			for ( j = 0 ; j < numGPUTimeParts ; j++ ) {
				if ( gpuTimePartNames[j] == frame.names[i-1] ) {
					break;
				}
			}
			if ( j == numGPUTimeParts && j < MAX_GPU_TIME_PARTS ) {
				gpuTimePartNames[j] = frame.names[i-1];
				gpuTimePartSums[j] = 0.0;
				numGPUTimeParts++;
			}
			if ( j < numGPUTimeParts ) {
				gpuTimePartSums[j] += ( time - last ) * 0.000001;
			}
		}
		last = time;
	}
	frame.num = 0;

	if ( ++numGPUTimeSums >= r_showGPUTimes.GetInteger() ) {
		idStr	text;
		double	total = 0.0;
		for ( i = 0 ; i < numGPUTimeParts ; i++ ) {
			text += va( "  %s %.2f", gpuTimePartNames[i], gpuTimePartSums[i] / numGPUTimeSums );
			total += gpuTimePartSums[i] / numGPUTimeSums;
		}
		common->Printf( "GPU msec: total %.2f%s\n", total, text.c_str() );
		numGPUTimeParts = numGPUTimeSums = 0;
	}
}

/*
==================
R_InitGLSL
==================
*/
bool R_InitGLSL( void ) {
	R_InitGPUTimes( false );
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
	R_InitGPUTimes( true );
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

	RB_BindViewTarget();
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
