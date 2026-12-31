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

#ifndef __DRAW_GLSL_H__
#define __DRAW_GLSL_H__

/*

  OpenGL 3.3 functions for effects that need GLSL programs and off-screen images.
  Only draw_*.cpp files that check R_InitGLSL need this.

*/

// glext.h is older than all of this
#define GL_DEPTH_COMPONENT24_			0x81A6
#define GL_TEXTURE_COMPARE_MODE_		0x884C
#define GL_TEXTURE_COMPARE_FUNC_		0x884D
#define GL_COMPARE_REF_TO_TEXTURE_		0x884E
#define GL_FRAMEBUFFER_					0x8D40
#define GL_FRAMEBUFFER_COMPLETE_		0x8CD5
#define GL_DEPTH_ATTACHMENT_			0x8D00
#define GL_FRAGMENT_SHADER_				0x8B30
#define GL_VERTEX_SHADER_				0x8B31
#define GL_COMPILE_STATUS_				0x8B81
#define GL_LINK_STATUS_					0x8B82
#define GL_TEXTURE_CUBE_MAP_			0x8513
#define GL_TEXTURE_CUBE_MAP_POSITIVE_X_	0x8515
#define GL_CLAMP_TO_EDGE_				0x812F
#define GL_TEXTURE_WRAP_R_				0x8072
#define GL_COLOR_ATTACHMENT0_			0x8CE0
#define GL_R11F_G11F_B10F_				0x8C3A
#define GL_R32F_						0x822E
#define GL_RG16F_						0x822F

extern GLuint	(APIENTRY *qglCreateShader)( GLenum type );
extern void		(APIENTRY *qglShaderSource)( GLuint shader, GLsizei count, const char **string, const GLint *length );
extern void		(APIENTRY *qglCompileShader)( GLuint shader );
extern void		(APIENTRY *qglGetShaderiv)( GLuint shader, GLenum pname, GLint *params );
extern void		(APIENTRY *qglGetShaderInfoLog)( GLuint shader, GLsizei size, GLsizei *length, char *log );
extern GLuint	(APIENTRY *qglCreateProgram)( void );
extern void		(APIENTRY *qglAttachShader)( GLuint program, GLuint shader );
extern void		(APIENTRY *qglBindAttribLocation)( GLuint program, GLuint index, const char *name );
extern void		(APIENTRY *qglLinkProgram)( GLuint program );
extern void		(APIENTRY *qglGetProgramiv)( GLuint program, GLenum pname, GLint *params );
extern void		(APIENTRY *qglGetProgramInfoLog)( GLuint program, GLsizei size, GLsizei *length, char *log );
extern void		(APIENTRY *qglUseProgram)( GLuint program );
extern GLint	(APIENTRY *qglGetUniformLocation)( GLuint program, const char *name );
extern void		(APIENTRY *qglUniform1i)( GLint location, GLint v );
extern void		(APIENTRY *qglUniform4fv)( GLint location, GLsizei count, const GLfloat *v );
extern void		(APIENTRY *qglGenFramebuffers)( GLsizei n, GLuint *ids );
extern void		(APIENTRY *qglBindFramebuffer)( GLenum target, GLuint framebuffer );
extern void		(APIENTRY *qglFramebufferTexture2D)( GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level );
extern GLenum	(APIENTRY *qglCheckFramebufferStatus)( GLenum target );
extern void		(APIENTRY *qglGenSamplers)( GLsizei n, GLuint *samplers );
extern void		(APIENTRY *qglBindSampler)( GLuint unit, GLuint sampler );
extern void		(APIENTRY *qglSamplerParameteri)( GLuint sampler, GLenum pname, GLint param );
extern void		(APIENTRY *qglDeleteFramebuffers)( GLsizei n, const GLuint *ids );
extern void		(APIENTRY *qglGenRenderbuffers)( GLsizei n, GLuint *ids );
extern void		(APIENTRY *qglBindRenderbuffer)( GLenum target, GLuint renderbuffer );
extern void		(APIENTRY *qglRenderbufferStorageMultisample)( GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width, GLsizei height );
extern void		(APIENTRY *qglFramebufferRenderbuffer)( GLenum target, GLenum attachment, GLenum renderbufferTarget, GLuint renderbuffer );
extern void		(APIENTRY *qglBlitFramebuffer)( GLint srcX0, GLint srcY0, GLint srcX1, GLint srcY1, GLint dstX0, GLint dstY0, GLint dstX1, GLint dstY1, GLbitfield mask, GLenum filter );

// loads the functions for a new OpenGL context, returns false if they are not available
bool	R_InitGLSL( void );

// compiles a program, with the defines in front of both shaders. The attributes 8 to 11 are attrTexCoord,
// attrTangent, attrBitangent and attrNormal. Prints the errors and returns 0 if it fails
GLuint	R_CreateGLSLProgram( const char *name, const char *defines, const char *vertexShader, const char *fragmentShader );

/*

  Effects that cover the screen. Their images are not known to the image manager: only bind them between
  RB_BeginScreenTextures and RB_EndScreenTextures, and leave all units except 0 unbound.

*/

// vertex shader for RB_DrawScreenTriangle, writes the texture coordinate to the varying vec2 st
extern const char *screenVertexShader;

GLuint	RB_CreateScreenImage( int internalFormat, int format, int filter, int width, int height );
void	RB_BeginScreenTextures( void );
void	RB_EndScreenTextures( void );

// changes the GL state for drawing full screen, and back to what the view expects
void	RB_BeginScreenPasses( void );
void	RB_EndScreenPasses( void );

// back to the target of the view, with the viewport of the current view
void	RB_BindViewFramebuffer( void );
void	RB_DrawScreenTriangle( void );

/*

  draw_viewbuffer.cpp

*/

// the framebuffer the current view is drawn to, use this instead of framebuffer 0
void	RB_BindViewTarget( void );
bool	RB_ViewBufferActive( void );

// draw the rest of the view to the window. The whole view has to be written
void	RB_ViewBuffer_ToWindow( void );

// draw_glow.cpp, for the color grading: images of the view before and after it was blurred
bool	RB_Glow_GetFinished( GLuint &sceneImage, GLuint &glowImage, idVec4 &parms );

// copies a part of the view to a bound image. The format has to be GL_RGBA8, or for depth GL_DEPTH_COMPONENT24_
// without and GL_DEPTH24_STENCIL8 with an active view buffer
void	RB_CopyViewToImage( GLuint image, bool depth, int x, int y, int width, int height );

#endif /* !__DRAW_GLSL_H__ */
