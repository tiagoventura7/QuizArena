#pragma once
#include <FFGLSDK.h>
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "FontAtlas.h"
#include "HttpServer.h"
#include "QrMatrix.h"
#include "QuizState.h"

enum Param : unsigned int
{
	// Control (MIDI / OSC / keyboard mappable)
	P_ADVANCE = 0,
	P_BACK,
	P_NEXT,
	P_PREV,
	P_REVEAL,
	P_VOTING,
	P_LOBBY,
	P_LEADERBOARD,
	P_HIDE,
	P_OPEN_PANEL,
	// Display
	P_LIVE_RESULTS,
	P_NUMBERS,
	P_QR_CORNER,
	P_TOP_N,
	P_TEXT_SIZE,
	P_HINTS,
	// Look
	P_THEME,
	P_ACCENT,
	P_ACCENT_SAT,
	P_ACCENT_BRI,
	P_BG_ANIM,
	P_FONT,
	// Server
	P_PORT,
	P_PIN,
	P_PUBLIC_URL,
	P_COUNT
};

struct RGBA
{
	float r = 1, g = 1, b = 1, a = 1;
};

class QuizArena : public CFFGLPlugin
{
public:
	QuizArena();
	~QuizArena() override;

	FFResult InitGL( const FFGLViewportStruct* vp ) override;
	FFResult ProcessOpenGL( ProcessOpenGLStruct* pGL ) override;
	FFResult DeInitGL() override;

	FFResult SetFloatParameter( unsigned int index, float value ) override;
	float GetFloatParameter( unsigned int index ) override;
	FFResult SetTextParameter( unsigned int index, const char* value ) override;
	char* GetTextParameter( unsigned int index ) override;
	char* GetParameterDisplay( unsigned int index ) override;

private:
	struct Theme
	{
		RGBA text, dim, card, cardStrong, shadow, bg0, bg1;
		bool background = true;
		bool light      = false;
	};
	enum Font
	{
		F_BOLD,
		F_REG
	};

	// layout in a virtual 1920x1080 canvas (y down), fitted into the output
	float X( float x ) const { return ox + x * sc; }
	float Y( float y ) const { return (float)outH - ( oy + y * sc ); }

	void PushConfig();
	void UpdateFonts();
	void UpdateQr( const std::string& url );
	Theme MakeTheme() const;

	void Rect( float x, float y, float w, float h, float r, RGBA c, float soft = 0 );
	void Shadow( float x, float y, float w, float h, float r, float blur, float alpha );
	float Text( Font f, const std::string& s, float x, float base, float em, float align, RGBA c, float maxW = 0 );
	float Measure( Font f, const std::string& s );
	std::vector< std::string > Wrap( Font f, const std::string& s, float em, float maxW );
	float FitText( Font f, const std::string& s, float x, float top, float maxW, float maxH, float emMax, float emMin, int maxLines,
	               float align, RGBA c, float lineH = 1.18f );
	void QrQuad( float x, float y, float side, float alpha );
	struct Picture
	{
		GLuint tex = 0;
		int w = 0, h = 0;
	};
	const Picture* GetPicture( const std::string& name );
	// draws the picture fitted ("contain") into the box; returns false while it is still loading
	bool PictureBox( const std::string& name, float x, float y, float w, float h, float r, float alpha, bool card = true );
	void DrawTextQuestion( const qz::ScreenSnapshot& s, const Theme& t, float a, double now );
	void DrawHeader( const qz::ScreenSnapshot& s, const Theme& t, float a, float top, bool showUrl );
	void Flush();

	void DrawLobby( const qz::ScreenSnapshot& s, const Theme& t, float a, double now );
	void DrawQuestion( const qz::ScreenSnapshot& s, const Theme& t, float a, double now, float dt );
	void DrawLeaderboard( const qz::ScreenSnapshot& s, const Theme& t, float a, double now );
	void DrawBanner( const std::string& msg, const Theme& t, float a );

	std::string Str( unsigned int i ) const;
	int Opt( unsigned int i ) const;

	// parameters
	float values[ P_COUNT ] = {};
	std::string texts[ P_COUNT ];
	mutable std::mutex paramMutex;
	std::string displayBuf;
	qz::ServiceConfig pushed;
	bool pushedOnce = false;

	// view state
	qz::ScreenSnapshot cur;
	bool haveCur      = false;
	int phase         = 2;// 0 out, 1 in, 2 stable
	double phaseT0    = 0;
	double shownAt    = 0;
	double lastFrame  = -1;
	double revealAt   = -1;
	int lastStatus    = -1;
	float bars[ qz::kMaxOptions ] = { 0, 0, 0 };
	float bgVis       = 0;
	int lastPeople    = 0;
	std::map< int, double > joinAppear;// join index -> time it appeared on screen

	// fonts
	qz::FontAtlas fontBold, fontReg;
	std::string fontKey = "\x01";

	// QR
	std::string qrUrl;
	qz::QrMatrix qr;
	GLuint qrTex = 0;
	bool qrDirty = false;

	// GL
	GLuint progText = 0, progQr = 0, progRect = 0, progBg = 0;
	GLuint vao = 0, vbo = 0, rectVao = 0, rectVbo = 0, emptyVao = 0;
	int outW = 0, outH = 0;
	float sc = 1, ox = 0, oy = 0;
	std::vector< float > rects, textB, textR, qrVerts;

	// pictures (decoded on a background thread)
	struct Decoded
	{
		std::atomic< bool > done{ false };
		bool ok = false;
		int w = 0, h = 0;
		std::vector< unsigned char > px;
	};
	struct PicEntry
	{
		Picture pic;
		std::shared_ptr< Decoded > pending;
		double lastUse = 0;
	};
	std::map< std::string, PicEntry > pictures;
	struct PicDraw
	{
		GLuint tex;
		std::vector< float > v;
	};
	std::vector< PicDraw > picDraws;
	GLuint progImage = 0, imgVao = 0, imgVbo = 0;
	double frameNow = 0;
};
