#include "QuizState.h"
#include "Platform.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <random>
#include <sstream>

namespace fs = std::filesystem;
using json   = nlohmann::json;

namespace qz
{
static double SteadyNow()
{
	using namespace std::chrono;
	static const auto t0 = steady_clock::now();
	return duration< double >( steady_clock::now() - t0 ).count();
}

static fs::path U8( const std::string& s )
{
	return fs::u8path( s );
}

static std::string ToU8( const fs::path& p )
{
	auto s = p.u8string();
	return std::string( s.begin(), s.end() );
}

static bool WriteFileAtomic( const std::string& path, const std::string& data )
{
	fs::path p   = U8( path );
	fs::path tmp = p;
	tmp += ".tmp";
	{
		std::ofstream f( tmp, std::ios::binary | std::ios::trunc );
		if( !f )
			return false;
		f.write( data.data(), (std::streamsize)data.size() );
		if( !f )
			return false;
	}
	std::error_code ec;
	fs::rename( tmp, p, ec );
	if( ec )
	{
		fs::remove( p, ec );
		fs::rename( tmp, p, ec );
	}
	return !ec;
}

static bool ReadText( const std::string& path, std::string& out )
{
	std::ifstream f( U8( path ), std::ios::binary );
	if( !f )
		return false;
	std::ostringstream ss;
	ss << f.rdbuf();
	out = ss.str();
	return true;
}

// UTF-8 aware truncation to n code points
static std::string TruncateUtf8( const std::string& s, size_t n )
{
	size_t cps = 0, i = 0;
	while( i < s.size() )
	{
		unsigned char c = (unsigned char)s[ i ];
		size_t len      = c < 0x80 ? 1 : ( c >> 5 ) == 6 ? 2 : ( c >> 4 ) == 14 ? 3 : ( c >> 3 ) == 30 ? 4 : 1;
		if( cps == n )
			return s.substr( 0, i );
		i += len;
		++cps;
	}
	return s;
}

static std::string CleanText( const std::string& in, size_t maxCp, bool allowNewlines )
{
	std::string s;
	s.reserve( in.size() );
	for( size_t i = 0; i < in.size(); ++i )
	{
		unsigned char c = (unsigned char)in[ i ];
		if( c == '\r' )
			continue;
		if( c == '\n' )
		{
			s += allowNewlines ? '\n' : ' ';
			continue;
		}
		if( c == '\t' )
			c = ' ';
		if( c < 0x20 || c == 0x7f )
			continue;
		s += (char)c;
	}
	// valid UTF-8 only (json would throw on invalid sequences)
	std::string v;
	for( size_t i = 0; i < s.size(); )
	{
		unsigned char c = (unsigned char)s[ i ];
		size_t len      = c < 0x80 ? 1 : ( c >> 5 ) == 6 ? 2 : ( c >> 4 ) == 14 ? 3 : ( c >> 3 ) == 30 ? 4 : 0;
		bool ok         = len > 0 && i + len <= s.size();
		for( size_t k = 1; ok && k < len; ++k )
			ok = ( (unsigned char)s[ i + k ] >> 6 ) == 2;
		if( ok )
		{
			v.append( s, i, len );
			i += len;
		}
		else
			++i;
	}
	// trim
	size_t a = v.find_first_not_of( " \n" ), b = v.find_last_not_of( " \n" );
	v        = a == std::string::npos ? std::string() : v.substr( a, b - a + 1 );
	return TruncateUtf8( v, maxCp );
}

int Question::OptionCount() const
{
	if( type == QT_TEXT )
		return 0;
	return opts[ 2 ].empty() ? 2 : 3;
}

// ---------------------------------------------------------------------------
// Images
// ---------------------------------------------------------------------------

static const char* kB64 = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static std::string B64Encode( const std::string& in )
{
	std::string out;
	out.reserve( ( in.size() + 2 ) / 3 * 4 );
	for( size_t i = 0; i < in.size(); i += 3 )
	{
		uint32_t n = (uint32_t)(unsigned char)in[ i ] << 16;
		if( i + 1 < in.size() )
			n |= (uint32_t)(unsigned char)in[ i + 1 ] << 8;
		if( i + 2 < in.size() )
			n |= (uint32_t)(unsigned char)in[ i + 2 ];
		out += kB64[ ( n >> 18 ) & 63 ];
		out += kB64[ ( n >> 12 ) & 63 ];
		out += i + 1 < in.size() ? kB64[ ( n >> 6 ) & 63 ] : '=';
		out += i + 2 < in.size() ? kB64[ n & 63 ] : '=';
	}
	return out;
}

static std::string B64Decode( const std::string& in )
{
	int map[ 256 ];
	for( int& m : map )
		m = -1;
	for( int i = 0; i < 64; ++i )
		map[ (unsigned char)kB64[ i ] ] = i;
	std::string out;
	uint32_t buf = 0;
	int bits     = 0;
	for( char c : in )
	{
		int v = map[ (unsigned char)c ];
		if( v < 0 )
			continue;
		buf = ( buf << 6 ) | (uint32_t)v;
		bits += 6;
		if( bits >= 8 )
		{
			bits -= 8;
			out += (char)( ( buf >> bits ) & 0xFF );
		}
	}
	return out;
}

bool QuizState::ValidMediaName( const std::string& n )
{
	if( n.size() != 20 || n[ 16 ] != '.' )
		return false;
	for( int i = 0; i < 16; ++i )
		if( !std::isxdigit( (unsigned char)n[ i ] ) || std::isupper( (unsigned char)n[ i ] ) )
			return false;
	std::string ext = n.substr( 17 );
	return ext == "jpg" || ext == "png";
}

std::string QuizState::MediaPath( const std::string& n )
{
	if( !ValidMediaName( n ) )
		return {};
	return ToU8( U8( DataDir() ) / "media" / U8( n ) );
}

std::string QuizState::SaveMedia( const std::string& bytes, std::string& err )
{
	const char* ext = nullptr;
	if( bytes.size() > 3 && (unsigned char)bytes[ 0 ] == 0xFF && (unsigned char)bytes[ 1 ] == 0xD8 && (unsigned char)bytes[ 2 ] == 0xFF )
		ext = "jpg";
	else if( bytes.size() > 8 && bytes.compare( 0, 8, "\x89PNG\r\n\x1a\n" ) == 0 )
		ext = "png";
	if( !ext )
	{
		err = "format";
		return {};
	}
	if( bytes.size() > 12 * 1024 * 1024 )
	{
		err = "too large";
		return {};
	}
	uint64_t h = 1469598103934665603ull;// FNV-1a: same picture -> same file
	for( unsigned char c : bytes )
		h = ( h ^ c ) * 1099511628211ull;
	char name[ 32 ];
	std::snprintf( name, sizeof( name ), "%016llx.%s", (unsigned long long)h, ext );
	std::error_code ec;
	fs::create_directories( U8( DataDir() ) / "media", ec );
	std::string path = MediaPath( name );
	if( !fs::exists( U8( path ), ec ) && !WriteFileAtomic( path, bytes ) )
	{
		err = "write";
		return {};
	}
	return name;
}

QuizState& Quiz()
{
	static QuizState s;
	return s;
}

QuizState::QuizState()
{
	rng = (uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count() ^ (uint64_t)std::random_device{}();
}

std::string QuizState::SanitizeName( const std::string& s )
{
	return CleanText( s, 24, false );
}

std::string QuizState::SanitizeFileName( const std::string& s )
{
	std::string out;
	for( char c : CleanText( s, 60, false ) )
	{
		unsigned char u = (unsigned char)c;
		if( u >= 0x80 || std::isalnum( u ) || c == ' ' || c == '-' || c == '_' )
			out += c;
	}
	size_t a = out.find_first_not_of( ' ' ), b = out.find_last_not_of( ' ' );
	out      = a == std::string::npos ? std::string() : out.substr( a, b - a + 1 );
	if( out.size() > 8 && out.compare( out.size() - 8, 8, ".session" ) == 0 )
		out.erase( out.size() - 8 );
	return out;
}

int QuizState::Points( const Question& q, double secs, const Settings& s )
{
	if( q.correct < 0 )
		return 0;
	if( !s.speedBonus )
		return s.basePoints;
	double T = q.timeLimit > 0 ? q.timeLimit : 30.0;
	double f = std::clamp( secs / T, 0.0, 1.0 );
	return (int)std::lround( s.basePoints * ( 1.0 - 0.5 * f ) );
}

std::string QuizState::NewToken()
{
	static const char* digits = "abcdefghijkmnpqrstuvwxyz23456789";
	std::string t;
	for( int i = 0; i < 20; ++i )
	{
		rng ^= rng << 13;
		rng ^= rng >> 7;
		rng ^= rng << 17;
		t += digits[ rng % 32 ];
	}
	return t;
}

void QuizState::Touch( bool quiz, bool session )
{
	dirtyQuiz    = dirtyQuiz || quiz;
	dirtySession = dirtySession || session;
	++version;
}

int QuizState::IndexOfId( int id ) const
{
	for( size_t i = 0; i < questions.size(); ++i )
		if( questions[ i ].id == id )
			return (int)i;
	return -1;
}

QuizState::QRun& QuizState::Run( int qid )
{
	return runs[ qid ];
}

const QuizState::QRun* QuizState::FindRun( int qid ) const
{
	auto it = runs.find( qid );
	return it == runs.end() ? nullptr : &it->second;
}

// ---------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------

std::string QuizState::PathFor( const std::string& n, bool session ) const
{
	return ToU8( U8( DataDir() ) / U8( n + ( session ? ".session.json" : ".json" ) ) );
}

static json QuestionToJson( const Question& q )
{
	return json{ { "id", q.id },
		         { "type", q.type == QT_TEXT ? "text" : "choice" },
		         { "text", q.text },
		         { "image", q.image },
		         { "options", json::array( { q.opts[ 0 ], q.opts[ 1 ], q.opts[ 2 ] } ) },
		         { "correct", q.correct },
		         { "time", q.timeLimit } };
}

std::string QuizState::QuizJsonLocked() const
{
	json j;
	j[ "format" ]   = "QuizArena/1";
	j[ "title" ]    = title;
	j[ "settings" ] = { { "autoOpen", settings.autoOpen },
		                { "autoReveal", settings.autoReveal },
		                { "points", settings.basePoints },
		                { "speedBonus", settings.speedBonus },
		                { "stopwatch", settings.stopwatch },
		                { "soundPhones", settings.soundPhones },
		                { "soundPanel", settings.soundPanel },
		                { "pickPoints", settings.pickPoints } };
	j[ "questions" ] = json::array();
	for( auto& q : questions )
		j[ "questions" ].push_back( QuestionToJson( q ) );
	return j.dump( 2 );
}

std::string QuizState::QuizJson() const
{
	std::lock_guard< std::mutex > lock( m );
	return QuizJsonLocked();
}

std::string QuizState::SessionJsonLocked() const
{
	json j;
	j[ "screen" ]  = screen;
	j[ "current" ] = current >= 0 && current < (int)questions.size() ? questions[ current ].id : -1;
	j[ "runs" ]    = json::object();
	for( auto& [ id, r ] : runs )
		j[ "runs" ][ std::to_string( id ) ] = { { "status", r.status }, { "elapsed", ElapsedLocked( id ) }, { "picked", r.picked } };
	j[ "people" ] = json::array();
	for( auto& p : people )
	{
		json a = json::object();
		for( auto& [ qid, ans ] : p.answers )
		{
			json e = { ans.opt, std::round( ans.secs * 1000.0 ) / 1000.0 };
			if( !ans.text.empty() )
				e.push_back( ans.text );
			a[ std::to_string( qid ) ] = e;
		}
		j[ "people" ].push_back( { { "token", p.token }, { "name", p.name }, { "joined", p.joined }, { "answers", a } } );
	}
	return j.dump();
}

static bool ParseQuiz( const std::string& text, std::string& title, Settings& st, std::vector< Question >& qs, int& nextId,
                       std::string& err, int firstFreeId = 1 )
{
	json j = json::parse( text, nullptr, false );
	if( j.is_discarded() || !j.is_object() )
	{
		err = "invalid JSON";
		return false;
	}
	title = CleanText( j.value( "title", std::string() ), 120, false );
	if( j.contains( "settings" ) && j[ "settings" ].is_object() )
	{
		auto& s       = j[ "settings" ];
		st.autoOpen   = s.value( "autoOpen", true );
		st.autoReveal = s.value( "autoReveal", false );
		st.basePoints = std::clamp( s.value( "points", 1000 ), 0, 100000 );
		st.speedBonus = s.value( "speedBonus", true );
		st.stopwatch   = s.value( "stopwatch", false );
		st.soundPhones = s.value( "soundPhones", true );
		st.soundPanel  = s.value( "soundPanel", false );
		st.pickPoints  = std::clamp( s.value( "pickPoints", 1000 ), 0, 100000 );
	}
	qs.clear();
	int maxId = 0;
	if( j.contains( "questions" ) && j[ "questions" ].is_array() )
	{
		for( auto& e : j[ "questions" ] )
		{
			if( !e.is_object() || qs.size() >= 500 )
				continue;
			Question q;
			q.id   = e.value( "id", 0 );
			q.text = CleanText( e.value( "text", std::string() ), 300, true );
			if( e.contains( "options" ) && e[ "options" ].is_array() )
				for( int k = 0; k < kMaxOptions && k < (int)e[ "options" ].size(); ++k )
					if( e[ "options" ][ k ].is_string() )
						q.opts[ k ] = CleanText( e[ "options" ][ k ].get< std::string >(), 120, false );
			q.correct   = e.value( "correct", 0 );
			q.timeLimit = std::clamp( e.value( "time", 0 ), 0, 3600 );
			q.type      = e.value( "type", std::string() ) == "text" ? QT_TEXT : QT_CHOICE;
			q.image     = e.value( "image", std::string() );
			if( !QuizState::ValidMediaName( q.image ) )
				q.image.clear();
			if( q.type == QT_TEXT )
				q.correct = -1;
			else if( q.correct < -1 || q.correct >= q.OptionCount() )
				q.correct = 0;
			qs.push_back( q );
		}
	}
	// unique, positive ids
	std::vector< int > seen;
	for( auto& q : qs )
		maxId = std::max( maxId, q.id );
	maxId = std::max( maxId, firstFreeId - 1 );// new questions never reuse the id (and answers) of a deleted one
	for( auto& q : qs )
	{
		if( q.id <= 0 || std::find( seen.begin(), seen.end(), q.id ) != seen.end() )
			q.id = ++maxId;
		seen.push_back( q.id );
	}
	nextId = maxId + 1;
	return true;
}

bool QuizState::LoadFileLocked( const std::string& n, std::string& err )
{
	std::string text;
	if( !ReadText( PathFor( n, false ), text ) )
	{
		err = "not found";
		return false;
	}
	std::string t;
	Settings st;
	std::vector< Question > qs;
	int nid = 1;
	if( !ParseQuiz( text, t, st, qs, nid, err ) )
		return false;
	name      = n;
	title     = t;
	settings  = st;
	questions = qs;
	nextId    = nid;
	screen    = SCR_LOBBY;
	current   = -1;
	runs.clear();
	people.clear();
	byToken.clear();
	LoadSessionLocked();
	return true;
}

void QuizState::LoadSessionLocked()
{
	std::string text;
	if( !ReadText( PathFor( name, true ), text ) )
		return;
	json j = json::parse( text, nullptr, false );
	if( j.is_discarded() || !j.is_object() )
		return;
	try
	{
		screen = std::clamp( j.value( "screen", 0 ), 0, (int)SCR_HIDDEN );
		current = IndexOfId( j.value( "current", -1 ) );
		if( j.contains( "runs" ) && j[ "runs" ].is_object() )
			for( auto& [ k, v ] : j[ "runs" ].items() )
			{
				int id = std::atoi( k.c_str() );
				if( IndexOfId( id ) < 0 )
					continue;
				QRun r;
				r.status        = std::clamp( v.value( "status", 0 ), 0, (int)QS_REVEALED );
				r.elapsedBefore = v.value( "elapsed", 0.0 );
				r.openedAt      = SteadyNow();
				if( v.contains( "picked" ) && v[ "picked" ].is_array() )
					for( auto& t : v[ "picked" ] )
						if( t.is_string() )
							r.picked.push_back( t.get< std::string >() );
				runs[ id ]      = r;
			}
		if( j.contains( "people" ) && j[ "people" ].is_array() )
			for( auto& e : j[ "people" ] )
			{
				Participant p;
				p.token  = e.value( "token", std::string() );
				p.name   = SanitizeName( e.value( "name", std::string() ) );
				p.joined = e.value( "joined", (int64_t)0 );
				if( p.token.empty() || p.name.empty() || byToken.count( p.token ) )
					continue;
				if( e.contains( "answers" ) && e[ "answers" ].is_object() )
					for( auto& [ k, v ] : e[ "answers" ].items() )
						if( v.is_array() && v.size() >= 2 )
						{
							int id = std::atoi( k.c_str() );
							if( IndexOfId( id ) >= 0 )
								p.answers[ id ] = { v[ 0 ].get< int >(), v[ 1 ].get< double >(),
									                v.size() > 2 && v[ 2 ].is_string() ? v[ 2 ].get< std::string >() : std::string() };
						}
				byToken[ p.token ] = people.size();
				people.push_back( std::move( p ) );
			}
	}
	catch( ... )
	{
		Log( "session file of '%s' ignored (invalid)", name.c_str() );
	}
	if( screen == SCR_QUESTION && current < 0 )
		screen = SCR_LOBBY;
}

static const char* kSampleEn = R"({
  "title": "Quiz Arena",
  "questions": [
    { "text": "What is the capital of Australia?", "options": ["Sydney", "Canberra", "Melbourne"], "correct": 1, "time": 20 },
    { "text": "Which planet is known as the Red Planet?", "options": ["Venus", "Jupiter", "Mars"], "correct": 2, "time": 20 },
    { "text": "How many minutes does a regular football match last?", "options": ["80", "90", "100"], "correct": 1, "time": 15 }
  ]
})";
static const char* kSamplePt = R"({
  "title": "Quiz Arena",
  "questions": [
    { "text": "Qual é a capital da Austrália?", "options": ["Sydney", "Camberra", "Melbourne"], "correct": 1, "time": 20 },
    { "text": "Que planeta é conhecido como o planeta vermelho?", "options": ["Vénus", "Júpiter", "Marte"], "correct": 2, "time": 20 },
    { "text": "Quantos minutos dura um jogo de futebol (tempo regulamentar)?", "options": ["80", "90", "100"], "correct": 1, "time": 15 }
  ]
})";

void QuizState::LoadInitial( bool portuguese )
{
	std::lock_guard< std::mutex > lock( m );
	std::string last;
	ReadText( ToU8( U8( DataDir() ) / "last-quiz.txt" ), last );
	last = SanitizeFileName( last );
	std::string err;
	if( !last.empty() && LoadFileLocked( last, err ) )
	{
		Log( "quiz '%s' loaded (%d questions, %d participants)", name.c_str(), (int)questions.size(), (int)people.size() );
		++version;
		return;
	}
	if( LoadFileLocked( "quiz", err ) )
	{
		++version;
		return;
	}
	// first run: a sample quiz
	const char* sample = portuguese ? kSamplePt : kSampleEn;
	if( const char* l = std::getenv( "QZ_SAMPLE_LANG" ) )
		sample = std::string( l ) == "pt" ? kSamplePt : kSampleEn;
	ParseQuiz( sample, title, settings, questions, nextId, err );
	name = "quiz";
	Touch( true, true );
	Log( "sample quiz created" );
}

void QuizState::FlushIfNeeded( bool force )
{
	std::lock_guard< std::mutex > lock( m );
	double now = SteadyNow();
	if( !dirtyQuiz && !dirtySession )
		return;
	if( !force && now - lastSave < 1.0 )
		return;
	lastSave = now;
	if( dirtyQuiz && !WriteFileAtomic( PathFor( name, false ), QuizJsonLocked() ) )
		Log( "could not write %s", PathFor( name, false ).c_str() );
	if( dirtySession && !WriteFileAtomic( PathFor( name, true ), SessionJsonLocked() ) )
		Log( "could not write %s", PathFor( name, true ).c_str() );
	if( dirtyQuiz )
		WriteFileAtomic( ToU8( U8( DataDir() ) / "last-quiz.txt" ), name );
	dirtyQuiz = dirtySession = false;
}

std::vector< std::string > QuizState::ListQuizzes() const
{
	std::vector< std::string > out;
	std::error_code ec;
	for( auto& e : fs::directory_iterator( U8( DataDir() ), ec ) )
	{
		if( !e.is_regular_file( ec ) || e.path().extension() != ".json" )
			continue;
		std::string stem = ToU8( e.path().stem() );
		if( stem.size() > 8 && stem.compare( stem.size() - 8, 8, ".session" ) == 0 )
			continue;
		out.push_back( stem );
	}
	std::sort( out.begin(), out.end() );
	return out;
}

std::string QuizState::QuizName() const
{
	std::lock_guard< std::mutex > lock( m );
	return name;
}

bool QuizState::OpenQuiz( const std::string& n0, std::string& err )
{
	FlushIfNeeded( true );
	std::string n = SanitizeFileName( n0 );
	std::lock_guard< std::mutex > lock( m );
	if( n.empty() || !LoadFileLocked( n, err ) )
	{
		if( err.empty() )
			err = "invalid name";
		return false;
	}
	WriteFileAtomic( ToU8( U8( DataDir() ) / "last-quiz.txt" ), name );
	++version;
	return true;
}

bool QuizState::NewQuiz( const std::string& n0, std::string& err )
{
	FlushIfNeeded( true );
	std::string n = SanitizeFileName( n0 );
	std::lock_guard< std::mutex > lock( m );
	if( n.empty() )
	{
		err = "invalid name";
		return false;
	}
	std::error_code ec;
	if( fs::exists( U8( PathFor( n, false ) ), ec ) )
	{
		err = "exists";
		return false;
	}
	name  = n;
	title = n0;
	questions.clear();
	Question q;
	q.id      = 1;
	q.opts[ 0 ] = "A";
	q.opts[ 1 ] = "B";
	q.opts[ 2 ] = "C";
	questions.push_back( q );
	nextId   = 2;
	settings = Settings();
	screen   = SCR_LOBBY;
	current  = -1;
	runs.clear();
	people.clear();
	byToken.clear();
	fs::remove( U8( PathFor( n, true ) ), ec );
	Touch( true, true );
	return true;
}

bool QuizState::SaveAs( const std::string& n0, std::string& err )
{
	std::string n = SanitizeFileName( n0 );
	std::lock_guard< std::mutex > lock( m );
	if( n.empty() )
	{
		err = "invalid name";
		return false;
	}
	name = n;
	Touch( true, true );
	return true;
}

bool QuizState::DeleteQuiz( const std::string& n0, std::string& err )
{
	std::string n = SanitizeFileName( n0 );
	std::lock_guard< std::mutex > lock( m );
	if( n.empty() || n == name )
	{
		err = "cannot delete the open quiz";
		return false;
	}
	std::error_code ec;
	fs::remove( U8( PathFor( n, false ) ), ec );
	fs::remove( U8( PathFor( n, true ) ), ec );
	++version;
	return true;
}

bool QuizState::ImportQuiz( const std::string& n0, const std::string& text, std::string& err )
{
	FlushIfNeeded( true );
	std::string n = SanitizeFileName( n0 );
	std::string t;
	Settings st;
	std::vector< Question > qs;
	int nid = 1;
	if( n.empty() )
	{
		err = "invalid name";
		return false;
	}
	if( !ParseQuiz( text, t, st, qs, nid, err ) )
		return false;
	{
		json j = json::parse( text, nullptr, false );
		if( j.is_object() && j.contains( "media" ) && j[ "media" ].is_object() )
			for( auto& [ k, v ] : j[ "media" ].items() )
				if( ValidMediaName( k ) && v.is_string() )
				{
					std::string e2, saved = SaveMedia( B64Decode( v.get< std::string >() ), e2 );
					if( !saved.empty() && saved != k )// keep the name the questions use
					{
						std::error_code ec;
						fs::copy_file( U8( MediaPath( saved ) ), U8( MediaPath( k ) ), fs::copy_options::skip_existing, ec );
					}
				}
	}
	std::lock_guard< std::mutex > lock( m );
	name      = n;
	title     = t;
	settings  = st;
	questions = qs;
	nextId    = nid;
	screen    = SCR_LOBBY;
	current   = -1;
	runs.clear();
	people.clear();
	byToken.clear();
	std::error_code ec;
	fs::remove( U8( PathFor( n, true ) ), ec );
	Touch( true, true );
	return true;
}

// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

bool QuizState::SetQuizJson( const std::string& body, std::string& err )
{
	std::string t;
	Settings st;
	std::vector< Question > qs;
	int nid = 1, firstFree;
	{
		std::lock_guard< std::mutex > lock( m );
		firstFree = nextId;
	}
	if( !ParseQuiz( body, t, st, qs, nid, err, firstFree ) )
		return false;
	std::lock_guard< std::mutex > lock( m );
	// keep the current question (by id) and drop answers/runs of removed questions
	int curId = current >= 0 && current < (int)questions.size() ? questions[ current ].id : -1;
	questions = qs;
	title     = t;
	settings  = st;
	nextId    = std::max( nextId, nid );
	current   = IndexOfId( curId );
	if( screen == SCR_QUESTION && current < 0 )
		screen = SCR_LOBBY;
	for( auto it = runs.begin(); it != runs.end(); )
		it = IndexOfId( it->first ) < 0 ? runs.erase( it ) : std::next( it );
	for( auto& p : people )
		for( auto it = p.answers.begin(); it != p.answers.end(); )
			it = IndexOfId( it->first ) < 0 ? p.answers.erase( it ) : std::next( it );
	Touch( true, true );
	return true;
}

// ---------------------------------------------------------------------------
// Flow
// ---------------------------------------------------------------------------

double QuizState::ElapsedLocked( int qid ) const
{
	const QRun* r = FindRun( qid );
	if( !r )
		return 0;
	return r->elapsedBefore + ( r->status == QS_OPEN ? SteadyNow() - r->openedAt : 0.0 );
}

double QuizState::TimeLeftLocked( const Question& q ) const
{
	if( q.timeLimit <= 0 )
		return -1;
	const QRun* r = FindRun( q.id );
	if( !r || r->status == QS_IDLE )
		return q.timeLimit;
	return std::max( 0.0, q.timeLimit - ElapsedLocked( q.id ) );
}

void QuizState::OpenLocked()
{
	if( current < 0 || current >= (int)questions.size() )
		return;
	QRun& r = Run( questions[ current ].id );
	if( r.status == QS_OPEN )
		return;
	if( r.status == QS_REVEALED || ( questions[ current ].timeLimit > 0 && TimeLeftLocked( questions[ current ] ) <= 0 ) )
		r.elapsedBefore = 0;// a fresh run of the timer
	r.status   = QS_OPEN;
	r.openedAt = SteadyNow();
}

void QuizState::CloseLocked()
{
	if( current < 0 || current >= (int)questions.size() )
		return;
	QRun& r = Run( questions[ current ].id );
	if( r.status != QS_OPEN )
		return;
	r.elapsedBefore += SteadyNow() - r.openedAt;
	r.status = QS_CLOSED;
}

void QuizState::ShowLocked( int index )
{
	if( questions.empty() )
	{
		screen = SCR_LOBBY;
		return;
	}
	index = std::clamp( index, 0, (int)questions.size() - 1 );
	if( index != current )
		CloseLocked();// only one question takes answers at a time
	current = index;
	screen  = SCR_QUESTION;
	QRun& r = Run( questions[ index ].id );
	if( r.status == QS_IDLE && settings.autoOpen )
		OpenLocked();
}

void QuizState::Show( int index )
{
	std::lock_guard< std::mutex > lock( m );
	ShowLocked( index );
	Touch( false, true );
}

void QuizState::Advance()
{
	std::lock_guard< std::mutex > lock( m );
	const int n = (int)questions.size();
	switch( screen )
	{
		case SCR_HIDDEN: screen = SCR_LOBBY; break;
		case SCR_LOBBY:
			if( n )
				ShowLocked( current < 0 ? 0 : current );
			break;
		case SCR_QUESTION:
		{
			if( current < 0 || current >= n )
			{
				ShowLocked( 0 );
				break;
			}
			QRun& r = Run( questions[ current ].id );
			if( r.status == QS_IDLE )
				OpenLocked();
			else if( r.status != QS_REVEALED )
			{
				CloseLocked();
				r.status = QS_REVEALED;
			}
			else if( current + 1 < n )
				ShowLocked( current + 1 );
			else
				screen = SCR_LEADERBOARD;
			break;
		}
		case SCR_LEADERBOARD:
			if( current + 1 < n )
				ShowLocked( current + 1 );
			break;
	}
	Touch( false, true );
}

void QuizState::Back()
{
	std::lock_guard< std::mutex > lock( m );
	switch( screen )
	{
		case SCR_QUESTION:
			if( current > 0 )
				ShowLocked( current - 1 );
			else
			{
				CloseLocked();
				screen = SCR_LOBBY;
			}
			break;
		case SCR_LEADERBOARD:
			if( current >= 0 )
				ShowLocked( current );
			else
				screen = SCR_LOBBY;
			break;
		case SCR_HIDDEN: screen = SCR_LOBBY; break;
		default: break;
	}
	Touch( false, true );
}

void QuizState::NextQuestion()
{
	std::lock_guard< std::mutex > lock( m );
	if( current + 1 < (int)questions.size() )
		ShowLocked( screen == SCR_QUESTION || current >= 0 ? current + 1 : 0 );
	else if( !questions.empty() )
	{
		CloseLocked();
		screen = SCR_LEADERBOARD;
	}
	Touch( false, true );
}

void QuizState::PrevQuestion()
{
	std::lock_guard< std::mutex > lock( m );
	if( current > 0 )
		ShowLocked( current - 1 );
	else
	{
		CloseLocked();
		screen = SCR_LOBBY;
	}
	Touch( false, true );
}

void QuizState::Reveal()
{
	std::lock_guard< std::mutex > lock( m );
	if( current < 0 || current >= (int)questions.size() )
		return;
	CloseLocked();
	Run( questions[ current ].id ).status = QS_REVEALED;
	screen                                = SCR_QUESTION;
	Touch( false, true );
}

void QuizState::OpenVoting()
{
	std::lock_guard< std::mutex > lock( m );
	if( current < 0 && !questions.empty() )
		ShowLocked( 0 );
	OpenLocked();
	if( current >= 0 )
		screen = SCR_QUESTION;
	Touch( false, true );
}

void QuizState::CloseVoting()
{
	std::lock_guard< std::mutex > lock( m );
	CloseLocked();
	Touch( false, true );
}

void QuizState::ToggleVoting()
{
	std::lock_guard< std::mutex > lock( m );
	if( current >= 0 && current < (int)questions.size() && Run( questions[ current ].id ).status == QS_OPEN )
		CloseLocked();
	else
	{
		if( current < 0 && !questions.empty() )
			ShowLocked( 0 );
		OpenLocked();
		if( current >= 0 )
			screen = SCR_QUESTION;
	}
	Touch( false, true );
}

void QuizState::SetScreen( int s )
{
	std::lock_guard< std::mutex > lock( m );
	s = std::clamp( s, 0, (int)SCR_HIDDEN );
	if( s == SCR_QUESTION )
	{
		ShowLocked( current < 0 ? 0 : current );
	}
	else
		screen = s;
	Touch( false, true );
}

void QuizState::ResetAnswers()
{
	std::lock_guard< std::mutex > lock( m );
	for( auto& p : people )
		p.answers.clear();
	runs.clear();
	current = -1;
	screen  = SCR_LOBBY;
	Touch( false, true );
}

void QuizState::ResetAll()
{
	std::lock_guard< std::mutex > lock( m );
	people.clear();
	byToken.clear();
	runs.clear();
	current = -1;
	screen  = SCR_LOBBY;
	Touch( false, true );
}

bool QuizState::Kick( const std::string& token )
{
	std::lock_guard< std::mutex > lock( m );
	auto it = byToken.find( token );
	if( it == byToken.end() )
		return false;
	people.erase( people.begin() + (long)it->second );
	byToken.clear();
	for( size_t i = 0; i < people.size(); ++i )
		byToken[ people[ i ].token ] = i;
	Touch( false, true );
	return true;
}

void QuizState::Tick()
{
	std::lock_guard< std::mutex > lock( m );
	if( current < 0 || current >= (int)questions.size() )
		return;
	const Question& q = questions[ current ];
	auto it           = runs.find( q.id );
	if( q.timeLimit <= 0 || it == runs.end() || it->second.status != QS_OPEN )
		return;
	if( ElapsedLocked( q.id ) >= q.timeLimit )
	{
		CloseLocked();
		if( settings.autoReveal )
			it->second.status = QS_REVEALED;
		Touch( false, true );
	}
}

// ---------------------------------------------------------------------------
// Participants
// ---------------------------------------------------------------------------

std::string QuizState::Join( const std::string& rawName, std::string& err )
{
	std::string n = SanitizeName( rawName );
	if( n.empty() )
	{
		err = "name";
		return {};
	}
	std::lock_guard< std::mutex > lock( m );
	if( people.size() >= 5000 )
	{
		err = "full";
		return {};
	}
	Participant p;
	p.token  = NewToken();
	p.name   = n;
	p.joined = (int64_t)std::time( nullptr );
	byToken[ p.token ] = people.size();
	people.push_back( std::move( p ) );
	Touch( false, true );
	return people.back().token;
}

bool QuizState::Answer( const std::string& token, int qid, int opt, std::string& err )
{
	std::lock_guard< std::mutex > lock( m );
	auto it = byToken.find( token );
	if( it == byToken.end() )
	{
		err = "unknown";
		return false;
	}
	if( current < 0 || current >= (int)questions.size() || questions[ current ].id != qid )
	{
		err = "closed";
		return false;
	}
	const Question& q = questions[ current ];
	const QRun* r     = FindRun( q.id );
	if( !r || r->status != QS_OPEN )
	{
		err = "closed";
		return false;
	}
	if( q.type != QT_CHOICE || opt < 0 || opt >= q.OptionCount() )
	{
		err = "option";
		return false;
	}
	Participant& p = people[ it->second ];
	if( p.answers.count( qid ) )
	{
		err = "already";
		return false;
	}
	p.answers[ qid ] = { opt, ElapsedLocked( qid ) };
	Touch( false, true );
	return true;
}

bool QuizState::AnswerText( const std::string& token, int qid, const std::string& raw, std::string& err )
{
	std::string text = CleanText( raw, 200, false );
	if( text.empty() )
	{
		err = "empty";
		return false;
	}
	std::lock_guard< std::mutex > lock( m );
	auto it = byToken.find( token );
	if( it == byToken.end() )
	{
		err = "unknown";
		return false;
	}
	if( current < 0 || current >= (int)questions.size() || questions[ current ].id != qid || questions[ current ].type != QT_TEXT )
	{
		err = "closed";
		return false;
	}
	const QRun* r = FindRun( qid );
	if( !r || r->status != QS_OPEN )
	{
		err = "closed";
		return false;
	}
	Participant& p = people[ it->second ];
	if( p.answers.count( qid ) )
	{
		err = "already";
		return false;
	}
	p.answers[ qid ] = { -1, ElapsedLocked( qid ), text };
	Touch( false, true );
	return true;
}

bool QuizState::Pick( int qid, const std::string& token, bool on )
{
	std::lock_guard< std::mutex > lock( m );
	if( IndexOfId( qid ) < 0 || !byToken.count( token ) )
		return false;
	auto& v = Run( qid ).picked;
	auto it = std::find( v.begin(), v.end(), token );
	if( on && it == v.end() )
		v.push_back( token );
	else if( !on && it != v.end() )
		v.erase( it );
	else
		return true;
	Touch( false, true );
	return true;
}

Settings QuizState::GetSettings() const
{
	std::lock_guard< std::mutex > lock( m );
	return settings;
}

void QuizState::SetTunnel( const TunnelInfo& t )
{
	std::lock_guard< std::mutex > lock( m );
	if( t.enabled == tunnel.enabled && t.state == tunnel.state && t.url == tunnel.url && t.message == tunnel.message )
		return;
	tunnel = t;
	++version;
}

std::string QuizState::ExportJson() const
{
	json j;
	{
		std::lock_guard< std::mutex > lock( m );
		j = json::parse( QuizJsonLocked() );
	}
	json media = json::object();
	for( auto& q : j[ "questions" ] )
	{
		std::string n = q.value( "image", std::string() );
		std::string data;
		if( !n.empty() && !media.contains( n ) && ReadText( MediaPath( n ), data ) )
			media[ n ] = B64Encode( data );
	}
	if( !media.empty() )
		j[ "media" ] = media;
	return j.dump( 2 );
}

// ---------------------------------------------------------------------------
// Views
// ---------------------------------------------------------------------------

void QuizState::CountsLocked( const Question& q, int counts[ kMaxOptions ], int& answered ) const
{
	for( int k = 0; k < kMaxOptions; ++k )
		counts[ k ] = 0;
	answered = 0;
	for( auto& p : people )
	{
		auto it = p.answers.find( q.id );
		if( it == p.answers.end() )
			continue;
		++answered;
		if( it->second.opt >= 0 && it->second.opt < kMaxOptions )
			++counts[ it->second.opt ];
	}
}

std::vector< QuizState::Score > QuizState::ScoresLocked() const
{
	std::vector< Score > s;
	s.reserve( people.size() );
	for( auto& p : people )
	{
		Score sc;
		sc.p = &p;
		for( auto& [ qid, a ] : p.answers )
		{
			const QRun* r = FindRun( qid );
			int qi        = IndexOfId( qid );
			if( !r || r->status != QS_REVEALED || qi < 0 )
				continue;
			const Question& q = questions[ qi ];
			if( q.type == QT_TEXT )
			{
				if( std::find( r->picked.begin(), r->picked.end(), p.token ) != r->picked.end() )
				{
					sc.score += settings.pickPoints;
					++sc.correct;
					sc.time += a.secs;
				}
			}
			else if( q.correct >= 0 && a.opt == q.correct )
			{
				sc.score += Points( q, a.secs, settings );
				++sc.correct;
				sc.time += a.secs;
			}
		}
		s.push_back( sc );
	}
	std::stable_sort( s.begin(), s.end(), []( const Score& a, const Score& b ) {
		if( a.score != b.score )
			return a.score > b.score;
		if( a.correct != b.correct )
			return a.correct > b.correct;
		return a.time < b.time;
	} );
	return s;
}

static const char* ScreenName( int s )
{
	switch( s )
	{
		case SCR_QUESTION: return "question";
		case SCR_LEADERBOARD: return "leaderboard";
		case SCR_HIDDEN: return "hidden";
		default: return "lobby";
	}
}

std::string QuizState::ParticipantJson( const std::string& token ) const
{
	std::lock_guard< std::mutex > lock( m );
	json j;
	j[ "v" ]      = version.load();
	j[ "screen" ] = ScreenName( screen );
	j[ "title" ]  = title;
	j[ "people" ] = people.size();
	j[ "stopwatch" ] = settings.stopwatch;
	j[ "sound" ]     = settings.soundPhones;
	auto it       = byToken.find( token );
	const Participant* me = it == byToken.end() ? nullptr : &people[ it->second ];
	auto scores           = ScoresLocked();
	if( me )
	{
		int rank = 0, score = 0;
		for( size_t i = 0; i < scores.size(); ++i )
			if( scores[ i ].p == me )
				rank = (int)i + 1, score = scores[ i ].score;
		j[ "me" ] = { { "name", me->name }, { "score", score }, { "rank", rank } };
	}
	else
		j[ "me" ] = nullptr;

	if( screen == SCR_QUESTION && current >= 0 && current < (int)questions.size() )
	{
		const Question& q = questions[ current ];
		const QRun* r     = FindRun( q.id );
		int status        = r ? r->status : QS_IDLE;
		json jq;
		jq[ "id" ]     = q.id;
		jq[ "i" ]      = current + 1;
		jq[ "n" ]      = questions.size();
		jq[ "text" ]   = q.text;
		jq[ "status" ] = status;
		jq[ "type" ]   = q.type == QT_TEXT ? "text" : "choice";
		if( !q.image.empty() )
			jq[ "image" ] = "/media/" + q.image;
		jq[ "elapsed" ] = std::round( ElapsedLocked( q.id ) * 10.0 ) / 10.0;
		jq[ "options" ] = json::array();
		for( int k = 0; k < q.OptionCount(); ++k )
			jq[ "options" ].push_back( q.opts[ k ] );
		double tl = TimeLeftLocked( q );
		if( tl >= 0 )
		{
			jq[ "timeLeft" ]  = std::round( tl * 10.0 ) / 10.0;
			jq[ "timeTotal" ] = q.timeLimit;
		}
		int mine = -1;
		const AnswerRec* myAns = nullptr;
		if( me )
		{
			auto a = me->answers.find( q.id );
			if( a != me->answers.end() )
				mine = a->second.opt, myAns = &a->second;
		}
		jq[ "my" ] = mine;
		jq[ "answered" ] = myAns != nullptr;
		if( myAns )
		{
			jq[ "mySecs" ] = std::round( myAns->secs * 10.0 ) / 10.0;
			if( q.type == QT_TEXT )
				jq[ "myText" ] = myAns->text;
		}
		if( status == QS_REVEALED && q.type == QT_TEXT )
		{
			jq[ "picked" ] = json::array();
			bool mePicked  = false;
			if( r )
				for( auto& t : r->picked )
				{
					auto pi = byToken.find( t );
					if( pi == byToken.end() )
						continue;
					const Participant& pp = people[ pi->second ];
					auto a                = pp.answers.find( q.id );
					if( a == pp.answers.end() )
						continue;
					if( &pp == me )
						mePicked = true;
					if( jq[ "picked" ].size() < 12 )
						jq[ "picked" ].push_back( { { "name", pp.name }, { "text", a->second.text } } );
				}
			jq[ "myPicked" ] = mePicked;
			jq[ "points" ]   = mePicked ? settings.pickPoints : 0;
		}
		else if( status == QS_REVEALED )
		{
			jq[ "correct" ] = q.correct;
			int counts[ kMaxOptions ], answered;
			CountsLocked( q, counts, answered );
			jq[ "counts" ] = json::array( { counts[ 0 ], counts[ 1 ], counts[ 2 ] } );
			if( me && mine >= 0 && q.correct >= 0 && mine == q.correct )
				jq[ "points" ] = Points( q, me->answers.at( q.id ).secs, settings );
			else
				jq[ "points" ] = 0;
		}
		j[ "q" ] = jq;
	}
	if( screen == SCR_LEADERBOARD )
	{
		j[ "top" ] = json::array();
		for( size_t i = 0; i < scores.size() && i < 10; ++i )
			j[ "top" ].push_back( { { "name", scores[ i ].p->name }, { "score", scores[ i ].score } } );
	}
	return j.dump();
}

std::string QuizState::AdminJson() const
{
	std::lock_guard< std::mutex > lock( m );
	json j;
	j[ "v" ]       = version.load();
	j[ "name" ]    = name;
	j[ "quiz" ]    = json::parse( QuizJsonLocked() );
	j[ "screen" ]  = ScreenName( screen );
	j[ "current" ] = current;
	j[ "joinUrl" ] = joinUrl;
	j[ "adminUrl" ] = adminUrl;
	j[ "ips" ]     = ips;
	j[ "port" ]    = port;
	j[ "pin" ]     = pinSet;
	j[ "serverError" ] = serverError;
	j[ "dataDir" ] = DataDir();
	j[ "runs" ]    = json::array();
	for( auto& q : questions )
	{
		const QRun* r = FindRun( q.id );
		int counts[ kMaxOptions ], answered;
		CountsLocked( q, counts, answered );
		json e = { { "id", q.id },
			       { "status", r ? r->status : 0 },
			       { "counts", json::array( { counts[ 0 ], counts[ 1 ], counts[ 2 ] } ) },
			       { "answered", answered } };
		double tl = TimeLeftLocked( q );
		if( tl >= 0 )
			e[ "timeLeft" ] = std::round( tl * 10.0 ) / 10.0;
		e[ "elapsed" ] = std::round( ElapsedLocked( q.id ) * 10.0 ) / 10.0;
		e[ "picked" ]  = r ? r->picked.size() : 0;
		j[ "runs" ].push_back( e );
	}
	// written answers of the current question, for the host to pick from
	j[ "texts" ] = json::array();
	if( current >= 0 && current < (int)questions.size() && questions[ current ].type == QT_TEXT )
	{
		const Question& q = questions[ current ];
		const QRun* r     = FindRun( q.id );
		for( auto& p : people )
		{
			auto a = p.answers.find( q.id );
			if( a == p.answers.end() )
				continue;
			bool picked = r && std::find( r->picked.begin(), r->picked.end(), p.token ) != r->picked.end();
			j[ "texts" ].push_back( { { "token", p.token },
				                      { "name", p.name },
				                      { "text", a->second.text },
				                      { "secs", std::round( a->second.secs * 10.0 ) / 10.0 },
				                      { "picked", picked } } );
		}
	}
	j[ "tunnel" ] = { { "enabled", tunnel.enabled }, { "state", tunnel.state }, { "url", tunnel.url }, { "message", tunnel.message } };
	auto scores = ScoresLocked();
	j[ "people" ] = json::array();
	for( size_t i = 0; i < scores.size(); ++i )
	{
		auto& s = scores[ i ];
		j[ "people" ].push_back( { { "rank", i + 1 },
			                       { "token", s.p->token },
			                       { "name", s.p->name },
			                       { "score", s.score },
			                       { "correct", s.correct },
			                       { "answers", s.p->answers.size() } } );
	}
	return j.dump();
}

static std::string CsvField( const std::string& s )
{
	std::string v = s;
	if( !v.empty() && ( v[ 0 ] == '=' || v[ 0 ] == '+' || v[ 0 ] == '-' || v[ 0 ] == '@' ) )
		v = "'" + v;// no formulas when opened in a spreadsheet
	std::string o = "\"";
	for( char c : v )
		o += c == '"' ? std::string( "\"\"" ) : std::string( 1, c );
	return o + "\"";
}

std::string QuizState::ResultsCsv() const
{
	std::lock_guard< std::mutex > lock( m );
	auto scores = ScoresLocked();
	std::string out = "\xEF\xBB\xBF";// UTF-8 BOM (Excel)
	out += "rank;name;score;correct";
	for( size_t i = 0; i < questions.size(); ++i )
		out += ";Q" + std::to_string( i + 1 );
	out += "\r\n";
	static const char* letters[] = { "A", "B", "C" };
	for( size_t i = 0; i < scores.size(); ++i )
	{
		auto& s = scores[ i ];
		out += std::to_string( i + 1 ) + ";" + CsvField( s.p->name ) + ";" + std::to_string( s.score ) + ";" +
		       std::to_string( s.correct );
		for( auto& q : questions )
		{
			auto a = s.p->answers.find( q.id );
			out += ";";
			if( a != s.p->answers.end() && a->second.opt >= 0 && a->second.opt < kMaxOptions )
				out += letters[ a->second.opt ];
			else if( a != s.p->answers.end() && !a->second.text.empty() )
				out += CsvField( a->second.text );
		}
		out += "\r\n";
	}
	return out;
}

ScreenSnapshot QuizState::Snapshot() const
{
	std::lock_guard< std::mutex > lock( m );
	ScreenSnapshot s;
	s.version      = version.load();
	s.screen       = screen;
	s.title        = title;
	s.qIndex       = current;
	s.qCount       = (int)questions.size();
	s.participants = (int)people.size();
	s.joinUrl      = joinUrl;
	s.adminUrl     = adminUrl;
	s.serverError  = serverError;
	s.stopwatch    = settings.stopwatch;
	if( current >= 0 && current < (int)questions.size() )
	{
		s.q           = questions[ current ];
		const QRun* r = FindRun( s.q.id );
		s.status      = r ? r->status : QS_IDLE;
		CountsLocked( s.q, s.counts, s.answered );
		s.timeLeft  = TimeLeftLocked( s.q );
		s.timeTotal = s.q.timeLimit;
		s.elapsed   = ElapsedLocked( s.q.id );
		if( r )
			for( auto& t : r->picked )
			{
				auto pi = byToken.find( t );
				if( pi == byToken.end() )
					continue;
				auto a = people[ pi->second ].answers.find( s.q.id );
				if( a != people[ pi->second ].answers.end() )
					s.picked.push_back( { people[ pi->second ].name, a->second.text } );
			}
	}
	auto scores = ScoresLocked();
	for( size_t i = 0; i < scores.size() && i < 20; ++i )
		s.leaderboard.push_back( { scores[ i ].p->name, scores[ i ].score, scores[ i ].correct } );
	for( size_t i = people.size(); i-- > 0 && s.recentNames.size() < 40; )
		s.recentNames.push_back( people[ i ].name );
	return s;
}

void QuizState::SetUrls( const std::string& join, const std::string& admin, const std::vector< std::string >& allIps, int p,
                         bool pin, const std::string& err )
{
	std::lock_guard< std::mutex > lock( m );
	if( join == joinUrl && admin == adminUrl && allIps == ips && p == port && pin == pinSet && err == serverError )
		return;
	joinUrl     = join;
	adminUrl    = admin;
	ips         = allIps;
	port        = p;
	pinSet      = pin;
	serverError = err;
	++version;
}

std::string QuizState::JoinUrl() const
{
	std::lock_guard< std::mutex > lock( m );
	return joinUrl;
}

}// namespace qz
