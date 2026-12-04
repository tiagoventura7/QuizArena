// Minimal offscreen FFGL host used to smoke-test the plugin without Resolume (macOS / Linux).
//
//   test_host <plugin binary> <W> <H> <script>
//
// Script commands (one per line, '#' = comment):
//   set <param index> <float>      text <param index> <utf-8 text...>
//   bpm <bpm> <bar seconds offset>  run <seconds>          shot <out.ppm>
//   params                          (prints every parameter's name, type and display value)
//   sh <shell command>              runs a command (curl against the web server...); fails the test when it fails
//   sleep <seconds>                 real-time pause (the web server keeps running)
//
// The plugin clocks can be sped up with the env var QZ_TIME_SCALE; "run" then takes
// <seconds> of plugin time. Exit code 0 = all frames rendered without GL errors.
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dlfcn.h>
#include <fstream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>


#if defined( __APPLE__ )
#	define GL_SILENCE_DEPRECATION
#	include <OpenGL/OpenGL.h>
#	include <OpenGL/gl3.h>
#else
#	include <EGL/egl.h>
#	include <GL/glew.h>
#endif

union FFMixed
{
	uint32_t UIntValue;
	void* PointerValue;
};
typedef FFMixed ( *PlugMain )( uint32_t, FFMixed, void* );
struct Viewport
{
	GLuint x, y, w, h;
};
struct SetParam
{
	uint32_t index;
	FFMixed value;
};
struct ProcessGL
{
	uint32_t numInputTextures;
	void** inputTextures;
	GLuint hostFBO;
};
struct BeatInfo
{
	float bpm, barPhase;
};

static bool CreateContext()
{
#if defined( __APPLE__ )
	CGLPixelFormatAttribute attrs[] = { kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core,
		                                kCGLPFAAllowOfflineRenderers, kCGLPFAColorSize, (CGLPixelFormatAttribute)24,
		                                (CGLPixelFormatAttribute)0 };
	CGLPixelFormatObj pf = nullptr;
	GLint n              = 0;
	if( CGLChoosePixelFormat( attrs, &pf, &n ) != kCGLNoError || !pf )
		return false;
	CGLContextObj ctx = nullptr;
	if( CGLCreateContext( pf, nullptr, &ctx ) != kCGLNoError )
		return false;
	CGLDestroyPixelFormat( pf );
	return CGLSetCurrentContext( ctx ) == kCGLNoError;
#else
	EGLDisplay d = eglGetDisplay( EGL_DEFAULT_DISPLAY );
	eglInitialize( d, nullptr, nullptr );
	eglBindAPI( EGL_OPENGL_API );
	EGLint ca[] = { EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
	EGLConfig c;
	EGLint n;
	eglChooseConfig( d, ca, &c, 1, &n );
	EGLint pa[]    = { EGL_WIDTH, 16, EGL_HEIGHT, 16, EGL_NONE };
	EGLSurface s   = eglCreatePbufferSurface( d, c, pa );
	EGLint xa[]    = { EGL_CONTEXT_MAJOR_VERSION, 4, EGL_CONTEXT_MINOR_VERSION, 1, EGL_CONTEXT_OPENGL_PROFILE_MASK,
		               EGL_CONTEXT_OPENGL_CORE_PROFILE_BIT, EGL_NONE };
	EGLContext ctx = eglCreateContext( d, c, EGL_NO_CONTEXT, xa );
	if( !ctx )
		return false;
	eglMakeCurrent( d, s, s, ctx );
	glewExperimental = GL_TRUE;
	glewInit();
	glGetError();
	return true;
#endif
}

int main( int argc, char** argv )
{
	if( argc < 5 )
	{
		std::fprintf( stderr, "usage: %s <plugin> <W> <H> <script>\n", argv[ 0 ] );
		return 2;
	}
	const int W = std::atoi( argv[ 2 ] ), H = std::atoi( argv[ 3 ] );
	std::ifstream script( argv[ 4 ] );
	if( !script )
	{
		std::fprintf( stderr, "cannot read script\n" );
		return 2;
	}
	const char* ts     = std::getenv( "QZ_TIME_SCALE" );
	const double scale = ts ? std::max( 0.01, std::atof( ts ) ) : 1.0;

	if( !CreateContext() )
	{
		std::printf( "FAIL: could not create an OpenGL 4.1 core context\n" );
		return 1;
	}
	std::printf( "GL: %s / %s\n", glGetString( GL_VERSION ), glGetString( GL_RENDERER ) );

	void* lib = dlopen( argv[ 1 ], RTLD_NOW | RTLD_LOCAL );
	if( !lib )
	{
		std::printf( "FAIL: dlopen: %s\n", dlerror() );
		return 1;
	}
	PlugMain m = (PlugMain)dlsym( lib, "plugMain" );
	if( !m )
	{
		std::printf( "FAIL: no plugMain\n" );
		return 1;
	}
	FFMixed zero{};
	m( 34 /*FF_INITIALISE_V2*/, zero, nullptr );

	GLuint fbo, tex;
	glGenFramebuffers( 1, &fbo );
	glGenTextures( 1, &tex );
	glBindTexture( GL_TEXTURE_2D, tex );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, W, H, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glBindFramebuffer( GL_FRAMEBUFFER, fbo );
	glFramebufferTexture2D( GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0 );

	Viewport vp{ 0, 0, (GLuint)W, (GLuint)H };
	FFMixed in;
	in.PointerValue = &vp;
	void* inst      = m( 18 /*FF_INSTANTIATE_GL*/, in, nullptr ).PointerValue;
	if( !inst || inst == (void*)(uintptr_t)0xFFFFFFFF )
	{
		std::printf( "FAIL: instantiate\n" );
		return 1;
	}

	std::vector< unsigned char > img( (size_t)W * H * 4 );
	ProcessGL pgl{ 0, nullptr, fbo };
	int errors = 0, frames = 0;
	auto frame = [ & ]() {
		glBindFramebuffer( GL_FRAMEBUFFER, fbo );
		glViewport( 0, 0, W, H );
		glClearColor( 0, 0, 0, 0 );
		glClear( GL_COLOR_BUFFER_BIT );
		FFMixed a;
		a.PointerValue = &pgl;
		m( 17 /*FF_PROCESS_OPENGL*/, a, inst );
		if( GLenum e = glGetError() )
		{
			std::printf( "GL error 0x%x at frame %d\n", e, frames );
			++errors;
		}
		glFinish();
		++frames;
	};

	std::string line;
	BeatInfo beat{ 0, 0 };
	double beatT0 = 0;
	auto t0       = std::chrono::steady_clock::now();
	while( std::getline( script, line ) )
	{
		std::istringstream ss( line );
		std::string cmd;
		ss >> cmd;
		if( cmd.empty() || cmd[ 0 ] == '#' )
			continue;
		if( cmd == "set" )
		{
			unsigned idx;
			float v;
			ss >> idx >> v;
			SetParam p{ idx, {} };
			std::memcpy( &p.value.UIntValue, &v, 4 );
			FFMixed a;
			a.PointerValue = &p;
			m( 8, a, inst );
		}
		else if( cmd == "text" )
		{
			unsigned idx;
			ss >> idx;
			std::string rest;
			std::getline( ss, rest );
			if( !rest.empty() && rest[ 0 ] == ' ' )
				rest.erase( 0, 1 );
			SetParam p{ idx, {} };
			p.value.PointerValue = (void*)rest.c_str();
			FFMixed a;
			a.PointerValue = &p;
			m( 8, a, inst );
		}
		else if( cmd == "bpm" )
		{
			ss >> beat.bpm >> beatT0;
		}
		else if( cmd == "run" )
		{
			double secs;
			ss >> secs;
			int n = std::max( 1, (int)std::lround( secs * 30.0 ) );
			for( int i = 0; i < n; ++i )
			{
				if( beat.bpm > 0 )
				{
					double t     = std::chrono::duration< double >( std::chrono::steady_clock::now() - t0 ).count() * scale + beatT0;
					double bar   = 240.0 / beat.bpm;
					beat.barPhase = (float)std::fmod( t / bar, 1.0 );
					FFMixed a;
					a.PointerValue = &beat;
					m( 38 /*FF_SET_BEATINFO*/, a, inst );
				}
				frame();
				if( !std::getenv( "QZ_FRAME_DT" ) )
					std::this_thread::sleep_for( std::chrono::microseconds( (long long)( 1e6 / 30.0 / scale ) ) );
			}
		}
		else if( cmd == "shot" )
		{
			std::string out;
			ss >> out;
			frame();
			glBindFramebuffer( GL_FRAMEBUFFER, fbo );
			glReadPixels( 0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, img.data() );
			FILE* f = std::fopen( out.c_str(), "wb" );
			if( f && ( std::getenv( "QZ_SHOT_RGBA" ) || ( out.size() > 5 && out.substr( out.size() - 5 ) == ".rgba" ) ) )
			{
				// raw premultiplied RGBA, top row first (for composing documentation images)
				for( int y = H - 1; y >= 0; --y )
					std::fwrite( &img[ (size_t)y * W * 4 ], 1, (size_t)W * 4, f );
				std::fclose( f );
			}
			else if( f )
			{
				std::fprintf( f, "P6 %d %d 255\n", W, H );
				for( int y = H - 1; y >= 0; --y )
					for( int x = 0; x < W; ++x )
					{
						const unsigned char* px = &img[ ( (size_t)y * W + x ) * 4 ];
						int bg                  = ( ( x / 16 + y / 16 ) % 2 ) ? 90 : 60;// checkerboard = transparent
						for( int k = 0; k < 3; ++k )
							std::fputc( std::min( 255, px[ k ] + ( 255 - px[ 3 ] ) * bg / 255 ), f );
					}
				std::fclose( f );
			}
			std::printf( "shot %s\n", out.c_str() );
		}
		else if( cmd == "sh" )
		{
			// runs a shell command (e.g. curl against the plugin's web server); fails the test when it fails
			std::string rest;
			std::getline( ss, rest );
			int rc = std::system( rest.c_str() );
			if( rc != 0 )
			{
				std::printf( "sh FAILED (%d): %s\n", rc, rest.c_str() );
				++errors;
			}
		}
		else if( cmd == "sleep" )
		{
			double secs;
			ss >> secs;
			std::this_thread::sleep_for( std::chrono::milliseconds( (long long)( secs * 1000 ) ) );
		}
		else if( cmd == "params" )
		{
			FFMixed a{};
			uint32_t n = m( 4, a, nullptr ).UIntValue;
			for( uint32_t i = 0; i < n; ++i )
			{
				a.UIntValue = i;
				const char* name = (const char*)m( 5, a, inst ).PointerValue;
				uint32_t type    = m( 15, a, inst ).UIntValue;
				const char* disp = (const char*)m( 7, a, inst ).PointerValue;
				std::printf( "%2u %-18s type=%3u  %s\n", i, name ? name : "?", type, disp ? disp : "" );
			}
		}
	}

	in.PointerValue = nullptr;
	m( 19 /*FF_DEINSTANTIATE_GL*/, in, inst );
	m( 2 /*FF_DEINITIALISE*/, zero, nullptr );
	std::printf( "%d frames, %d GL errors\n", frames, errors );
	return errors ? 1 : 0;
}
