#pragma once
// GLSL 4.10 core (macOS 10.15+, Windows).
namespace qz
{
// Text / textured quads: position in target pixels (xy), uv (zw), colour (rgba).
static const char* kQuadVS = R"(#version 410 core
layout( location = 0 ) in vec4 aPosUV;
layout( location = 1 ) in vec4 aColor;
uniform vec2 uTarget;
out vec2 vUV;
out vec4 vColor;
void main()
{
	vUV         = aPosUV.zw;
	vColor      = aColor;
	gl_Position = vec4( aPosUV.xy / uTarget * 2.0 - 1.0, 0.0, 1.0 );
}
)";

// SDF text, colour per vertex (premultiplied in the shader)
static const char* kTextFS = R"(#version 410 core
uniform sampler2D uAtlas;
in vec2 vUV;
in vec4 vColor;
out vec4 fragColor;
void main()
{
	float d = texture( uAtlas, vUV ).r;
	float w = max( fwidth( d ) * 0.75, 1e-4 );
	float a = smoothstep( 0.5 - w, 0.5 + w, d ) * vColor.a;
	fragColor = vec4( vColor.rgb * a, a );
}
)";

// QR modules: texture r = 1 for dark modules
static const char* kQrFS = R"(#version 410 core
uniform sampler2D uTex;
in vec2 vUV;
in vec4 vColor;
out vec4 fragColor;
void main()
{
	float m = texture( uTex, vUV ).r * vColor.a;
	fragColor = vec4( vColor.rgb * m, m );
}
)";

// Rounded rectangles (and soft shadows): pos, local offset from the centre, colour, (half w, half h, radius, softness)
static const char* kRectVS = R"(#version 410 core
layout( location = 0 ) in vec4 aPosLocal;
layout( location = 1 ) in vec4 aColor;
layout( location = 2 ) in vec4 aRect;
uniform vec2 uTarget;
out vec2 vLocal;
out vec4 vColor;
out vec4 vRect;
void main()
{
	vLocal      = aPosLocal.zw;
	vColor      = aColor;
	vRect       = aRect;
	gl_Position = vec4( aPosLocal.xy / uTarget * 2.0 - 1.0, 0.0, 1.0 );
}
)";

static const char* kRectFS = R"(#version 410 core
in vec2 vLocal;
in vec4 vColor;
in vec4 vRect;
out vec4 fragColor;
float sdBox( vec2 p, vec2 b, float r )
{
	vec2 q = abs( p ) - b + r;
	return length( max( q, 0.0 ) ) + min( max( q.x, q.y ), 0.0 ) - r;
}
void main()
{
	float d = sdBox( vLocal, vRect.xy, vRect.z );
	float s = max( vRect.w, 0.7 );
	float a = ( 1.0 - smoothstep( -s, s, d ) ) * vColor.a;
	fragColor = vec4( vColor.rgb * a, a );
}
)";

// Pictures with rounded corners: pos+local, uv, colour (alpha = opacity), (half w, half h, radius, -)
static const char* kImageVS = R"(#version 410 core
layout( location = 0 ) in vec4 aPosLocal;
layout( location = 1 ) in vec4 aUV;
layout( location = 2 ) in vec4 aColor;
layout( location = 3 ) in vec4 aRect;
uniform vec2 uTarget;
out vec2 vLocal;
out vec2 vUV;
out vec4 vColor;
out vec4 vRect;
void main()
{
	vLocal      = aPosLocal.zw;
	vUV         = aUV.xy;
	vColor      = aColor;
	vRect       = aRect;
	gl_Position = vec4( aPosLocal.xy / uTarget * 2.0 - 1.0, 0.0, 1.0 );
}
)";

static const char* kImageFS = R"(#version 410 core
uniform sampler2D uTex;
in vec2 vLocal;
in vec2 vUV;
in vec4 vColor;
in vec4 vRect;
out vec4 fragColor;
void main()
{
	vec2 q  = abs( vLocal ) - vRect.xy + vRect.z;
	float d = length( max( q, 0.0 ) ) + min( max( q.x, q.y ), 0.0 ) - vRect.z;
	float m = 1.0 - smoothstep( -0.7, 0.7, d );
	vec4 c  = texture( uTex, vUV );
	float a = c.a * vColor.a * m;
	fragColor = vec4( c.rgb * a, a );
}
)";

static const char* kFullscreenVS = R"(#version 410 core
out vec2 vUV;
void main()
{
	vec2 p      = vec2( ( gl_VertexID << 1 ) & 2, gl_VertexID & 2 );
	vUV         = p;
	gl_Position = vec4( p * 2.0 - 1.0, 0.0, 1.0 );
}
)";

// Background: diagonal gradient with slowly drifting colour light
static const char* kBgFS = R"(#version 410 core
in vec2 vUV;
uniform vec2 uRes;
uniform float uTime;
uniform float uAnim;
uniform float uAlpha;
uniform vec3 uC0;
uniform vec3 uC1;
uniform vec3 uAccent;
uniform vec3 uGlow2;
out vec4 fragColor;
float blob( vec2 p, vec2 c, float r )
{
	vec2 d = p - c;
	return exp( -dot( d, d ) / ( r * r ) );
}
void main()
{
	float asp = uRes.x / max( uRes.y, 1.0 );
	vec2 p    = vec2( vUV.x * asp, vUV.y );
	float t   = uTime * 0.15 * uAnim;
	vec3 col  = mix( uC1, uC0, clamp( vUV.y * 0.85 + ( 1.0 - vUV.x ) * 0.25, 0.0, 1.0 ) );
	col += uAccent * 0.32 * blob( p, vec2( asp * ( 0.18 + 0.08 * sin( t * 1.3 ) ), 0.85 + 0.08 * cos( t ) ), 0.55 );
	col += uGlow2 * 0.20 * blob( p, vec2( asp * ( 0.85 + 0.07 * cos( t * 0.9 ) ), 0.15 + 0.1 * sin( t * 1.1 ) ), 0.6 );
	col += uAccent * 0.10 * blob( p, vec2( asp * ( 0.55 + 0.2 * sin( t * 0.6 ) ), 0.45 + 0.15 * cos( t * 0.7 ) ), 0.45 );
	// gentle vignette
	vec2 v = vUV - 0.5;
	col *= 1.0 - 0.25 * dot( v, v );
	// dither against banding on LED walls
	float n = fract( sin( dot( gl_FragCoord.xy, vec2( 12.9898, 78.233 ) ) ) * 43758.5453 ) / 255.0;
	fragColor = vec4( ( col + n ) * uAlpha, uAlpha );
}
)";

}// namespace qz
