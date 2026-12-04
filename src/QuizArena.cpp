#include "QuizArena.h"
#include "GLUtil.h"
#include "Platform.h"
#include "Shaders.h"
#include <stb_image.h>
#include <thread>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

using namespace qz;

#ifdef QZ_LANG_PT
#	define TR( en, pt ) pt
#	define QZ_ID "QZAP"
#	define QZ_NAME "Quiz Arena PT"
#else
#	define TR( en, pt ) en
#	define QZ_ID "QZAE"
#	define QZ_NAME "Quiz Arena"
#endif

static CFFGLPluginInfo PluginInfo( PluginFactory< QuizArena >, QZ_ID, QZ_NAME, 2, 1, 1, 1, FF_SOURCE,
                                   TR( "Live audience quiz: players answer A/B/C on their phones via QR code",
                                       "Quiz ao vivo: o publico responde A/B/C no telemovel via codigo QR" ),
                                   "Quiz Arena by Tiago Ventura" );

static const int kFloats     = 8; // x y u v r g b a
static const int kRectFloats = 12;// x y lx ly r g b a hw hh rad soft
static const int kImgFloats  = 16;// x y lx ly u v - - r g b a hw hh rad -

enum LiveMode
{
	LIVE_ALWAYS,
	LIVE_CLOSED,
	LIVE_REVEAL,
	LIVE_NEVER
};
enum Numbers
{
	NUM_PERCENT,
	NUM_VOTES,
	NUM_BOTH,
	NUM_NONE
};
enum ThemeId
{
	TH_DARK,
	TH_LIGHT,
	TH_TRANSPARENT,
	TH_COUNT
};

static const RGBA kOptColor[ 3 ] = { { 0.31f, 0.49f, 1.0f, 1 }, { 1.0f, 0.62f, 0.11f, 1 }, { 0.91f, 0.26f, 0.58f, 1 } };
static const RGBA kGreen         = { 0.13f, 0.77f, 0.37f, 1 };
static const char* kLetters[ 3 ] = { "A", "B", "C" };

static float Clamp01( float x )
{
	return x < 0 ? 0 : x > 1 ? 1 : x;
}
static float EaseOut( float t )
{
	t = Clamp01( t );
	return 1 - ( 1 - t ) * ( 1 - t ) * ( 1 - t );
}
static RGBA WithA( RGBA c, float a )
{
	c.a *= a;
	return c;
}
static RGBA Mix( RGBA a, RGBA b, float t )
{
	return { a.r + ( b.r - a.r ) * t, a.g + ( b.g - a.g ) * t, a.b + ( b.b - a.b ) * t, a.a + ( b.a - a.a ) * t };
}
static RGBA Hsv( float h, float s, float v )
{
	h       = h - std::floor( h );
	float r = Clamp01( std::fabs( h * 6.0f - 3.0f ) - 1.0f );
	float g = Clamp01( 2.0f - std::fabs( h * 6.0f - 2.0f ) );
	float b = Clamp01( 2.0f - std::fabs( h * 6.0f - 4.0f ) );
	return { v * ( 1.0f + s * ( r - 1.0f ) ), v * ( 1.0f + s * ( g - 1.0f ) ), v * ( 1.0f + s * ( b - 1.0f ) ), 1 };
}
static std::string Fmt( const char* f, int a, int b = 0 )
{
	char buf[ 128 ];
	std::snprintf( buf, sizeof( buf ), f, a, b );
	return buf;
}

// ---------------------------------------------------------------------------

QuizArena::QuizArena()
{
	SetMinInputs( 0 );
	SetMaxInputs( 0 );

	auto evt = [ & ]( Param p, const char* name, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_EVENT, false );
		SetParamGroup( p, group );
	};
	auto boolean = [ & ]( Param p, const char* name, bool def, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_BOOLEAN, def );
		SetParamGroup( p, group );
		values[ p ] = def ? 1.0f : 0.0f;
	};
	auto range = [ & ]( Param p, const char* name, float def, float lo, float hi, const char* group, bool integer = false ) {
		SetParamInfo( p, name, integer ? FF_TYPE_INTEGER : FF_TYPE_STANDARD, def );
		SetParamRange( p, lo, hi );
		SetParamGroup( p, group );
		values[ p ] = def;
	};
	auto text = [ & ]( Param p, const char* name, const char* def, const char* group ) {
		SetParamInfo( p, name, FF_TYPE_TEXT, def );
		SetParamGroup( p, group );
		texts[ p ] = def;
	};
	auto option = [ & ]( Param p, const char* name, const std::vector< const char* >& items, int def, const char* group ) {
		SetOptionParamInfo( p, name, (unsigned int)items.size(), (float)def );
		for( size_t i = 0; i < items.size(); ++i )
			SetParamElementInfo( p, (unsigned int)i, items[ i ], (float)i );
		SetParamGroup( p, group );
		values[ p ] = (float)def;
	};
	const char* gCtl  = TR( "Control", "Controlo" );
	const char* gDisp = TR( "Display", "Ecra" );
	const char* gLook = TR( "Look", "Estilo" );
	const char* gSrv  = TR( "Server", "Servidor" );

	evt( P_ADVANCE, TR( "Advance", "Avancar" ), gCtl );
	evt( P_BACK, TR( "Back", "Voltar" ), gCtl );
	evt( P_NEXT, TR( "Next Question", "Pergunta seguinte" ), gCtl );
	evt( P_PREV, TR( "Previous Question", "Pergunta anterior" ), gCtl );
	evt( P_REVEAL, TR( "Reveal Answer", "Revelar resposta" ), gCtl );
	evt( P_VOTING, TR( "Open/Close Voting", "Abrir/fechar votacao" ), gCtl );
	evt( P_LOBBY, TR( "Show Lobby (QR)", "Mostrar entrada (QR)" ), gCtl );
	evt( P_LEADERBOARD, TR( "Show Leaderboard", "Mostrar classificacao" ), gCtl );
	evt( P_HIDE, TR( "Hide Quiz", "Esconder quiz" ), gCtl );
	evt( P_OPEN_PANEL, TR( "Open Control Panel", "Abrir painel" ), gCtl );

	option( P_LIVE_RESULTS, TR( "Show Votes", "Mostrar votos" ),
	        { TR( "Live", "Em direto" ), TR( "After voting closes", "Ao fechar votacao" ), TR( "On reveal", "Ao revelar" ),
	          TR( "Never", "Nunca" ) },
	        LIVE_CLOSED, gDisp );
	option( P_NUMBERS, TR( "Numbers", "Numeros" ),
	        { TR( "Percent", "Percentagem" ), TR( "Votes", "Votos" ), TR( "Both", "Ambos" ), TR( "None", "Nenhum" ) }, NUM_PERCENT, gDisp );
	boolean( P_QR_CORNER, TR( "QR On Questions", "QR nas perguntas" ), true, gDisp );
	range( P_TOP_N, TR( "Leaderboard Size", "Tamanho classificacao" ), 10, 3, 16, gDisp, true );
	range( P_TEXT_SIZE, TR( "Text Size", "Tamanho texto" ), 1.0f, 0.6f, 1.4f, gDisp );
	boolean( P_HINTS, TR( "Operator Hints", "Dicas para o operador" ), true, gDisp );

	option( P_THEME, TR( "Theme", "Tema" ), { TR( "Dark", "Escuro" ), TR( "Light", "Claro" ), TR( "Transparent", "Transparente" ) },
	        TH_DARK, gLook );
	SetParamInfo( P_ACCENT, TR( "Accent Color", "Cor de destaque" ), FF_TYPE_HUE, 0.72f );
	SetParamInfo( P_ACCENT_SAT, TR( "Saturation", "Saturacao" ), FF_TYPE_SATURATION, 0.58f );
	SetParamInfo( P_ACCENT_BRI, TR( "Brightness", "Brilho" ), FF_TYPE_BRIGHTNESS, 1.0f );
	for( unsigned i = P_ACCENT; i <= P_ACCENT_BRI; ++i )
		SetParamGroup( i, gLook );
	values[ P_ACCENT ] = 0.72f, values[ P_ACCENT_SAT ] = 0.58f, values[ P_ACCENT_BRI ] = 1.0f;
	range( P_BG_ANIM, TR( "Background Motion", "Movimento do fundo" ), 1.0f, 0.0f, 3.0f, gLook );
	text( P_FONT, TR( "Font", "Fonte" ), "", gLook );

	text( P_PORT, TR( "Web Port", "Porta web" ), "8090", gSrv );
	text( P_PIN, TR( "Panel PIN", "PIN do painel" ), "", gSrv );
	text( P_PUBLIC_URL, TR( "Join URL (optional)", "Endereco publico (opcional)" ), "", gSrv );

	ServiceConfig cfg;
#ifdef QZ_LANG_PT
	cfg.portuguese = true;
#endif
	ServiceAcquire( cfg );
	Log( "Quiz Arena %s (%s) instance created", QZ_VERSION, QZ_NAME );
}

QuizArena::~QuizArena()
{
	ServiceRelease();
}

// ---------------------------------------------------------------------------
// Parameters
// ---------------------------------------------------------------------------

FFResult QuizArena::SetFloatParameter( unsigned int index, float value )
{
	if( index >= P_COUNT )
		return FF_FAIL;
	float old       = values[ index ];
	values[ index ] = value;
	if( !( value > 0.5f && old <= 0.5f ) )
		return FF_SUCCESS;
	QuizState& Q = Quiz();
	switch( index )
	{
		case P_ADVANCE: Q.Advance(); break;
		case P_BACK: Q.Back(); break;
		case P_NEXT: Q.NextQuestion(); break;
		case P_PREV: Q.PrevQuestion(); break;
		case P_REVEAL: Q.Reveal(); break;
		case P_VOTING: Q.ToggleVoting(); break;
		case P_LOBBY: Q.SetScreen( SCR_LOBBY ); break;
		case P_LEADERBOARD: Q.SetScreen( SCR_LEADERBOARD ); break;
		case P_HIDE: Q.SetScreen( SCR_HIDDEN ); break;
		case P_OPEN_PANEL:
		{
			PushConfig();
			int port = pushed.port;
			OpenUrl( "http://127.0.0.1" + ( port == 80 ? std::string() : ":" + std::to_string( port ) ) + "/admin" );
			break;
		}
		default: break;
	}
	return FF_SUCCESS;
}

float QuizArena::GetFloatParameter( unsigned int index )
{
	return index < P_COUNT ? values[ index ] : 0.0f;
}

FFResult QuizArena::SetTextParameter( unsigned int index, const char* value )
{
	if( index >= P_COUNT )
		return FF_FAIL;
	std::lock_guard< std::mutex > lock( paramMutex );
	texts[ index ] = value ? value : "";
	return FF_SUCCESS;
}

char* QuizArena::GetTextParameter( unsigned int index )
{
	if( index >= P_COUNT )
		return nullptr;
	std::lock_guard< std::mutex > lock( paramMutex );
	displayBuf = texts[ index ];
	return const_cast< char* >( displayBuf.c_str() );
}

char* QuizArena::GetParameterDisplay( unsigned int index )
{
	if( index < P_COUNT && GetParamType( index ) == FF_TYPE_TEXT )
		return GetTextParameter( index );
	return CFFGLPlugin::GetParameterDisplay( index );
}

std::string QuizArena::Str( unsigned int i ) const
{
	std::lock_guard< std::mutex > lock( paramMutex );
	return texts[ i ];
}

int QuizArena::Opt( unsigned int i ) const
{
	return (int)std::lround( values[ i ] );
}

void QuizArena::PushConfig()
{
	ServiceConfig c;
	std::string ps = Str( P_PORT );
	int port       = std::atoi( ps.c_str() );
	c.port         = port >= 1 && port <= 65535 ? port : 8090;
	c.pin          = Str( P_PIN );
	c.publicUrl    = Str( P_PUBLIC_URL );
	while( !c.publicUrl.empty() && c.publicUrl.back() == ' ' )
		c.publicUrl.pop_back();
	if( !c.publicUrl.empty() && c.publicUrl.find( "://" ) == std::string::npos )
		c.publicUrl = "http://" + c.publicUrl;
#ifdef QZ_LANG_PT
	c.portuguese = true;
#endif
	if( pushedOnce && c.port == pushed.port && c.pin == pushed.pin && c.publicUrl == pushed.publicUrl )
		return;
	pushed     = c;
	pushedOnce = true;
	ServiceConfigure( c );
}

// ---------------------------------------------------------------------------
// GL setup
// ---------------------------------------------------------------------------

FFResult QuizArena::InitGL( const FFGLViewportStruct* vp )
{
	progText = BuildProgram( "text", kQuadVS, kTextFS );
	progQr   = BuildProgram( "qr", kQuadVS, kQrFS );
	progRect = BuildProgram( "rect", kRectVS, kRectFS );
	progBg   = BuildProgram( "bg", kFullscreenVS, kBgFS );
	progImage = BuildProgram( "image", kImageVS, kImageFS );
	if( !progText || !progQr || !progRect || !progBg || !progImage )
	{
		DeInitGL();
		return FF_FAIL;
	}
	glGenVertexArrays( 1, &vao );
	glGenBuffers( 1, &vbo );
	glBindVertexArray( vao );
	glBindBuffer( GL_ARRAY_BUFFER, vbo );
	glEnableVertexAttribArray( 0 );
	glVertexAttribPointer( 0, 4, GL_FLOAT, GL_FALSE, kFloats * sizeof( float ), (void*)0 );
	glEnableVertexAttribArray( 1 );
	glVertexAttribPointer( 1, 4, GL_FLOAT, GL_FALSE, kFloats * sizeof( float ), (void*)( 4 * sizeof( float ) ) );

	glGenVertexArrays( 1, &rectVao );
	glGenBuffers( 1, &rectVbo );
	glBindVertexArray( rectVao );
	glBindBuffer( GL_ARRAY_BUFFER, rectVbo );
	for( int i = 0; i < 3; ++i )
	{
		glEnableVertexAttribArray( i );
		glVertexAttribPointer( i, 4, GL_FLOAT, GL_FALSE, kRectFloats * sizeof( float ), (void*)( 4 * i * sizeof( float ) ) );
	}
	glGenVertexArrays( 1, &imgVao );
	glGenBuffers( 1, &imgVbo );
	glBindVertexArray( imgVao );
	glBindBuffer( GL_ARRAY_BUFFER, imgVbo );
	for( int i = 0; i < 4; ++i )
	{
		glEnableVertexAttribArray( i );
		glVertexAttribPointer( i, 4, GL_FLOAT, GL_FALSE, kImgFloats * sizeof( float ), (void*)( 4 * i * sizeof( float ) ) );
	}
	glBindVertexArray( 0 );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	glGenVertexArrays( 1, &emptyVao );
	qrDirty = true;
	return CFFGLPlugin::InitGL( vp );
}

FFResult QuizArena::DeInitGL()
{
	for( GLuint* p : { &progText, &progQr, &progRect, &progBg, &progImage } )
	{
		if( *p )
			glDeleteProgram( *p );
		*p = 0;
	}
	for( GLuint* b : { &vbo, &rectVbo, &imgVbo } )
		if( *b )
			glDeleteBuffers( 1, b ), *b = 0;
	for( auto& kv : pictures )
		if( kv.second.pic.tex )
			glDeleteTextures( 1, &kv.second.pic.tex );
	pictures.clear();
	for( GLuint* a : { &vao, &rectVao, &emptyVao, &imgVao } )
		if( *a )
			glDeleteVertexArrays( 1, a ), *a = 0;
	if( qrTex )
		glDeleteTextures( 1, &qrTex );
	qrTex = 0;
	fontBold.ReleaseGL();
	fontReg.ReleaseGL();
	return FF_SUCCESS;
}

void QuizArena::UpdateFonts()
{
	std::string custom = Str( P_FONT );
	if( custom == fontKey )
		return;
	fontKey = custom;
	std::vector< std::string > bold = { "Segoe UI Bold",       "Helvetica Neue Bold", "Arial Bold", "Inter Bold",
		                                "Inter Display Bold", "DejaVu Sans Bold" };
	std::vector< std::string > reg  = { "Segoe UI Semibold", "Segoe UI", "Helvetica Neue Medium", "Helvetica Neue", "Arial",
		                                "Inter Medium",      "Inter",    "DejaVu Sans" };
	if( !custom.empty() )
	{
		bold.insert( bold.begin(), custom );
		reg.insert( reg.begin(), custom );
	}
	Log( "fonts: %s / %s", fontBold.Load( bold ).c_str(), fontReg.Load( reg ).c_str() );
}

void QuizArena::UpdateQr( const std::string& url )
{
	if( url == qrUrl && !qrDirty )
		return;
	qrUrl   = url;
	qrDirty = false;
	qr      = url.empty() ? QrMatrix() : EncodeQr( url, 2 /*M*/, 0, 1 );
	if( !qr.ok )
		return;
	if( !qrTex )
		glGenTextures( 1, &qrTex );
	std::vector< unsigned char > px( (size_t)qr.size * qr.size );
	for( int y = 0; y < qr.size; ++y )
		for( int x = 0; x < qr.size; ++x )
			px[ (size_t)y * qr.size + x ] = qr.At( x, y ) ? 255 : 0;
	glBindTexture( GL_TEXTURE_2D, qrTex );
	glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
	glTexImage2D( GL_TEXTURE_2D, 0, GL_R8, qr.size, qr.size, 0, GL_RED, GL_UNSIGNED_BYTE, px.data() );
	glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
	glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
	glBindTexture( GL_TEXTURE_2D, 0 );
}

QuizArena::Theme QuizArena::MakeTheme() const
{
	Theme t;
	switch( std::clamp( Opt( P_THEME ), 0, TH_COUNT - 1 ) )
	{
		case TH_LIGHT:
			t.light      = true;
			t.text       = { 0.11f, 0.09f, 0.22f, 1 };
			t.dim        = { 0.36f, 0.34f, 0.5f, 1 };
			t.card       = { 1, 1, 1, 0.92f };
			t.cardStrong = { 1, 1, 1, 1 };
			t.shadow     = { 0.2f, 0.15f, 0.45f, 0.16f };
			t.bg0        = { 0.95f, 0.94f, 0.99f, 1 };
			t.bg1        = { 0.86f, 0.85f, 0.96f, 1 };
			break;
		case TH_TRANSPARENT:
			t.background = false;
			t.text       = { 1, 1, 1, 1 };
			t.dim        = { 0.8f, 0.78f, 0.92f, 1 };
			t.card       = { 0.07f, 0.06f, 0.16f, 0.82f };
			t.cardStrong = { 0.07f, 0.06f, 0.16f, 0.92f };
			t.shadow     = { 0, 0, 0, 0.35f };
			break;
		default:
			t.text       = { 0.96f, 0.95f, 1, 1 };
			t.dim        = { 0.66f, 0.64f, 0.8f, 1 };
			t.card       = { 1, 1, 1, 0.075f };
			t.cardStrong = { 1, 1, 1, 0.12f };
			t.shadow     = { 0, 0, 0, 0.25f };
			t.bg0        = { 0.11f, 0.085f, 0.26f, 1 };
			t.bg1        = { 0.035f, 0.03f, 0.09f, 1 };
			break;
	}
	return t;
}

// ---------------------------------------------------------------------------
// Drawing primitives (virtual canvas coordinates)
// ---------------------------------------------------------------------------

void QuizArena::Rect( float x, float y, float w, float h, float r, RGBA c, float soft )
{
	if( c.a <= 0.001f || w <= 0 || h <= 0 )
		return;
	const float hw = w * 0.5f * sc, hh = h * 0.5f * sc;
	const float rad = std::min( { r * sc, hw, hh } );
	const float s   = std::max( 0.7f, soft * sc );
	const float cx = X( x + w * 0.5f ), cy = Y( y + h * 0.5f );
	const float ex = hw + s + 1, ey = hh + s + 1;
	const float pts[ 6 ][ 2 ] = { { -ex, -ey }, { ex, -ey }, { ex, ey }, { -ex, -ey }, { ex, ey }, { -ex, ey } };
	for( auto& p : pts )
	{
		float v[ kRectFloats ] = { cx + p[ 0 ], cy + p[ 1 ], p[ 0 ], p[ 1 ], c.r, c.g, c.b, c.a, hw, hh, rad, s };
		rects.insert( rects.end(), v, v + kRectFloats );
	}
}

void QuizArena::Shadow( float x, float y, float w, float h, float r, float blur, float alpha )
{
	Rect( x, y + blur * 0.35f, w, h, r + blur * 0.5f, { 0, 0, 0, alpha }, blur );
}

static void Quad( std::vector< float >& v, float x0, float y0, float x1, float y1, float u0, float v0, float u1, float v1, RGBA c )
{
	const float q[ 6 ][ 4 ] = { { x0, y0, u0, v0 }, { x1, y0, u1, v0 }, { x1, y1, u1, v1 },
		                        { x0, y0, u0, v0 }, { x1, y1, u1, v1 }, { x0, y1, u0, v1 } };
	for( auto& p : q )
	{
		float e[ kFloats ] = { p[ 0 ], p[ 1 ], p[ 2 ], p[ 3 ], c.r, c.g, c.b, c.a };
		v.insert( v.end(), e, e + kFloats );
	}
}

float QuizArena::Measure( Font f, const std::string& s )
{
	FontAtlas& fa = f == F_BOLD ? fontBold : fontReg;
	auto cps      = DecodeUtf8( s );
	float w       = 0;
	for( size_t i = 0; i < cps.size(); ++i )
	{
		w += fa.Get( cps[ i ] ).advance;
		if( i + 1 < cps.size() )
			w += fa.Kern( cps[ i ], cps[ i + 1 ] );
	}
	return w;
}

// draws one line; base = baseline y (virtual), em = font size (virtual px); returns the drawn width
float QuizArena::Text( Font f, const std::string& s, float x, float base, float em, float align, RGBA c, float maxW )
{
	if( s.empty() || c.a <= 0.001f )
		return 0;
	FontAtlas& fa = f == F_BOLD ? fontBold : fontReg;
	float w       = Measure( f, s );
	if( maxW > 0 && w * em > maxW && w > 0 )
		em = maxW / w;
	std::vector< float >& out = f == F_BOLD ? textB : textR;
	auto cps                  = DecodeUtf8( s );
	float pen                 = x - w * em * align;
	for( size_t i = 0; i < cps.size(); ++i )
	{
		const Glyph& g = fa.Get( cps[ i ] );
		if( !g.empty )
			Quad( out, X( pen + g.pl * em ), Y( base - g.pb * em ), X( pen + g.pr * em ), Y( base - g.pt * em ), g.u0, g.v0, g.u1, g.v1,
			      c );
		pen += g.advance * em;
		if( i + 1 < cps.size() )
			pen += fa.Kern( cps[ i ], cps[ i + 1 ] ) * em;
	}
	return w * em;
}

std::vector< std::string > QuizArena::Wrap( Font f, const std::string& s, float em, float maxW )
{
	std::vector< std::string > lines;
	const float space = Measure( f, " " ) * em;
	size_t start      = 0;
	while( start <= s.size() )
	{
		size_t nl        = s.find( '\n', start );
		std::string para = s.substr( start, nl == std::string::npos ? std::string::npos : nl - start );
		std::string line;
		float lw = 0;
		size_t p = 0;
		while( p < para.size() )
		{
			size_t e = para.find( ' ', p );
			std::string word = para.substr( p, e == std::string::npos ? std::string::npos : e - p );
			p                = e == std::string::npos ? para.size() : e + 1;
			if( word.empty() )
				continue;
			float ww = Measure( f, word ) * em;
			if( !line.empty() && lw + space + ww > maxW )
			{
				lines.push_back( line );
				line.clear();
				lw = 0;
			}
			if( line.empty() && ww > maxW )
			{
				// break a very long word by code points
				auto cps = DecodeUtf8( word );
				std::string chunk;
				for( uint32_t cp : cps )
				{
					std::string ch;
					if( cp < 0x80 )
						ch = (char)cp;
					else if( cp < 0x800 )
						ch = { (char)( 0xC0 | ( cp >> 6 ) ), (char)( 0x80 | ( cp & 0x3F ) ) };
					else if( cp < 0x10000 )
						ch = { (char)( 0xE0 | ( cp >> 12 ) ), (char)( 0x80 | ( ( cp >> 6 ) & 0x3F ) ), (char)( 0x80 | ( cp & 0x3F ) ) };
					else
						ch = { (char)( 0xF0 | ( cp >> 18 ) ), (char)( 0x80 | ( ( cp >> 12 ) & 0x3F ) ),
							   (char)( 0x80 | ( ( cp >> 6 ) & 0x3F ) ), (char)( 0x80 | ( cp & 0x3F ) ) };
					if( !chunk.empty() && Measure( f, chunk + ch ) * em > maxW )
					{
						lines.push_back( chunk );
						chunk.clear();
					}
					chunk += ch;
				}
				line = chunk;
				lw   = Measure( f, line ) * em;
				continue;
			}
			if( !line.empty() )
			{
				line += ' ';
				lw += space;
			}
			line += word;
			lw += ww;
		}
		lines.push_back( line );
		if( nl == std::string::npos )
			break;
		start = nl + 1;
	}
	while( !lines.empty() && lines.back().empty() )
		lines.pop_back();
	return lines;
}

// wraps and shrinks text into a box; returns the height used
float QuizArena::FitText( Font f, const std::string& s, float x, float top, float maxW, float maxH, float emMax, float emMin,
                          int maxLines, float align, RGBA c, float lineH )
{
	if( s.empty() )
		return 0;
	FontAtlas& fa = f == F_BOLD ? fontBold : fontReg;
	float em      = emMax;
	std::vector< std::string > lines;
	for( ;; )
	{
		lines = Wrap( f, s, em, maxW );
		if( ( (int)lines.size() <= maxLines && lines.size() * lineH * em <= maxH ) || em <= emMin )
			break;
		em = std::max( emMin, em * 0.94f );
	}
	if( (int)lines.size() > maxLines )
	{
		lines.resize( maxLines );
		lines.back() += "\xE2\x80\xA6";
	}
	float base = top + fa.ascent * em;
	for( auto& l : lines )
	{
		Text( f, l, x + maxW * align, base, em, align, c, maxW );
		base += lineH * em;
	}
	return lines.size() * lineH * em;
}

void QuizArena::QrQuad( float x, float y, float side, float alpha )
{
	if( !qr.ok || !qrTex )
		return;
	// whole output pixels per module: crisp on LED walls and projectors
	float px  = side * sc;
	float mod = std::max( 1.0f, std::floor( px / qr.size ) );
	float s   = mod * qr.size;
	float x0  = std::round( X( x ) + ( px - s ) * 0.5f );
	float y1  = std::round( Y( y ) - ( px - s ) * 0.5f );
	Quad( qrVerts, x0, y1 - s, x0 + s, y1, 0, 1, 1, 0, { 0.05f, 0.05f, 0.1f, alpha } );
}

const QuizArena::Picture* QuizArena::GetPicture( const std::string& name )
{
	if( name.empty() )
		return nullptr;
	auto it = pictures.find( name );
	if( it == pictures.end() )
	{
		PicEntry e;
		e.pending = std::make_shared< Decoded >();
		std::shared_ptr< Decoded > d = e.pending;
		std::string path             = QuizState::MediaPath( name );
		std::thread( [ d, path ]() {
			std::vector< unsigned char > file;
			if( ReadFile( path, file ) && !file.empty() )
			{
				int n          = 0;
				unsigned char* px = stbi_load_from_memory( file.data(), (int)file.size(), &d->w, &d->h, &n, 4 );
				if( px )
				{
					d->px.assign( px, px + (size_t)d->w * d->h * 4 );
					stbi_image_free( px );
					d->ok = d->w > 0 && d->h > 0 && d->w <= 8192 && d->h <= 8192;
				}
			}
			d->done = true;
		} ).detach();
		it = pictures.emplace( name, std::move( e ) ).first;
	}
	PicEntry& e = it->second;
	e.lastUse   = frameNow;
	if( e.pending && e.pending->done )
	{
		if( e.pending->ok )
		{
			glGenTextures( 1, &e.pic.tex );
			glBindTexture( GL_TEXTURE_2D, e.pic.tex );
			glPixelStorei( GL_UNPACK_ALIGNMENT, 1 );
			glTexImage2D( GL_TEXTURE_2D, 0, GL_RGBA8, e.pending->w, e.pending->h, 0, GL_RGBA, GL_UNSIGNED_BYTE, e.pending->px.data() );
			glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
			glGenerateMipmap( GL_TEXTURE_2D );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR_MIPMAP_LINEAR );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE );
			glTexParameteri( GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE );
			glBindTexture( GL_TEXTURE_2D, 0 );
			e.pic.w = e.pending->w;
			e.pic.h = e.pending->h;
		}
		else
			Log( "could not read picture %s", name.c_str() );
		e.pending.reset();
	}
	return e.pic.tex ? &e.pic : nullptr;
}

bool QuizArena::PictureBox( const std::string& name, float x, float y, float w, float h, float r, float alpha, bool card )
{
	const Picture* p = GetPicture( name );
	if( !p || alpha <= 0.001f )
	{
		if( card )// placeholder while it loads
			Rect( x, y, w, h, r, { 0, 0, 0, 0.2f * alpha } );
		return p != nullptr;
	}
	float k  = std::min( w / p->w, h / p->h );
	float pw = p->w * k, ph = p->h * k;
	float px = x + ( w - pw ) * 0.5f, py = y + ( h - ph ) * 0.5f;
	if( card )
		Shadow( px, py, pw, ph, r, 30, 0.35f * alpha );
	const float hw = pw * 0.5f * sc, hh = ph * 0.5f * sc, rad = std::min( { r * sc, hw, hh } );
	const float cx = X( px + pw * 0.5f ), cy = Y( py + ph * 0.5f );
	PicDraw d;
	d.tex = p->tex;
	// y up in output pixels: top edge (+hh) shows image row 0 -> v = 0
	const float pts[ 6 ][ 4 ] = { { -hw, -hh, 0, 1 }, { hw, -hh, 1, 1 }, { hw, hh, 1, 0 },
		                          { -hw, -hh, 0, 1 }, { hw, hh, 1, 0 },  { -hw, hh, 0, 0 } };
	for( auto& q : pts )
	{
		float v[ kImgFloats ] = { cx + q[ 0 ], cy + q[ 1 ], q[ 0 ], q[ 1 ], q[ 2 ], q[ 3 ], 0, 0, 1, 1, 1, alpha, hw, hh, rad, 0 };
		d.v.insert( d.v.end(), v, v + kImgFloats );
	}
	picDraws.push_back( std::move( d ) );
	return true;
}

void QuizArena::Flush()
{
	auto draw = [ & ]( GLuint prog, GLuint va, GLuint vb, const std::vector< float >& v, int stride ) {
		if( v.empty() )
			return;
		glUseProgram( prog );
		glUniform2f( glGetUniformLocation( prog, "uTarget" ), (float)outW, (float)outH );
		glBindVertexArray( va );
		glBindBuffer( GL_ARRAY_BUFFER, vb );
		glBufferData( GL_ARRAY_BUFFER, (GLsizeiptr)( v.size() * sizeof( float ) ), v.data(), GL_STREAM_DRAW );
		glDrawArrays( GL_TRIANGLES, 0, (GLsizei)( v.size() / stride ) );
	};
	draw( progRect, rectVao, rectVbo, rects, kRectFloats );
	for( auto& pd : picDraws )
	{
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, pd.tex );
		glUseProgram( progImage );
		glUniform1i( glGetUniformLocation( progImage, "uTex" ), 0 );
		draw( progImage, imgVao, imgVbo, pd.v, kImgFloats );
	}
	picDraws.clear();
	if( !qrVerts.empty() && qrTex )
	{
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, qrTex );
		glUseProgram( progQr );
		glUniform1i( glGetUniformLocation( progQr, "uTex" ), 0 );
		draw( progQr, vao, vbo, qrVerts, kFloats );
	}
	for( int i = 0; i < 2; ++i )
	{
		FontAtlas& fa            = i ? fontReg : fontBold;
		std::vector< float >& tv = i ? textR : textB;
		if( tv.empty() )
			continue;
		glActiveTexture( GL_TEXTURE0 );
		glBindTexture( GL_TEXTURE_2D, fa.Texture() );
		glUseProgram( progText );
		glUniform1i( glGetUniformLocation( progText, "uAtlas" ), 0 );
		draw( progText, vao, vbo, tv, kFloats );
	}
	glBindVertexArray( 0 );
	glBindBuffer( GL_ARRAY_BUFFER, 0 );
	rects.clear();
	textB.clear();
	textR.clear();
	qrVerts.clear();
}

// ---------------------------------------------------------------------------
// Screens (virtual canvas 1920 x 1080)
// ---------------------------------------------------------------------------

void QuizArena::DrawLobby( const ScreenSnapshot& s, const Theme& t, float a, double now )
{
	const float ts    = values[ P_TEXT_SIZE ];
	const float slide = ( 1 - a ) * 30;
	RGBA accent       = Hsv( values[ P_ACCENT ], values[ P_ACCENT_SAT ], values[ P_ACCENT_BRI ] );

	// QR card (right)
	const float qs = 600, qx = 1920 - 130 - qs, qy = 170 + slide;
	Shadow( qx, qy, qs, qs, 44, 50, 0.35f * a * ( t.light ? 0.5f : 1 ) );
	Rect( qx, qy, qs, qs, 40, { 1, 1, 1, a } );
	QrQuad( qx + 40, qy + 40, qs - 80, a );
	// URL under the QR
	std::string url = s.joinUrl;
	for( const char* pre : { "http://", "https://" } )
		if( url.rfind( pre, 0 ) == 0 )
			url = url.substr( std::strlen( pre ) );
	if( !url.empty() && url.back() == '/' )
		url.pop_back();
	Rect( qx, qy + qs + 30, qs, 92, 46, WithA( t.cardStrong, a ) );
	Text( F_BOLD, url, qx + qs * 0.5f, qy + qs + 30 + 62, 44, 0.5f, WithA( t.text, a ), qs - 60 );

	// title and instructions (left)
	const float lx = 130, lw = 1920 - 130 - qs - 130 - 100;
	float y        = 175 + slide;
	Rect( lx, y, 300 * ts, 56 * ts, 28 * ts, WithA( accent, a ) );
	Text( F_BOLD, TR( "LIVE QUIZ", "QUIZ AO VIVO" ), lx + 150 * ts, y + 39 * ts, 28 * ts, 0.5f,
	      WithA( t.light ? RGBA{ 1, 1, 1, 1 } : RGBA{ 1, 1, 1, 1 }, a ), 270 * ts );
	y += 56 * ts + 34;
	y += FitText( F_BOLD, s.title.empty() ? "Quiz" : s.title, lx, y, lw, 280, 108 * ts, 54, 2, 0, WithA( t.text, a ), 1.08f );
	y += 24;
	y += FitText( F_REG, TR( "Point your phone camera at the QR code and type your name to play.",
	                         "Aponte a câmara do telemóvel ao código QR e escreva o seu nome para jogar." ),
	              lx, y, lw, 140, 42 * ts, 28, 2, 0, WithA( t.dim, a ), 1.25f );

	// players count
	y = std::max( y + 40, 640.0f ) + slide * 0.5f;
	std::string count = std::to_string( s.participants );
	float cw          = Text( F_BOLD, count, lx, y + 100, 120 * ts, 0, WithA( accent.r + accent.g + accent.b > 0 ? accent : t.text, a ) );
	Text( F_REG, s.participants == 1 ? TR( "player", "participante" ) : TR( "players", "participantes" ), lx + cw + 22, y + 100,
	      44 * ts, 0, WithA( t.dim, a ) );

	// names (newest first, popping in)
	if( s.participants > lastPeople )
		for( int k = lastPeople; k < s.participants; ++k )
			joinAppear[ k ] = now;
	if( s.participants < lastPeople )
		joinAppear.clear();
	lastPeople = s.participants;
	float px = lx, py = y + 150;
	const float ph = 64 * ts, em = 32 * ts, maxX = lx + lw + 40;
	int row = 0;
	for( size_t i = 0; i < s.recentNames.size(); ++i )
	{
		const std::string& n = s.recentNames[ i ];
		float w              = std::min( 420.0f, Measure( F_BOLD, n ) * em ) + 48 * ts;
		if( px + w > maxX )
		{
			px = lx;
			py += ph + 16;
			if( ++row >= 3 || py + ph > 1030 )
				break;
		}
		int idx  = s.participants - 1 - (int)i;
		auto it  = joinAppear.find( idx );
		float k  = it == joinAppear.end() ? 1.0f : EaseOut( (float)( now - it->second ) / 0.45f );
		float pa = a * k;
		float dy = ( 1 - k ) * 22;
		Rect( px, py + dy, w, ph, ph * 0.5f, WithA( t.cardStrong, pa ) );
		Text( F_BOLD, n, px + w * 0.5f, py + dy + ph * 0.5f + em * 0.36f, em, 0.5f, WithA( t.text, pa ), w - 40 * ts );
		px += w + 14;
	}

	if( values[ P_HINTS ] > 0.5f && s.participants == 0 && !s.adminUrl.empty() )
	{
		std::string hint = std::string( TR( "Control panel: ", "Painel de controlo: " ) ) + s.adminUrl;
		Text( F_REG, hint, lx, 1040, 26, 0, WithA( t.dim, a * 0.8f ) );
	}
}

static std::string ShortUrl( std::string url )
{
	if( url.rfind( "http://", 0 ) == 0 )
		url = url.substr( 7 );
	else if( url.rfind( "https://", 0 ) == 0 )
		url = url.substr( 8 );
	if( !url.empty() && url.back() == '/' )
		url.pop_back();
	return url;
}

static std::string Clock( double secs )
{
	int s = (int)std::floor( std::max( 0.0, secs ) );
	char b[ 32 ];
	std::snprintf( b, sizeof( b ), "%d:%02d", s / 60, s % 60 );
	return b;
}

// question number, status, answered count, timer / stopwatch, timer bar
void QuizArena::DrawHeader( const ScreenSnapshot& s, const Theme& t, float a, float top, bool showUrl )
{
	const float ts      = values[ P_TEXT_SIZE ];
	RGBA accent         = Hsv( values[ P_ACCENT ], values[ P_ACCENT_SAT ], values[ P_ACCENT_BRI ] );
	const Question& q   = s.q;
	const bool revealed = s.status == QS_REVEALED;
	const float L = 120, R = 1800;
	std::string num = Fmt( TR( "QUESTION %d / %d", "PERGUNTA %d / %d" ), s.qIndex + 1, s.qCount );
	float nw        = Measure( F_BOLD, num ) * 28 * ts + 56;
	Rect( L, top, nw, 58 * ts, 29 * ts, WithA( accent, a ) );
	Text( F_BOLD, num, L + nw * 0.5f, top + 40 * ts, 28 * ts, 0.5f, WithA( { 1, 1, 1, 1 }, a ) );
	if( showUrl && !s.joinUrl.empty() )
		Text( F_REG, std::string( TR( "Join: ", "Entre em: " ) ) + ShortUrl( s.joinUrl ), L + nw + 24, top + 40 * ts, 28 * ts, 0,
		      WithA( t.dim, a ), 700 );

	std::string status;
	if( revealed )
		status = q.type == QT_TEXT ? TR( "Picked answers", "Respostas escolhidas" )
		         : q.correct >= 0  ? TR( "Correct answer", "Resposta certa" )
		                           : TR( "Results", "Resultados" );
	else if( s.status == QS_CLOSED )
		status = TR( "Voting closed", "Votação fechada" );
	else if( s.status == QS_IDLE )
		status = TR( "Get ready…", "Preparem-se…" );
	float right = R;
	auto pill   = [ & ]( const std::string& txt, bool urgent ) {
        float tw = std::max( 120.0f, Measure( F_BOLD, txt ) * 44 * ts + 60 );
        RGBA tc  = urgent ? RGBA{ 0.94f, 0.27f, 0.27f, 1 } : t.cardStrong;
        Rect( right - tw, top - 6, tw, 70 * ts, 35 * ts, WithA( tc, a ) );
        Text( F_BOLD, txt, right - tw * 0.5f, top + 46 * ts, 44 * ts, 0.5f, WithA( urgent ? RGBA{ 1, 1, 1, 1 } : t.text, a ) );
        right -= tw + 24;
	};
	if( s.timeLeft >= 0 && !revealed )
	{
		int secs = (int)std::ceil( s.timeLeft );
		pill( std::to_string( secs ), s.status == QS_OPEN && secs <= 5 );
	}
	else if( s.stopwatch && !revealed && s.status != QS_IDLE )
		pill( Clock( s.elapsed ), false );
	std::string ans = q.type == QT_TEXT ? Fmt( TR( "%d answers", "%d respostas" ), s.answered )
	                                    : Fmt( TR( "%d of %d answered", "%d de %d responderam" ), s.answered, s.participants );
	Text( F_REG, status.empty() ? ans : status + "  \xC2\xB7  " + ans, right, top + 42 * ts, 30 * ts, 1, WithA( t.dim, a ) );

	if( s.timeTotal > 0 && !revealed )
	{
		float f = Clamp01( (float)( s.timeLeft / s.timeTotal ) );
		Rect( L, top + 92 * ts, R - L, 10, 5, WithA( t.card, a ) );
		Rect( L, top + 92 * ts, ( R - L ) * f, 10, 5, WithA( accent, a ) );
	}
}

void QuizArena::DrawQuestion( const ScreenSnapshot& s, const Theme& t, float a, double now, float dt )
{
	if( s.q.type == QT_TEXT )
	{
		DrawTextQuestion( s, t, a, now );
		return;
	}
	const float ts      = values[ P_TEXT_SIZE ];
	const float slide   = ( 1 - a ) * 30;
	const Question& q   = s.q;
	const int n         = q.OptionCount();
	const bool revealed = s.status == QS_REVEALED;
	const bool hasImg   = !q.image.empty();
	const bool qrOn     = values[ P_QR_CORNER ] > 0.5f && !revealed && !hasImg;
	const int live      = Opt( P_LIVE_RESULTS );
	const bool showRes  = live == LIVE_ALWAYS || ( live == LIVE_CLOSED && s.status >= QS_CLOSED ) || ( live <= LIVE_REVEAL && revealed );
	const float rk      = revealAt >= 0 ? EaseOut( (float)( now - revealAt ) / 0.6f ) : 0.0f;

	const float L = 120, R = 1800, top = 64 + slide;
	DrawHeader( s, t, a, top, hasImg && values[ P_QR_CORNER ] > 0.5f );

	// question text
	const float qTop  = top + 130 * ts;
	const float optW  = hasImg ? 980 : qrOn ? 1340 : R - L;
	const float rowsH = n == 3 ? 3 * 132 * ts + 2 * 22 : 2 * 150 * ts + 26;
	const float optY  = 1080 - 70 - rowsH;
	{
		// measure first (invisible), then centre the question in the space above the answers
		const float boxH = optY - qTop - 30;
		float h          = FitText( F_BOLD, q.text, L, qTop, R - L, boxH, 80 * ts, 40, 3, 0, { 0, 0, 0, 0 }, 1.12f );
		FitText( F_BOLD, q.text, L, qTop + std::max( 0.0f, ( boxH - h ) * 0.45f ), R - L, boxH, 80 * ts, 40, 3, 0, WithA( t.text, a ),
		         1.12f );
	}
	if( hasImg )
		PictureBox( q.image, L + optW + 40, optY + slide, R - L - optW - 40, rowsH, 28, a );

	// options
	int sum = 0;
	for( int k = 0; k < n; ++k )
		sum += s.counts[ k ];
	const float rowH = n == 3 ? 132 * ts : 150 * ts, gap = n == 3 ? 22 : 26;
	for( int k = 0; k < n; ++k )
	{
		float target = showRes && sum > 0 ? (float)s.counts[ k ] / sum : 0.0f;
		bars[ k ] += ( target - bars[ k ] ) * Clamp01( dt * 5.0f );
		const float y  = optY + k * ( rowH + gap ) + slide * ( 1 + k * 0.4f );
		const bool ok  = revealed && q.correct == k;
		const bool dim = revealed && q.correct >= 0 && !ok;
		float ra       = a * ( dim ? 1 - 0.55f * rk : 1 );
		RGBA col       = kOptColor[ k ];
		if( ok )
		{
			Rect( L - 8 * rk, y - 8 * rk, optW + 16 * rk, rowH + 16 * rk, 36, WithA( kGreen, a * 0.45f * rk ), 22 );
			Rect( L, y, optW, rowH, 30, WithA( Mix( t.cardStrong, { kGreen.r, kGreen.g, kGreen.b, 0.95f }, rk ), a ) );
		}
		else
		{
			if( !t.light || t.background )
				Shadow( L, y, optW, rowH, 30, 24, t.shadow.a * ra );
			Rect( L, y, optW, rowH, 30, WithA( t.card, ra ) );
		}
		if( bars[ k ] > 0.002f )
			Rect( L, y, std::max( rowH, optW * bars[ k ] ), rowH, 30, WithA( ok ? RGBA{ 1, 1, 1, 0.22f } : WithA( col, 0.38f ), ra ) );
		const float bs = rowH - 32;
		Rect( L + 16, y + 16, bs, bs, 22 * ts, WithA( ok ? RGBA{ 1, 1, 1, 1 } : col, ra ) );
		Text( F_BOLD, kLetters[ k ], L + 16 + bs * 0.5f, y + 16 + bs * 0.5f + 22 * ts, 62 * ts, 0.5f,
		      WithA( ok ? kGreen : RGBA{ 1, 1, 1, 1 }, ra ) );
		float numW   = 0;
		const int nm = Opt( P_NUMBERS );
		if( showRes && nm != NUM_NONE )
		{
			int pct         = sum ? (int)std::lround( 100.0 * s.counts[ k ] / sum ) : 0;
			std::string big = nm == NUM_VOTES ? std::to_string( s.counts[ k ] ) : std::to_string( pct ) + "%";
			RGBA tc         = ok ? RGBA{ 1, 1, 1, 1 } : t.text;
			numW            = Text( F_BOLD, big, L + optW - 34, y + rowH * 0.5f + 20 * ts, 56 * ts, 1, WithA( tc, ra ) );
			if( nm == NUM_BOTH )
				numW += 16 + Text( F_REG, "(" + std::to_string( s.counts[ k ] ) + ")", L + optW - 34 - numW - 16,
				                   y + rowH * 0.5f + 16 * ts, 34 * ts, 1, WithA( ok ? RGBA{ 1, 1, 1, 0.85f } : t.dim, ra ) );
			numW += 30;
		}
		if( ok && q.correct >= 0 && !hasImg )
		{
			const char* lbl = TR( "CORRECT", "CERTA" );
			float lw        = Measure( F_BOLD, lbl ) * 26 * ts + 40;
			float lx        = L + optW - 34 - numW - lw;
			Rect( lx, y + rowH * 0.5f - 24 * ts, lw, 48 * ts, 24 * ts, WithA( { 1, 1, 1, 1 }, a * rk ) );
			Text( F_BOLD, lbl, lx + lw * 0.5f, y + rowH * 0.5f + 10 * ts, 26 * ts, 0.5f, WithA( kGreen, a * rk ) );
			numW += lw + 20;
		}
		const float tx = L + 16 + bs + 34;
		Text( F_BOLD, q.opts[ k ], tx, y + rowH * 0.5f + 19 * ts, 54 * ts, 0, WithA( ok ? RGBA{ 1, 1, 1, 1 } : t.text, ra ),
		      L + optW - 34 - numW - tx );
	}

	if( qrOn )
	{
		const float qs = 300, qx = R - qs, qy = optY + ( rowsH - qs - 56 ) * 0.5f;
		Rect( qx, qy, qs, qs, 26, { 1, 1, 1, a } );
		QrQuad( qx + 22, qy + 22, qs - 44, a );
		Text( F_BOLD, ShortUrl( s.joinUrl ), qx + qs * 0.5f, qy + qs + 44, 28, 0.5f, WithA( t.dim, a ), qs + 60 );
	}
}

// Written answers ("describe this photo"): question + picture while answering, then the answers the host picked
void QuizArena::DrawTextQuestion( const ScreenSnapshot& s, const Theme& t, float a, double now )
{
	const float ts      = values[ P_TEXT_SIZE ];
	const float slide   = ( 1 - a ) * 30;
	RGBA accent         = Hsv( values[ P_ACCENT ], values[ P_ACCENT_SAT ], values[ P_ACCENT_BRI ] );
	const Question& q   = s.q;
	const bool revealed = s.status == QS_REVEALED;
	const bool hasImg   = !q.image.empty();
	const bool qrOn     = values[ P_QR_CORNER ] > 0.5f;
	const float L = 120, R = 1800, top = 64 + slide;
	DrawHeader( s, t, a, top, false );
	const float bodyTop = top + 130 * ts, bodyBot = 1010;

	if( !revealed || s.picked.empty() )
	{
		// answering: picture left, question + counter right (or centred without a picture)
		float colX = L, colW = R - L;
		if( hasImg )
		{
			PictureBox( q.image, L, bodyTop + slide, 1000, bodyBot - bodyTop, 30, a );
			colX = L + 1000 + 60;
			colW = R - colX;
		}
		const float align = hasImg ? 0.0f : 0.5f;
		float y           = bodyTop + 10;
		y += FitText( F_BOLD, q.text, colX, y, colW, hasImg ? 360 : 300, ( hasImg ? 64 : 84 ) * ts, 36, hasImg ? 5 : 3, align,
		              WithA( t.text, a ), 1.12f );
		y += 24;
		std::string hint = revealed ? TR( "The host is picking the best answers…", "O apresentador está a escolher as melhores respostas…" )
		                            : TR( "Type your answer on your phone", "Escreva a sua resposta no telemóvel" );
		y += FitText( F_REG, hint, colX, y, colW, 120, 38 * ts, 24, 2, align, WithA( t.dim, a ), 1.2f );
		// answer counter
		std::string cnt = std::to_string( s.answered );
		float cy        = std::max( y + 150 * ts, hasImg ? 640.0f : 700.0f );
		if( hasImg )
		{
			float cw = Text( F_BOLD, cnt, colX, cy, 130 * ts, 0, WithA( accent, a ) );
			Text( F_REG, s.answered == 1 ? TR( "answer", "resposta" ) : TR( "answers", "respostas" ), colX + cw + 20, cy, 44 * ts, 0,
			      WithA( t.dim, a ) );
		}
		else
		{
			std::string lbl = s.answered == 1 ? TR( "answer", "resposta" ) : TR( "answers", "respostas" );
			float cw = Measure( F_BOLD, cnt ) * 130 * ts, lw = Measure( F_REG, lbl ) * 44 * ts;
			float x0 = 960 - ( cw + 20 + lw ) * 0.5f;
			Text( F_BOLD, cnt, x0, cy, 130 * ts, 0, WithA( accent, a ) );
			Text( F_REG, lbl, x0 + cw + 20, cy, 44 * ts, 0, WithA( t.dim, a ) );
		}
		if( qrOn && !revealed )
		{
			const float qs = 230;
			float qx = hasImg ? colX : R - qs, qy = bodyBot - qs - 40;
			Rect( qx, qy, qs, qs, 22, { 1, 1, 1, a } );
			QrQuad( qx + 18, qy + 18, qs - 36, a );
			Text( F_BOLD, ShortUrl( s.joinUrl ), hasImg ? qx + qs + 24 : qx + qs * 0.5f, hasImg ? qy + qs * 0.5f + 12 : qy + qs + 34, 28,
			      hasImg ? 0.0f : 0.5f, WithA( t.dim, a ), hasImg ? colW - qs - 30 : qs + 60 );
		}
		return;
	}

	// revealed: cards with the picked answers (pages of 4 / 6, every 8 s)
	float gx = L, gw = R - L, gy = bodyTop, gh = bodyBot - bodyTop;
	int cols = 2, rows = 3;
	if( hasImg )
	{
		PictureBox( q.image, L, bodyTop + slide, 620, gh, 28, a );
		gx   = L + 620 + 50;
		gw   = R - gx;
		cols = 1;
		rows = 4;
	}
	else
	{
		float h = FitText( F_BOLD, q.text, L, gy, gw, 120, 52 * ts, 32, 2, 0, WithA( t.text, a ), 1.1f );
		gy += h + 30;
		gh = bodyBot - gy;
	}
	const int per   = cols * rows;
	const int pages = ( (int)s.picked.size() + per - 1 ) / per;
	const double since = revealAt >= 0 ? now - revealAt : 0.0;
	const int page  = pages > 1 ? (int)( since / 8.0 ) % pages : 0;
	const double pageT = pages > 1 ? std::fmod( since, 8.0 ) : since;
	const int first = page * per, count = std::min( per, (int)s.picked.size() - first );
	const int usedRows = std::min( rows, ( count + cols - 1 ) / cols );
	const float gap = 22;
	const float ch  = std::min( 230.0f, ( gh - ( rows - 1 ) * gap ) / rows );
	const float cw  = ( gw - ( cols - 1 ) * gap ) / cols;
	const float oy  = gy + std::max( 0.0f, ( gh - usedRows * ch - ( usedRows - 1 ) * gap ) * 0.4f );
	for( int i = 0; i < count; ++i )
	{
		const auto& p = s.picked[ first + i ];
		float k       = EaseOut( (float)( pageT - 0.09 * i ) / 0.45f );
		float ca      = a * k;
		float x       = gx + ( i % cols ) * ( cw + gap );
		float y       = oy + ( i / cols ) * ( ch + gap ) + ( 1 - k ) * 30 + slide;
		Shadow( x, y, cw, ch, 26, 22, t.shadow.a * ca );
		Rect( x, y, cw, ch, 26, WithA( t.cardStrong, ca ) );
		Rect( x, y + 22, 8, ch - 44, 4, WithA( accent, ca ) );
		float nameH = 46 * ts;
		FitText( F_BOLD, p.text, x + 40, y + 24, cw - 70, ch - 48 - nameH, 46 * ts, 22, 4, 0, WithA( t.text, ca ), 1.16f );
		Text( F_REG, std::string( "\xE2\x80\x94 " ) + p.name, x + 40, y + ch - 26, 30 * ts, 0, WithA( t.dim, ca ), cw - 70 );
	}
	if( pages > 1 )
		for( int i = 0; i < pages; ++i )
			Rect( gx + gw * 0.5f - pages * 14 + i * 28, bodyBot + 30, 14, 14, 7, WithA( i == page ? accent : t.card, a ) );
}

void QuizArena::DrawLeaderboard( const ScreenSnapshot& s, const Theme& t, float a, double now )
{
	const float ts = values[ P_TEXT_SIZE ];
	RGBA accent    = Hsv( values[ P_ACCENT ], values[ P_ACCENT_SAT ], values[ P_ACCENT_BRI ] );
	const float slide = ( 1 - a ) * 30;
	Text( F_BOLD, TR( "Leaderboard", "Classificação" ), 960, 150 + slide, 92 * ts, 0.5f, WithA( t.text, a ), 1600 );
	if( !s.title.empty() )
		Text( F_REG, s.title, 960, 205 + slide, 34 * ts, 0.5f, WithA( t.dim, a ), 1400 );

	const int topN = std::clamp( Opt( P_TOP_N ), 3, 16 );
	int rows       = std::min( topN, (int)s.leaderboard.size() );
	if( rows == 0 )
	{
		Text( F_REG, TR( "No scores yet", "Ainda sem pontuações" ), 960, 560, 48 * ts, 0.5f, WithA( t.dim, a ) );
		return;
	}
	const bool twoCols = rows > 8;
	const int perCol   = twoCols ? ( rows + 1 ) / 2 : rows;
	const float colW   = twoCols ? 800 : 1200;
	const float avail  = 1080 - 270 - 60;
	const float rowH   = std::min( 104.0f * ts, ( avail - ( perCol - 1 ) * 16 ) / perCol );
	const float gap    = std::min( 16.0f, ( avail - perCol * rowH ) / std::max( 1, perCol - 1 ) );
	const float top    = 270 + std::max( 0.0f, avail - perCol * rowH - ( perCol - 1 ) * gap ) * 0.35f;
	const int maxScore = std::max( 1, s.leaderboard[ 0 ].score );
	static const RGBA medal[ 3 ] = { { 0.96f, 0.77f, 0.26f, 1 }, { 0.81f, 0.84f, 0.89f, 1 }, { 0.82f, 0.54f, 0.31f, 1 } };
	for( int i = 0; i < rows; ++i )
	{
		const auto& r  = s.leaderboard[ i ];
		int col        = twoCols ? i / perCol : 0;
		int ri         = twoCols ? i % perCol : i;
		float x        = twoCols ? 960 - 20 - colW + col * ( colW + 40 ) : 960 - colW * 0.5f;
		float k        = EaseOut( (float)( now - shownAt - 0.08 * i ) / 0.45f );
		float ra       = a * k;
		float y        = top + ri * ( rowH + gap ) + ( 1 - k ) * 40 + slide;
		Shadow( x, y, colW, rowH, rowH * 0.3f, 20, t.shadow.a * ra );
		Rect( x, y, colW, rowH, rowH * 0.3f, WithA( i < 3 ? t.cardStrong : t.card, ra ) );
		Rect( x, y, std::max( rowH, colW * r.score / (float)maxScore ), rowH, rowH * 0.3f, WithA( accent, 0.18f * ra ) );
		float bs = rowH - 24;
		Rect( x + 12, y + 12, bs, bs, bs * 0.5f, WithA( i < 3 ? medal[ i ] : t.card, ra ) );
		float em = std::min( 46 * ts, rowH * 0.44f );
		Text( F_BOLD, std::to_string( i + 1 ), x + 12 + bs * 0.5f, y + rowH * 0.5f + em * 0.36f, em * 0.9f, 0.5f,
		      WithA( i < 3 ? RGBA{ 0.15f, 0.1f, 0.02f, 1 } : t.text, ra ) );
		std::string pts = std::to_string( r.score );
		float pw        = Text( F_BOLD, pts, x + colW - 36, y + rowH * 0.5f + em * 0.36f, em, 1, WithA( t.text, ra ) );
		Text( F_BOLD, r.name, x + 12 + bs + 28, y + rowH * 0.5f + em * 0.36f, em, 0, WithA( t.text, ra ), colW - bs - 120 - pw );
	}
}

void QuizArena::DrawBanner( const std::string& msg, const Theme& t, float a )
{
	float w = Measure( F_BOLD, msg ) * 28 + 60;
	Rect( 960 - w * 0.5f, 1000, w, 56, 28, { 0.75f, 0.12f, 0.16f, 0.92f * a } );
	Text( F_BOLD, msg, 960, 1037, 28, 0.5f, { 1, 1, 1, a } );
}

// ---------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------

static int ViewKey( const ScreenSnapshot& s )
{
	return s.screen * 1000000 + ( s.screen == SCR_QUESTION ? s.q.id : 0 );
}

FFResult QuizArena::ProcessOpenGL( ProcessOpenGLStruct* pGL )
{
	GLuint hostFBO = pGL ? pGL->HostFBO : 0;
	outW           = (int)currentViewport.width;
	outH           = (int)currentViewport.height;
	if( outW <= 0 || outH <= 0 || !progRect )
		return FF_SUCCESS;

	const double now = FrameClock();
	const float dt   = lastFrame < 0 ? 0.0f : (float)std::min( 0.25, now - lastFrame );
	lastFrame        = now;
	frameNow         = now;
	PushConfig();
	UpdateFonts();

	// fit the 1920x1080 layout into the output
	sc = std::min( outW / 1920.0f, outH / 1080.0f );
	ox = ( outW - 1920.0f * sc ) * 0.5f;
	oy = ( outH - 1080.0f * sc ) * 0.5f;

	ScreenSnapshot snap = Quiz().Snapshot();
	UpdateQr( snap.joinUrl );
	if( !haveCur )
	{
		cur     = snap;
		haveCur = true;
		phase   = 1;
		phaseT0 = now;
		shownAt = now;
	}
	if( ViewKey( snap ) != ViewKey( cur ) )
	{
		if( phase != 0 )
		{
			phase   = 0;
			phaseT0 = now - ( phase == 1 ? 0.0 : 0.0 );
		}
		if( now - phaseT0 >= 0.25 || cur.screen == SCR_HIDDEN )
		{
			cur      = snap;
			phase    = 1;
			phaseT0  = now;
			shownAt  = now;
			revealAt = cur.status == QS_REVEALED ? now - 10 : -1;
			lastStatus = cur.status;
			for( float& b : bars )
				b = 0;
		}
	}
	else
	{
		cur = snap;
		if( phase == 0 )
		{
			phase   = 1;
			phaseT0 = now;
		}
	}
	if( cur.screen == SCR_QUESTION && cur.status != lastStatus )
	{
		if( cur.status == QS_REVEALED )
			revealAt = now;
		else
			revealAt = -1;
		lastStatus = cur.status;
	}
	float a = 1;
	if( phase == 0 )
		a = 1 - Clamp01( (float)( now - phaseT0 ) / 0.25f );
	else if( phase == 1 )
	{
		a = EaseOut( (float)( now - phaseT0 ) / 0.45f );
		if( a >= 1 )
			phase = 2;
	}

	const Theme th = MakeTheme();
	bool wantBg    = th.background && snap.screen != SCR_HIDDEN;
	bgVis += ( ( wantBg ? 1.0f : 0.0f ) - bgVis ) * Clamp01( dt * 4.0f );
	if( dt == 0 )
		bgVis = wantBg ? 1.0f : 0.0f;

	glDisable( GL_DEPTH_TEST );
	glDisable( GL_CULL_FACE );
	glDisable( GL_SCISSOR_TEST );
	glBindFramebuffer( GL_FRAMEBUFFER, hostFBO );
	glViewport( currentViewport.x, currentViewport.y, outW, outH );
	glClearColor( 0, 0, 0, 0 );
	glClear( GL_COLOR_BUFFER_BIT );
	glEnable( GL_BLEND );
	glBlendFunc( GL_ONE, GL_ONE_MINUS_SRC_ALPHA );

	if( bgVis > 0.001f )
	{
		RGBA acc  = Hsv( values[ P_ACCENT ], values[ P_ACCENT_SAT ], values[ P_ACCENT_BRI ] );
		RGBA glow = Hsv( values[ P_ACCENT ] + 0.12f, 0.6f, 1.0f );
		if( th.light )
			acc = Mix( acc, { 1, 1, 1, 1 }, 0.5f ), glow = Mix( glow, { 1, 1, 1, 1 }, 0.6f );
		glUseProgram( progBg );
		glUniform2f( glGetUniformLocation( progBg, "uRes" ), (float)outW, (float)outH );
		glUniform1f( glGetUniformLocation( progBg, "uTime" ), (float)now );
		glUniform1f( glGetUniformLocation( progBg, "uAnim" ), values[ P_BG_ANIM ] );
		glUniform1f( glGetUniformLocation( progBg, "uAlpha" ), bgVis );
		glUniform3f( glGetUniformLocation( progBg, "uC0" ), th.bg0.r, th.bg0.g, th.bg0.b );
		glUniform3f( glGetUniformLocation( progBg, "uC1" ), th.bg1.r, th.bg1.g, th.bg1.b );
		glUniform3f( glGetUniformLocation( progBg, "uAccent" ), acc.r, acc.g, acc.b );
		glUniform3f( glGetUniformLocation( progBg, "uGlow2" ), glow.r, glow.g, glow.b );
		glBindVertexArray( emptyVao );
		glDrawArrays( GL_TRIANGLES, 0, 3 );
		glBindVertexArray( 0 );
	}

	switch( cur.screen )
	{
		case SCR_LOBBY: DrawLobby( cur, th, a, now ); break;
		case SCR_QUESTION: DrawQuestion( cur, th, a, now, dt ); break;
		case SCR_LEADERBOARD: DrawLeaderboard( cur, th, a, now ); break;
		default: break;
	}
	if( snap.screen != SCR_HIDDEN )
	{
		if( !snap.serverError.empty() )
			DrawBanner( std::string( TR( "Web server: ", "Servidor web: " ) ) + snap.serverError, th, 1 );
		else if( values[ P_HINTS ] > 0.5f && snap.qCount == 0 )
			DrawBanner( TR( "Add questions in the control panel", "Adicione perguntas no painel de controlo" ), th, 1 );
	}
	Flush();

	glDisable( GL_BLEND );
	glActiveTexture( GL_TEXTURE0 );
	glBindTexture( GL_TEXTURE_2D, 0 );
	glBindVertexArray( 0 );
	glUseProgram( 0 );
	glBindFramebuffer( GL_FRAMEBUFFER, hostFBO );
	return FF_SUCCESS;
}
