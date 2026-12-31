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

/*

  Soft shadows with shadow maps, instead of the stencil shadow volumes.

  The depth of everything that casts a shadow is drawn as seen from the light, to a cube map for lights with
  their origin inside of the light volume, and to a single image for projected and parallel lights. The light
  shader compares the pixels with a disk of points in the shadow map. The size of the disk comes from the
  average distance of the occluders, so shadows are sharp at the object and get softer further away.

  Both sides of the triangles cast a shadow. The shadow volumes only use those that face away from the light,
  but many objects have no bottom, and light would leak in below them with a wide filter. The interactions are
  drawn in the same order as with the stencil shadows, so surfaces with noselfshadow only get the shadows of
  the other surfaces.

*/

static idCVar r_softShadows( "r_softShadows", "2", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_INTEGER, "soft shadows, 0 = off, sharp stencil shadows like the original, 1 = low, 2 = medium, 3 = high quality", 0, 3, idCmdSystem::ArgCompletion_Integer<0,3> );
static idCVar r_softShadowsLightSize( "r_softShadowsLightSize", "5", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_FLOAT, "radius of the light sources for r_softShadows, larger values make softer shadows", 0, 32 );
static idCVar r_softShadowsMapSize( "r_softShadowsMapSize", "1024", CVAR_RENDERER | CVAR_ARCHIVE | CVAR_INTEGER, "largest size of the shadow maps for r_softShadows", 256, 2048 );
static idCVar r_softShadowsBias( "r_softShadowsBias", "0.5", CVAR_RENDERER | CVAR_FLOAT, "distance between a surface and its shadow for r_softShadows" );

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

static GLuint	(APIENTRY *ssCreateShader)( GLenum type );
static void		(APIENTRY *ssShaderSource)( GLuint shader, GLsizei count, const char **string, const GLint *length );
static void		(APIENTRY *ssCompileShader)( GLuint shader );
static void		(APIENTRY *ssGetShaderiv)( GLuint shader, GLenum pname, GLint *params );
static void		(APIENTRY *ssGetShaderInfoLog)( GLuint shader, GLsizei size, GLsizei *length, char *log );
static GLuint	(APIENTRY *ssCreateProgram)( void );
static void		(APIENTRY *ssAttachShader)( GLuint program, GLuint shader );
static void		(APIENTRY *ssBindAttribLocation)( GLuint program, GLuint index, const char *name );
static void		(APIENTRY *ssLinkProgram)( GLuint program );
static void		(APIENTRY *ssGetProgramiv)( GLuint program, GLenum pname, GLint *params );
static void		(APIENTRY *ssGetProgramInfoLog)( GLuint program, GLsizei size, GLsizei *length, char *log );
static void		(APIENTRY *ssUseProgram)( GLuint program );
static GLint	(APIENTRY *ssGetUniformLocation)( GLuint program, const char *name );
static void		(APIENTRY *ssUniform1i)( GLint location, GLint v );
static void		(APIENTRY *ssUniform4fv)( GLint location, GLsizei count, const GLfloat *v );
static void		(APIENTRY *ssGenFramebuffers)( GLsizei n, GLuint *ids );
static void		(APIENTRY *ssBindFramebuffer)( GLenum target, GLuint framebuffer );
static void		(APIENTRY *ssFramebufferTexture2D)( GLenum target, GLenum attachment, GLenum textarget, GLuint texture, GLint level );
static GLenum	(APIENTRY *ssCheckFramebufferStatus)( GLenum target );
static void		(APIENTRY *ssGenSamplers)( GLsizei n, GLuint *samplers );
static void		(APIENTRY *ssBindSampler)( GLuint unit, GLuint sampler );
static void		(APIENTRY *ssSamplerParameteri)( GLuint sampler, GLenum pname, GLint param );

static const struct {
	void **			pointer;
	const char *	name;
} softShadowFunctions[] = {
	{ (void **)&ssCreateShader, "glCreateShader" },
	{ (void **)&ssShaderSource, "glShaderSource" },
	{ (void **)&ssCompileShader, "glCompileShader" },
	{ (void **)&ssGetShaderiv, "glGetShaderiv" },
	{ (void **)&ssGetShaderInfoLog, "glGetShaderInfoLog" },
	{ (void **)&ssCreateProgram, "glCreateProgram" },
	{ (void **)&ssAttachShader, "glAttachShader" },
	{ (void **)&ssBindAttribLocation, "glBindAttribLocation" },
	{ (void **)&ssLinkProgram, "glLinkProgram" },
	{ (void **)&ssGetProgramiv, "glGetProgramiv" },
	{ (void **)&ssGetProgramInfoLog, "glGetProgramInfoLog" },
	{ (void **)&ssUseProgram, "glUseProgram" },
	{ (void **)&ssGetUniformLocation, "glGetUniformLocation" },
	{ (void **)&ssUniform1i, "glUniform1i" },
	{ (void **)&ssUniform4fv, "glUniform4fv" },
	{ (void **)&ssGenFramebuffers, "glGenFramebuffers" },
	{ (void **)&ssBindFramebuffer, "glBindFramebuffer" },
	{ (void **)&ssFramebufferTexture2D, "glFramebufferTexture2D" },
	{ (void **)&ssCheckFramebufferStatus, "glCheckFramebufferStatus" },
	{ (void **)&ssGenSamplers, "glGenSamplers" },
	{ (void **)&ssBindSampler, "glBindSampler" },
	{ (void **)&ssSamplerParameteri, "glSamplerParameteri" }
};

static const int	NUM_SOFT_SHADOW_QUALITIES = 3;
static const int	SHADOW_MAP_UNIT = 8;			// after the images of the interaction
static const float	SHADOW_NEAR_CLIP = 1.0f;		// for occluders close to the light
static const float	SHADOW_MAX_TAN = 3.0f;			// wider projections use a cube map
static const float	SHADOW_CUBE_TAN = 1.15f;		// the filter reaches over the edges of the cube sides

typedef struct {
	GLuint			program;
	GLint			vertexParms;
	GLint			fragmentParms;
	GLint			shadowParms;
} softShadowProgram_t;

typedef struct {
	int				size;							// 0 if not created yet
	GLuint			texture;
	GLuint			framebuffers[6];
} shadowMap_t;

// projection of the current light
typedef struct {
	bool			cube;
	const shadowMap_t *map;
	int				numSides;
	bool			sideVisible[6];
	float			viewMatrix[6][16];
	float			projectionMatrix[16];
	idPlane			sidePlanes[6][4];				// positive side facing out
	idVec4			parms[6];						// shadowParms of the shader
} lightShadow_t;

static bool					softShadowsAvailable = false;
static softShadowProgram_t	softShadowPrograms[NUM_SOFT_SHADOW_QUALITIES][2];		// single image, cube map
static shadowMap_t			shadowMaps[2][4];										// from 256 to 2048
static GLuint				shadowSamplers[2];										// depth, comparison
static lightShadow_t		lightShadow;

static const char *softShadowVertexShader =
	"attribute vec2 attrTexCoord;\n"
	"attribute vec3 attrTangent;\n"
	"attribute vec3 attrBitangent;\n"
	"attribute vec3 attrNormal;\n"
	"// light origin, view origin, light projection S, T, Q, falloff S, bump S, T, diffuse S, T, specular S, T,\n"
	"// color modulate, color add, position relative to the light in shadow map space X, Y, Z\n"
	"uniform vec4 vertexParms[17];\n"
	"varying vec3 toLight, toView, shadowPosition;\n"
	"varying vec4 texBumpDiffuse;\n"
	"varying vec3 texSpecularFalloff;\n"
	"varying vec3 texProjection;\n"
	"varying vec4 vertexColor;\n"
	"void main() {\n"
	"	gl_Position = ftransform();\n"		// same depth as in the depth pass
	"	vec3 dir = vertexParms[0].xyz - gl_Vertex.xyz;\n"
	"	toLight = vec3( dot( attrTangent, dir ), dot( attrBitangent, dir ), dot( attrNormal, dir ) );\n"
	"	dir = vertexParms[1].xyz - gl_Vertex.xyz;\n"
	"	toView = vec3( dot( attrTangent, dir ), dot( attrBitangent, dir ), dot( attrNormal, dir ) );\n"
	"	vec4 st = vec4( attrTexCoord, 0.0, 1.0 );\n"
	"	texBumpDiffuse = vec4( dot( st, vertexParms[6] ), dot( st, vertexParms[7] ), dot( st, vertexParms[8] ), dot( st, vertexParms[9] ) );\n"
	"	texSpecularFalloff = vec3( dot( st, vertexParms[10] ), dot( st, vertexParms[11] ), dot( gl_Vertex, vertexParms[5] ) );\n"
	"	texProjection = vec3( dot( gl_Vertex, vertexParms[2] ), dot( gl_Vertex, vertexParms[3] ), dot( gl_Vertex, vertexParms[4] ) );\n"
	"	shadowPosition = vec3( dot( gl_Vertex, vertexParms[14] ), dot( gl_Vertex, vertexParms[15] ), dot( gl_Vertex, vertexParms[16] ) );\n"
	"	vertexColor = gl_Color * vertexParms[12] + vertexParms[13];\n"
	"}\n";

// BLOCKER_SAMPLES, FILTER_SAMPLES and CUBE are defined in front of this
static const char *softShadowFragmentShader =
	"uniform sampler2D bumpImage, falloffImage, projectionImage, diffuseImage, specularImage;\n"
	"uniform vec4 fragmentParms[3];\n"	// diffuse color, specular color, x = r_glossLighting, y = scale of the light radius
	"// 0: x, y = depth range, z = bias, w = size of a texel at distance 1\n"
	"// 1: x = light radius, y = largest radius of the filter\n"
	"// 2: xy = scale to the shadow image\n"
	"uniform vec4 shadowParms[3];\n"
	"varying vec3 toLight, toView, shadowPosition;\n"
	"varying vec4 texBumpDiffuse;\n"
	"varying vec3 texSpecularFalloff;\n"
	"varying vec3 texProjection;\n"
	"varying vec4 vertexColor;\n"
	"\n"
	"#ifdef CUBE\n"
	"uniform samplerCube shadowDepthImage;\n"
	"uniform samplerCubeShadow shadowImage;\n"
	"float Distance( vec3 p ) { vec3 a = abs( p ); return max( a.x, max( a.y, a.z ) ); }\n"
	"float Depth( vec3 p ) { return textureLod( shadowDepthImage, p, 0.0 ).x; }\n"
	"float Compare( vec3 p, float depth ) { return texture( shadowImage, vec4( p, depth ) ); }\n"
	"#else\n"
	"uniform sampler2D shadowDepthImage;\n"
	"uniform sampler2DShadow shadowImage;\n"
	"float Distance( vec3 p ) { return p.z; }\n"
	"float Depth( vec3 p ) { return textureLod( shadowDepthImage, p.xy / p.z * shadowParms[2].xy + 0.5, 0.0 ).x; }\n"
	"float Compare( vec3 p, float depth ) { return textureLod( shadowImage, vec3( p.xy / p.z * shadowParms[2].xy + 0.5, depth ), 0.0 ); }\n"
	"#endif\n"
	"\n"
	"float DistanceToDepth( float d ) { return shadowParms[0].x - shadowParms[0].y / d; }\n"
	"float DepthToDistance( float d ) { return shadowParms[0].y / ( shadowParms[0].x - d ); }\n"
	"\n"
	"// distance to compare with the occluder in direction q. Points of the filter behind the surface are moved to\n"
	"// the plane of the surface, or they would be shadowed by it, or lit from below an object that stands on it\n"
	"float ReceiverDistance( vec3 q, vec3 normal, float plane ) {\n"
	"	float d = dot( normal, q );\n"
	"	return Distance( q ) * ( d < plane ? plane / d : 1.0 );\n"
	"}\n"
	"\n"
	"float Shadow() {\n"
	"	vec3 p = shadowPosition;\n"
	"	float dist = Distance( p );\n"
	"	float texel = shadowParms[0].w * dist;\n"
	"	// plane of the triangle, facing the light so the distance is always negative\n"
	"	vec3 normal = normalize( cross( dFdx( p ), dFdy( p ) ) );\n"
	"	float plane = dot( normal, p );\n"
	"	if ( plane > 0.0 ) {\n"
	"		normal = -normal;\n"
	"		plane = -plane;\n"
	"	}\n"
	"	// the depth changes more within a texel if the light comes from a small angle\n"
	"	float slope = clamp( -plane / length( p ), 0.05, 1.0 );\n"
	"	float bias = shadowParms[0].z + min( texel * sqrt( 1.0 - slope * slope ) / slope, 4.0 );\n"
	"	// plane of the filter, at a right angle to the light\n"
	"	vec3 dir = normalize( p );\n"
	"	vec3 s = normalize( abs( dir.z ) < 0.7 ? cross( dir, vec3( 0.0, 0.0, 1.0 ) ) : cross( dir, vec3( 1.0, 0.0, 0.0 ) ) );\n"
	"	vec3 t = cross( dir, s );\n"
	"	// different points for each pixel, spread on a spiral with the golden angle\n"
	"	float angle = 6.2831853 * fract( 52.9829189 * fract( dot( gl_FragCoord.xy, vec2( 0.06711056, 0.00583715 ) ) ) );\n"
	"	vec2 start = vec2( cos( angle ), sin( angle ) );\n"
	"	const mat2 golden = mat2( -0.7373688, 0.6754903, -0.6754903, -0.7373688 );\n"
	"\n"
	"	// average distance of the occluders\n"
	"	float lightRadius = shadowParms[1].x * fragmentParms[2].y;\n"
	"	float radius = max( min( lightRadius, shadowParms[1].y ), 2.0 * texel );\n"
	"	float count = 0.0;\n"
	"	float sum = 0.0;\n"
	"	vec2 v = start;\n"
	"	for ( int i = 0; i < BLOCKER_SAMPLES; i++ ) {\n"
	"		vec2 o = v * ( sqrt( ( float( i ) + 0.5 ) / float( BLOCKER_SAMPLES ) ) * radius );\n"
	"		vec3 q = p + s * o.x + t * o.y;\n"
	"		float d = ReceiverDistance( q, normal, plane );\n"
	"		float occluder = DepthToDistance( Depth( q ) );\n"
	"		if ( occluder < d - bias ) {\n"
	"			count += 1.0;\n"
	"			sum += occluder / d;\n"
	"		}\n"
	"		v = golden * v;\n"
	"	}\n"
	"	if ( count == 0.0 ) {\n"
	"		return 1.0;\n"
	"	}\n"
	"	if ( count > float( BLOCKER_SAMPLES ) - 0.5 ) {\n"
	"		return 0.0;\n"
	"	}\n"
	"	sum /= count;\n"
	"\n"
	"	// never larger than the area that was searched, or the edges of the shadow would be cut off\n"
	"	radius = clamp( lightRadius * ( 1.0 - sum ) / sum, texel, radius );\n"
	"	float light = 0.0;\n"
	"	v = start;\n"
	"	for ( int i = 0; i < FILTER_SAMPLES; i++ ) {\n"
	"		vec2 o = v * ( sqrt( ( float( i ) + 0.5 ) / float( FILTER_SAMPLES ) ) * radius );\n"
	"		vec3 q = p + s * o.x + t * o.y;\n"
	"		light += Compare( q, DistanceToDepth( ReceiverDistance( q, normal, plane ) - bias ) );\n"
	"		v = golden * v;\n"
	"	}\n"
	"	return light / float( FILTER_SAMPLES );\n"
	"}\n"
	"\n"
	"// same as glossInteractionProgram in draw_arb2.cpp\n"
	"void main() {\n"
	"	vec3 light = texture2DProj( projectionImage, texProjection ).xyz * texture2D( falloffImage, vec2( texSpecularFalloff.z, 0.5 ) ).xyz;\n"
	"	vec4 bump = texture2D( bumpImage, texBumpDiffuse.xy );\n"
	"	vec3 diffuse = texture2D( diffuseImage, texBumpDiffuse.zw ).xyz * fragmentParms[0].xyz;\n"
	"	vec3 specular = texture2D( specularImage, texSpecularFalloff.xy ).xyz * 2.0;\n"
	"	vec3 normal = vec3( bump.a, bump.yz ) * 2.0 - 1.0;\n"
	"	normal *= inversesqrt( max( dot( normal, normal ), 0.0001 ) );\n"
	"	vec3 l = normalize( toLight );\n"
	"	vec3 view = normalize( toView );\n"
	"	vec3 h = l + view;\n"
	"	h *= inversesqrt( max( dot( h, h ), 0.0001 ) );\n"
	"	light *= clamp( dot( normal, l ), 0.0, 1.0 );\n"
	"	if ( max( light.x, max( light.y, light.z ) ) < 0.002 ) {\n"
	"		gl_FragColor = vec4( 0.0 );\n"
	"		return;\n"
	"	}\n"
	"	float nh = clamp( dot( normal, h ), 0.0, 1.0 );\n"
	"	const vec3 luminance = vec3( 0.3, 0.59, 0.11 );\n"
	"	if ( fragmentParms[2].x > 0.0 ) {\n"
	"		float power = clamp( dot( specular, luminance ), 0.0, 1.0 ) * 48.0 + 9.0;\n"
	"		float edge = 1.0 - clamp( dot( view, h ), 0.0, 1.0 );\n"
	"		specular *= pow( max( nh, 0.0001 ), power ) * ( power + 1.0 ) * 0.0833333 * ( 1.0 + 3.0 * edge * edge * edge * edge * edge );\n"
	"		specular /= 1.0 + 0.3 * dot( specular, luminance );\n"
	"	} else {\n"
	"		float table = clamp( ( nh - 0.75 ) * 4.0, 0.0, 1.0 );\n"
	"		specular *= table * table;\n"
	"	}\n"
	"	vec3 color = ( diffuse + specular * fragmentParms[1].xyz ) * light * vertexColor.xyz;\n"
	"	gl_FragColor = vec4( color * Shadow(), 0.0 );\n"
	"}\n";

/*
==================
R_CompileSoftShadowProgram
==================
*/
static bool R_CompileSoftShadowProgram( softShadowProgram_t &prog, int quality, bool cube ) {
	static const int blockerSamples[NUM_SOFT_SHADOW_QUALITIES] = { 6, 10, 16 };
	static const int filterSamples[NUM_SOFT_SHADOW_QUALITIES] = { 10, 20, 32 };
	static const char *images[] = { "bumpImage", "falloffImage", "projectionImage", "diffuseImage", "specularImage" };
	const char	*source[3];
	char		log[2048];
	GLint		ok;

	idStr defines = va( "#define BLOCKER_SAMPLES %i\n#define FILTER_SAMPLES %i\n%s", blockerSamples[quality],
						filterSamples[quality], cube ? "#define CUBE\n" : "" );
	source[0] = "#version 130\n";
	source[1] = defines.c_str();

	prog.program = ssCreateProgram();
	for ( int i = 0 ; i < 2 ; i++ ) {
		GLuint shader = ssCreateShader( i ? GL_FRAGMENT_SHADER_ : GL_VERTEX_SHADER_ );
		source[2] = i ? softShadowFragmentShader : softShadowVertexShader;
		ssShaderSource( shader, 3, source, NULL );
		ssCompileShader( shader );
		ssGetShaderiv( shader, GL_COMPILE_STATUS_, &ok );
		if ( !ok ) {
			log[0] = '\0';
			ssGetShaderInfoLog( shader, sizeof( log ), NULL, log );
			common->Printf( "soft shadow shader: %s\n", log );
			return false;
		}
		ssAttachShader( prog.program, shader );
	}

	// same numbers as for the ARB programs
	ssBindAttribLocation( prog.program, 8, "attrTexCoord" );
	ssBindAttribLocation( prog.program, 9, "attrTangent" );
	ssBindAttribLocation( prog.program, 10, "attrBitangent" );
	ssBindAttribLocation( prog.program, 11, "attrNormal" );
	ssLinkProgram( prog.program );
	ssGetProgramiv( prog.program, GL_LINK_STATUS_, &ok );
	if ( !ok ) {
		log[0] = '\0';
		ssGetProgramInfoLog( prog.program, sizeof( log ), NULL, log );
		common->Printf( "soft shadow program: %s\n", log );
		return false;
	}

	prog.vertexParms = ssGetUniformLocation( prog.program, "vertexParms" );
	prog.fragmentParms = ssGetUniformLocation( prog.program, "fragmentParms" );
	prog.shadowParms = ssGetUniformLocation( prog.program, "shadowParms" );

	ssUseProgram( prog.program );
	for ( int i = 0 ; i < 5 ; i++ ) {
		ssUniform1i( ssGetUniformLocation( prog.program, images[i] ), i + 1 );
	}
	ssUniform1i( ssGetUniformLocation( prog.program, "shadowDepthImage" ), SHADOW_MAP_UNIT );
	ssUniform1i( ssGetUniformLocation( prog.program, "shadowImage" ), SHADOW_MAP_UNIT + 1 );
	ssUseProgram( 0 );
	return true;
}

/*
==================
R_InitSoftShadows

Called for each new OpenGL context
==================
*/
void R_InitSoftShadows( void ) {
	GLint	units = 0;

	softShadowsAvailable = false;
	memset( shadowMaps, 0, sizeof( shadowMaps ) );
	memset( softShadowPrograms, 0, sizeof( softShadowPrograms ) );

	if ( !glConfig.allowARB2Path || atof( glConfig.version_string ) < 3.3 ) {
		common->Printf( "soft shadows need OpenGL 3.3\n" );
		return;
	}
	for ( int i = 0 ; i < sizeof( softShadowFunctions ) / sizeof( softShadowFunctions[0] ) ; i++ ) {
		*softShadowFunctions[i].pointer = (void *)GLimp_ExtensionPointer( softShadowFunctions[i].name );
		if ( !*softShadowFunctions[i].pointer ) {
			common->Printf( "soft shadows not available, %s is missing\n", softShadowFunctions[i].name );
			return;
		}
	}
	qglGetIntegerv( GL_MAX_TEXTURE_IMAGE_UNITS_ARB, &units );
	if ( units < SHADOW_MAP_UNIT + 2 ) {
		return;
	}

	ssGenSamplers( 2, shadowSamplers );
	for ( int i = 0 ; i < 2 ; i++ ) {
		ssSamplerParameteri( shadowSamplers[i], GL_TEXTURE_MIN_FILTER, i ? GL_LINEAR : GL_NEAREST );
		ssSamplerParameteri( shadowSamplers[i], GL_TEXTURE_MAG_FILTER, i ? GL_LINEAR : GL_NEAREST );
		ssSamplerParameteri( shadowSamplers[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE_ );
		ssSamplerParameteri( shadowSamplers[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE_ );
		ssSamplerParameteri( shadowSamplers[i], GL_TEXTURE_WRAP_R_, GL_CLAMP_TO_EDGE_ );
	}
	ssSamplerParameteri( shadowSamplers[1], GL_TEXTURE_COMPARE_MODE_, GL_COMPARE_REF_TO_TEXTURE_ );
	ssSamplerParameteri( shadowSamplers[1], GL_TEXTURE_COMPARE_FUNC_, GL_LEQUAL );

	for ( int i = 0 ; i < NUM_SOFT_SHADOW_QUALITIES ; i++ ) {
		if ( !R_CompileSoftShadowProgram( softShadowPrograms[i][0], i, false ) || !R_CompileSoftShadowProgram( softShadowPrograms[i][1], i, true ) ) {
			return;
		}
	}
	softShadowsAvailable = true;
	common->Printf( "soft shadows available\n" );
}

/*
==================
R_UseSoftShadows

If a mod has its own light shader, it is used with the stencil shadows
==================
*/
bool R_UseSoftShadows( void ) {
	return softShadowsAvailable && r_softShadows.GetInteger() > 0 && r_shadows.GetBool()
		&& tr.backEndRenderer == BE_ARB2 && R_UsesOriginalInteraction() && !r_testARBProgram.GetBool();
}

/*
==================
RB_GetShadowMap
==================
*/
static const shadowMap_t *RB_GetShadowMap( bool cube, int size ) {
	int index = 0;
	while ( index < 3 && ( 256 << index ) < size ) {
		index++;
	}
	shadowMap_t &map = shadowMaps[cube][index];
	if ( map.size ) {
		return &map;
	}

	map.size = 256 << index;
	GLenum target = cube ? GL_TEXTURE_CUBE_MAP_ : GL_TEXTURE_2D;
	int sides = cube ? 6 : 1;

	qglActiveTextureARB( GL_TEXTURE0_ARB + SHADOW_MAP_UNIT );
	qglGenTextures( 1, &map.texture );
	qglBindTexture( target, map.texture );
	for ( int i = 0 ; i < sides ; i++ ) {
		qglTexImage2D( cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X_ + i : GL_TEXTURE_2D, 0, GL_DEPTH_COMPONENT24_, map.size, map.size, 0,
						GL_DEPTH_COMPONENT, GL_UNSIGNED_INT, NULL );
	}
	qglTexParameteri( target, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	qglTexParameteri( target, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	qglBindTexture( target, 0 );
	qglActiveTextureARB( GL_TEXTURE0_ARB + backEnd.glState.currenttmu );

	ssGenFramebuffers( sides, map.framebuffers );
	for ( int i = 0 ; i < sides ; i++ ) {
		ssBindFramebuffer( GL_FRAMEBUFFER_, map.framebuffers[i] );
		ssFramebufferTexture2D( GL_FRAMEBUFFER_, GL_DEPTH_ATTACHMENT_, cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X_ + i : GL_TEXTURE_2D, map.texture, 0 );
		qglDrawBuffer( GL_NONE );
		qglReadBuffer( GL_NONE );
		if ( ssCheckFramebufferStatus( GL_FRAMEBUFFER_ ) != GL_FRAMEBUFFER_COMPLETE_ ) {
			common->Warning( "soft shadows not available, shadow map of size %i failed", map.size );
			softShadowsAvailable = false;
			break;
		}
	}
	ssBindFramebuffer( GL_FRAMEBUFFER_, 0 );
	return &map;
}

/*
==================
RB_SetShadowSide

right, up and forward are the axis of the view from the light
==================
*/
static void RB_SetShadowSide( int side, const idVec3 &origin, const idVec3 &right, const idVec3 &up, const idVec3 &forward,
							 float tanRight, float tanUp ) {
	float *m = lightShadow.viewMatrix[side];
	for ( int i = 0 ; i < 3 ; i++ ) {
		m[i*4+0] = right[i];
		m[i*4+1] = up[i];
		m[i*4+2] = -forward[i];
		m[i*4+3] = 0.0f;
	}
	m[12] = -( origin * right );
	m[13] = -( origin * up );
	m[14] = origin * forward;
	m[15] = 1.0f;

	for ( int i = 0 ; i < 4 ; i++ ) {
		idVec3 normal = ( i < 2 ) ? right : up;
		if ( i & 1 ) {
			normal = -normal;
		}
		normal -= forward * ( i < 2 ? tanRight : tanUp );
		normal.Normalize();
		lightShadow.sidePlanes[side][i].SetNormal( normal );
		lightShadow.sidePlanes[side][i].FitThroughPoint( origin );
	}
}

/*
==================
RB_ShadowSideVisible

Conservative test if some of the surfaces that use this part of the shadow map can be in view
==================
*/
static bool RB_ShadowSideVisible( const idVec3 &origin, const idVec3 &right, const idVec3 &up, const idVec3 &forward, float zFar ) {
	idVec3	points[5];

	points[0] = origin;
	for ( int i = 0 ; i < 4 ; i++ ) {
		points[i+1] = origin + zFar * ( forward + right * ( i & 1 ? SHADOW_CUBE_TAN : -SHADOW_CUBE_TAN ) + up * ( i & 2 ? SHADOW_CUBE_TAN : -SHADOW_CUBE_TAN ) );
	}
	for ( int i = 0 ; i < 5 ; i++ ) {
		int j;
		for ( j = 0 ; j < 5 ; j++ ) {
			if ( backEnd.viewDef->frustum[i].Distance( points[j] ) < 0.0f ) {
				break;
			}
		}
		if ( j == 5 ) {
			return false;
		}
	}
	return true;
}

/*
==================
RB_SetupLightShadow

Decides the projection and the size of the shadow map
==================
*/
static void RB_SetupLightShadow( void ) {
	const viewLight_t		*vLight = backEnd.vLight;
	const srfTriangles_t	*tri = vLight->frustumTris;
	const idVec3			&origin = vLight->globalLightOrigin;
	idVec3	right, up, forward;
	float	zNear, zFar, tanRight, tanUp;
	int		size = r_softShadowsMapSize.GetInteger();

	lightShadow.cube = vLight->originInsideLight;

	zNear = SHADOW_NEAR_CLIP;
	zFar = 0.0f;
	tanRight = tanUp = 1.0f;

	if ( !lightShadow.cube ) {
		// fit the projection around the light volume
		forward.Zero();
		for ( int i = 0 ; i < tri->numVerts ; i++ ) {
			forward += tri->verts[i].xyz - origin;
		}
		forward.Normalize();
		forward.NormalVectors( right, up );
		right = forward.Cross( up );

		zNear = idMath::INFINITY;
		tanRight = tanUp = 0.01f;
		for ( int i = 0 ; i < tri->numVerts ; i++ ) {
			idVec3	dir = tri->verts[i].xyz - origin;
			float	z = dir * forward;
			zNear = Min( zNear, z );
			zFar = Max( zFar, z );
			if ( z > SHADOW_NEAR_CLIP ) {
				tanRight = Max( tanRight, idMath::Fabs( dir * right ) / z );
				tanUp = Max( tanUp, idMath::Fabs( dir * up ) / z );
			} else if ( dir.LengthSqr() > Square( 4.0f * SHADOW_NEAR_CLIP ) ) {
				tanRight = tanUp = idMath::INFINITY;
			}
		}
		zNear = Max( zNear, SHADOW_NEAR_CLIP );
		if ( Max( tanRight, tanUp ) > SHADOW_MAX_TAN ) {
			lightShadow.cube = true;
			zNear = SHADOW_NEAR_CLIP;
			tanRight = tanUp = 1.0f;
		} else {
			// space for the filter
			tanRight *= 1.02f;
			tanUp *= 1.02f;
			lightShadow.numSides = 1;
			lightShadow.sideVisible[0] = true;
			RB_SetShadowSide( 0, origin, right, up, forward, tanRight, tanUp );
		}
	}

	if ( lightShadow.cube ) {
		zFar = 0.0f;
		for ( int i = 0 ; i < tri->numVerts ; i++ ) {
			zFar = Max( zFar, ( tri->verts[i].xyz - origin ).LengthFast() );
		}
		if ( zFar < 400.0f ) {
			size >>= 1;
		}
		lightShadow.numSides = 6;
		for ( int i = 0 ; i < 6 ; i++ ) {
			// directions of the cube map sides
			forward.Zero();
			forward[i>>1] = ( i & 1 ) ? -1.0f : 1.0f;
			up.Zero();
			if ( ( i >> 1 ) == 1 ) {
				up[2] = forward[1];
			} else {
				up[1] = -1.0f;
			}
			right = forward.Cross( up );
			RB_SetShadowSide( i, origin, right, up, forward, 1.0f, 1.0f );
			lightShadow.sideVisible[i] = RB_ShadowSideVisible( origin, right, up, forward, zFar );
		}
	}

	// less detail is needed if the light only covers a small part of the screen
	const idScreenRect &rect = vLight->scissorRect;
	if ( ( rect.x2 - rect.x1 ) * ( rect.y2 - rect.y1 ) * 12 < ( backEnd.viewDef->viewport.x2 - backEnd.viewDef->viewport.x1 ) * ( backEnd.viewDef->viewport.y2 - backEnd.viewDef->viewport.y1 ) ) {
		size >>= 1;
	}
	zFar = Max( zFar * 1.01f, zNear + 1.0f );
	lightShadow.map = RB_GetShadowMap( lightShadow.cube, size );

	float *m = lightShadow.projectionMatrix;
	memset( m, 0, sizeof( lightShadow.projectionMatrix ) );
	m[0] = 1.0f / tanRight;
	m[5] = 1.0f / tanUp;
	m[10] = -( zFar + zNear ) / ( zFar - zNear );
	m[11] = -1.0f;
	m[14] = -2.0f * zFar * zNear / ( zFar - zNear );

	// parallel lights are very far away and have the size of a small sun
	float lightSize = r_softShadowsLightSize.GetFloat();
	float maxRadius = lightSize;
	if ( zNear > 20000.0f ) {
		lightSize = zNear * 0.02f;
	} else if ( !lightShadow.cube ) {
		// flashlights and spotlights have small lamps
		lightSize *= 0.4f;
	} else {
		lightSize = Min( lightSize, zFar * 0.04f );
	}
	float *parms = lightShadow.parms[0].ToFloatPtr();
	memset( parms, 0, sizeof( lightShadow.parms ) );
	parms[0] = zFar / ( zFar - zNear );
	parms[1] = zFar * zNear / ( zFar - zNear );
	parms[2] = r_softShadowsBias.GetFloat();
	parms[3] = 2.0f * Max( tanRight, tanUp ) / lightShadow.map->size;
	parms[4] = lightSize;
	parms[5] = maxRadius;
	parms[8] = 0.5f / tanRight;
	parms[9] = 0.5f / tanUp;
}

/*
==================
RB_DrawShadowOccluder
==================
*/
static void RB_DrawShadowOccluder( const drawSurf_t *surf ) {
	const srfTriangles_t	*tri = surf->geo;
	const idMaterial		*shader = surf->material;
	const float				*regs = surf->shaderRegisters;

	idDrawVert *ac = (idDrawVert *)vertexCache.Position( tri->ambientCache );
	qglVertexPointer( 3, GL_FLOAT, sizeof( idDrawVert ), ac->xyz.ToFloatPtr() );

	// only perforated surfaces have a material
	if ( shader ) {
		bool didDraw = false;
		qglEnableClientState( GL_TEXTURE_COORD_ARRAY );
		qglTexCoordPointer( 2, GL_FLOAT, sizeof( idDrawVert ), ac->st.ToFloatPtr() );
		qglEnable( GL_ALPHA_TEST );
		for ( int i = 0 ; i < shader->GetNumStages() ; i++ ) {
			const shaderStage_t *stage = shader->GetStage( i );
			if ( !stage->hasAlphaTest || regs[ stage->conditionRegister ] == 0 || !stage->texture.image ) {
				continue;
			}
			didDraw = true;
			float alpha = regs[ stage->color.registers[3] ];
			if ( alpha <= 0 ) {
				continue;
			}
			qglColor4f( 1.0f, 1.0f, 1.0f, alpha );
			qglAlphaFunc( GL_GREATER, regs[ stage->alphaTestRegister ] );
			stage->texture.image->Bind();
			if ( stage->texture.hasMatrix ) {
				RB_LoadShaderTextureMatrix( regs, &stage->texture );
			}
			RB_DrawElementsWithCounters( tri );
			if ( stage->texture.hasMatrix ) {
				qglMatrixMode( GL_TEXTURE );
				qglLoadIdentity();
				qglMatrixMode( GL_MODELVIEW );
			}
		}
		qglDisable( GL_ALPHA_TEST );
		qglDisableClientState( GL_TEXTURE_COORD_ARRAY );
		if ( didDraw ) {
			return;
		}
	}
	RB_DrawElementsWithCounters( tri );
}

/*
==================
RB_DrawShadowMap

Adds occluders to the shadow map of the current light
==================
*/
static void RB_DrawShadowMap( const drawSurf_t *occluders, bool clear ) {
	const shadowMap_t *map = lightShadow.map;

	if ( !occluders && !clear ) {
		return;
	}

	GL_SelectTexture( 0 );
	globalImages->BindNull();
	GL_State( GLS_COLORMASK | GLS_ALPHAMASK | GLS_DEPTHFUNC_LESS );
	qglDisable( GL_STENCIL_TEST );
	qglDisable( GL_SCISSOR_TEST );
	qglDisable( GL_CULL_FACE );
	qglViewport( 0, 0, map->size, map->size );
	qglMatrixMode( GL_PROJECTION );
	qglLoadMatrixf( lightShadow.projectionMatrix );
	qglMatrixMode( GL_MODELVIEW );

	for ( int side = 0 ; side < lightShadow.numSides ; side++ ) {
		if ( !lightShadow.sideVisible[side] ) {
			continue;
		}
		ssBindFramebuffer( GL_FRAMEBUFFER_, map->framebuffers[side] );
		if ( clear ) {
			qglClear( GL_DEPTH_BUFFER_BIT );
		}
		const viewEntity_t *space = NULL;
		for ( const drawSurf_t *surf = occluders ; surf ; surf = surf->nextOnLight ) {
			if ( R_CullLocalBox( surf->geo->bounds, surf->space->modelMatrix, 4, lightShadow.sidePlanes[side] ) ) {
				continue;
			}
			if ( surf->space != space ) {
				float matrix[16];
				space = surf->space;
				myGlMultMatrix( space->modelMatrix, lightShadow.viewMatrix[side], matrix );
				qglLoadMatrixf( matrix );
			}
			RB_DrawShadowOccluder( surf );
		}
	}

	// back to the view
	ssBindFramebuffer( GL_FRAMEBUFFER_, 0 );
	qglEnable( GL_STENCIL_TEST );
	qglEnable( GL_SCISSOR_TEST );
	qglViewport( tr.viewportOffset[0] + backEnd.viewDef->viewport.x1, tr.viewportOffset[1] + backEnd.viewDef->viewport.y1,
				backEnd.viewDef->viewport.x2 + 1 - backEnd.viewDef->viewport.x1,
				backEnd.viewDef->viewport.y2 + 1 - backEnd.viewDef->viewport.y1 );
	qglMatrixMode( GL_PROJECTION );
	qglLoadMatrixf( backEnd.viewDef->projectionMatrix );
	qglMatrixMode( GL_MODELVIEW );
	backEnd.glState.faceCulling = CT_TWO_SIDED;
	GL_Cull( CT_FRONT_SIDED );
	backEnd.currentSpace = NULL;
}

/*
==================
GL_SelectTextureNoClient
==================
*/
static void GL_SelectTextureNoClient( int unit ) {
	backEnd.glState.currenttmu = unit;
	qglActiveTextureARB( GL_TEXTURE0_ARB + unit );
}

/*
==================
RB_SoftShadow_DrawInteraction
==================
*/
static void RB_SoftShadow_DrawInteraction( const drawInteraction_t *din ) {
	const softShadowProgram_t &prog = softShadowPrograms[r_softShadows.GetInteger() - 1][lightShadow.cube];
	const float *model = din->surf->space->modelMatrix;
	idVec4	parms[17];
	int		i;

	parms[0] = din->localLightOrigin;
	parms[1] = din->localViewOrigin;
	for ( i = 0 ; i < 4 ; i++ ) {
		parms[2+i] = din->lightProjection[i];
	}
	for ( i = 0 ; i < 2 ; i++ ) {
		parms[6+i] = din->bumpMatrix[i];
		parms[8+i] = din->diffuseMatrix[i];
		parms[10+i] = din->specularMatrix[i];
	}
	switch ( din->vertexColor ) {
	case SVC_MODULATE:
		parms[12].Set( 1, 1, 1, 1 );
		parms[13].Set( 0, 0, 0, 0 );
		break;
	case SVC_INVERSE_MODULATE:
		parms[12].Set( -1, -1, -1, -1 );
		parms[13].Set( 1, 1, 1, 1 );
		break;
	default:
		parms[12].Set( 0, 0, 0, 0 );
		parms[13].Set( 1, 1, 1, 1 );
		break;
	}
	// cube maps use world axis, the other shadow maps right, up and forward
	for ( i = 0 ; i < 3 ; i++ ) {
		idVec3	axis;
		if ( lightShadow.cube ) {
			axis.Zero();
			axis[i] = 1.0f;
		} else {
			const float *m = lightShadow.viewMatrix[0];
			axis.Set( m[i], m[4+i], m[8+i] );
			if ( i == 2 ) {
				axis = -axis;
			}
		}
		idVec3 offset( model[12], model[13], model[14] );
		parms[14+i].Set( model[0] * axis[0] + model[1] * axis[1] + model[2] * axis[2],
						model[4] * axis[0] + model[5] * axis[1] + model[6] * axis[2],
						model[8] * axis[0] + model[9] * axis[1] + model[10] * axis[2],
						( offset - backEnd.vLight->globalLightOrigin ) * axis );
	}
	ssUniform4fv( prog.vertexParms, 17, parms[0].ToFloatPtr() );

	parms[0] = din->diffuseColor;
	parms[1] = din->specularColor;
	// the weapon of the player is so close to the view that the pattern of a wide filter would be visible
	parms[2].Set( R_UsesGlossLighting() ? 1.0f : 0.0f, din->surf->space->weaponDepthHack ? 0.2f : 1.0f, 0, 0 );
	ssUniform4fv( prog.fragmentParms, 3, parms[0].ToFloatPtr() );

	GL_SelectTextureNoClient( 1 );
	din->bumpImage->Bind();
	GL_SelectTextureNoClient( 2 );
	din->lightFalloffImage->Bind();
	GL_SelectTextureNoClient( 3 );
	din->lightImage->Bind();
	GL_SelectTextureNoClient( 4 );
	din->diffuseImage->Bind();
	GL_SelectTextureNoClient( 5 );
	din->specularImage->Bind();

	RB_DrawElementsWithCounters( din->surf->geo );
}

/*
==================
RB_SoftShadow_CreateDrawInteractions
==================
*/
static void RB_SoftShadow_CreateDrawInteractions( const drawSurf_t *surf ) {
	if ( !surf ) {
		return;
	}
	const softShadowProgram_t &prog = softShadowPrograms[r_softShadows.GetInteger() - 1][lightShadow.cube];
	GLenum target = lightShadow.cube ? GL_TEXTURE_CUBE_MAP_ : GL_TEXTURE_2D;

	GL_State( GLS_SRCBLEND_ONE | GLS_DSTBLEND_ONE | GLS_DEPTHMASK | backEnd.depthFunc );

	// these units are not used by anything else, so there is no need to tell GL_SelectTexture
	for ( int i = 0 ; i < 2 ; i++ ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + SHADOW_MAP_UNIT + i );
		qglBindTexture( target, lightShadow.map->texture );
		ssBindSampler( SHADOW_MAP_UNIT + i, shadowSamplers[i] );
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB + backEnd.glState.currenttmu );

	ssUseProgram( prog.program );
	ssUniform4fv( prog.shadowParms, 3, lightShadow.parms[0].ToFloatPtr() );

	qglEnableVertexAttribArrayARB( 8 );
	qglEnableVertexAttribArrayARB( 9 );
	qglEnableVertexAttribArrayARB( 10 );
	qglEnableVertexAttribArrayARB( 11 );
	qglEnableClientState( GL_COLOR_ARRAY );

	for ( ; surf ; surf = surf->nextOnLight ) {
		idDrawVert	*ac = (idDrawVert *)vertexCache.Position( surf->geo->ambientCache );
		qglColorPointer( 4, GL_UNSIGNED_BYTE, sizeof( idDrawVert ), ac->color );
		qglVertexAttribPointerARB( 11, 3, GL_FLOAT, false, sizeof( idDrawVert ), ac->normal.ToFloatPtr() );
		qglVertexAttribPointerARB( 10, 3, GL_FLOAT, false, sizeof( idDrawVert ), ac->tangents[1].ToFloatPtr() );
		qglVertexAttribPointerARB( 9, 3, GL_FLOAT, false, sizeof( idDrawVert ), ac->tangents[0].ToFloatPtr() );
		qglVertexAttribPointerARB( 8, 2, GL_FLOAT, false, sizeof( idDrawVert ), ac->st.ToFloatPtr() );
		qglVertexPointer( 3, GL_FLOAT, sizeof( idDrawVert ), ac->xyz.ToFloatPtr() );

		RB_CreateSingleDrawInteractions( surf, RB_SoftShadow_DrawInteraction );
	}

	qglDisableVertexAttribArrayARB( 8 );
	qglDisableVertexAttribArrayARB( 9 );
	qglDisableVertexAttribArrayARB( 10 );
	qglDisableVertexAttribArrayARB( 11 );
	qglDisableClientState( GL_COLOR_ARRAY );
	ssUseProgram( 0 );

	for ( int i = 0 ; i < 2 ; i++ ) {
		qglActiveTextureARB( GL_TEXTURE0_ARB + SHADOW_MAP_UNIT + i );
		qglBindTexture( target, 0 );
		ssBindSampler( SHADOW_MAP_UNIT + i, 0 );
	}
	qglActiveTextureARB( GL_TEXTURE0_ARB + backEnd.glState.currenttmu );
	for ( int i = 5 ; i > 0 ; i-- ) {
		GL_SelectTextureNoClient( i );
		globalImages->BindNull();
	}
	backEnd.glState.currenttmu = -1;
	GL_SelectTexture( 0 );
}

/*
==================
RB_SoftShadow_DrawLight

Draws the shadowed interactions of backEnd.vLight.
Returns false if the light has no shadow maps, and has to be drawn the normal way.
==================
*/
bool RB_SoftShadow_DrawLight( void ) {
	const viewLight_t *vLight = backEnd.vLight;

	if ( ( !vLight->globalOccluders && !vLight->localOccluders ) || !softShadowsAvailable || r_softShadows.GetInteger() < 1
			|| vLight->lightShader->IsAmbientLight() ) {
		return false;
	}
	if ( !vLight->globalInteractions && !vLight->localInteractions ) {
		return true;
	}

	RB_SetupLightShadow();
	if ( !softShadowsAvailable ) {
		return false;
	}

	// surfaces with noselfshadow are not shadowed by each other
	RB_DrawShadowMap( vLight->globalOccluders, true );
	RB_SoftShadow_CreateDrawInteractions( vLight->localInteractions );
	if ( vLight->globalInteractions ) {
		RB_DrawShadowMap( vLight->localOccluders, false );
		RB_SoftShadow_CreateDrawInteractions( vLight->globalInteractions );
	}
	return true;
}
