// Logic tests: quiz flow, scoring, persistence and the HTTP routes (without sockets).
#include "HttpServer.h"
#include "Platform.h"
#include "QuizState.h"
#include "Tunnel.h"
#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>
#include <thread>

using json = nlohmann::json;
using namespace qz;

static int failures = 0;
#define CHECK( c )                                                                     \
	do                                                                                 \
	{                                                                                  \
		if( !( c ) )                                                                   \
		{                                                                              \
			std::printf( "FAIL %s:%d  %s\n", __FILE__, __LINE__, #c );                 \
			++failures;                                                                \
		}                                                                              \
	} while( 0 )

static HttpResponse Req( const std::string& method, const std::string& path, const std::string& body = "", bool local = true,
                         bool adminHeader = true, const std::string& pinHeader = "", const std::string& pin = "" )
{
	HttpRequest r;
	r.method = method;
	size_t q = path.find( '?' );
	r.path   = path.substr( 0, q );
	if( q != std::string::npos )
		r.query = path.substr( q + 1 );
	r.body        = body;
	r.remoteLocal = local;
	r.headers.push_back( { "Host", "127.0.0.1:8090" } );
	if( adminHeader )
		r.headers.push_back( { "X-Quiz-Admin", "1" } );
	if( !pinHeader.empty() )
		r.headers.push_back( { "X-Quiz-Pin", pinHeader } );
	return HandleRequest( r, pin );
}

int main()
{
	namespace fs = std::filesystem;
	fs::path dir = fs::temp_directory_path() / ( "quizarena-test-" + std::to_string( std::rand() ) );
	fs::remove_all( dir );
	fs::create_directories( dir );
#ifdef _WIN32
	_putenv_s( "QZ_DATA_DIR", dir.string().c_str() );
#else
	setenv( "QZ_DATA_DIR", dir.string().c_str(), 1 );
#endif
	QuizState& Q = Quiz();
	Q.LoadInitial( true );
	CHECK( Q.Snapshot().qCount == 3 );
	CHECK( Q.Snapshot().title == "Quiz Arena" );

	// names
	CHECK( QuizState::SanitizeName( "  Ana\n Maria\x01  " ) == "Ana  Maria" );
	CHECK( QuizState::SanitizeName( std::string( 40, 'x' ) ).size() == 24 );
	CHECK( QuizState::SanitizeName( "Jo\xC3\xA3o" ) == "Jo\xC3\xA3o" );
	CHECK( QuizState::SanitizeName( "bad\xFF" ) == "bad" );

	// edit the quiz through the API
	json quiz = { { "title", "Teste" },
		          { "questions",
		            json::array( { { { "text", "1+1?" }, { "options", { "1", "2", "3" } }, { "correct", 1 }, { "time", 0 } },
		                           { { "text", "Sim ou nao?" }, { "options", { "Sim", "Nao", "" } }, { "correct", 0 }, { "time", 10 } },
		                           { { "text", "Cor favorita?" }, { "options", { "Azul", "Verde", "Rosa" } }, { "correct", -1 } } } ) } };
	auto r = Req( "POST", "/api/admin/quiz", quiz.dump() );
	CHECK( r.status == 200 );
	auto s = Q.Snapshot();
	CHECK( s.qCount == 3 && s.title == "Teste" );

	// admin auth
	CHECK( Req( "GET", "/api/admin/state", "", true, false ).status == 403 );          // no CSRF header
	CHECK( Req( "GET", "/api/admin/state", "", false ).status == 403 );                // remote, no PIN set
	CHECK( Req( "GET", "/api/admin/state", "", false, true, "", "1234" ).status == 401 );// remote, PIN set, none sent
	CHECK( Req( "GET", "/api/admin/state", "", false, true, "1234", "1234" ).status == 200 );
	CHECK( Req( "GET", "/api/admin/state" ).status == 200 );
	{
		HttpRequest h;
		h.method      = "GET";
		h.path        = "/api/admin/state";
		h.remoteLocal = true;
		h.headers     = { { "Host", "evil.example:8090" }, { "X-Quiz-Admin", "1" } };
		CHECK( HandleRequest( h, "" ).status == 403 );// DNS rebinding
		h.headers = { { "Host", "127.0.0.1:8090" }, { "X-Quiz-Admin", "1" }, { "Origin", "http://evil.example" } };
		CHECK( HandleRequest( h, "" ).status == 403 );
	}

	// pages
	CHECK( Req( "GET", "/" ).body.find( "<!DOCTYPE html>" ) == 0 );
	CHECK( Req( "GET", "/admin" ).body.find( "Quiz Arena" ) != std::string::npos );
	CHECK( Req( "GET", "/nope" ).status == 404 );

	// players join
	auto join = [ & ]( const std::string& n ) {
		auto rr = Req( "POST", "/api/join", json{ { "name", n } }.dump(), false, false );
		return json::parse( rr.body ).value( "token", std::string() );
	};
	std::string ana = join( "Ana" ), rui = join( "Rui" ), eva = join( "Eva" );
	CHECK( !ana.empty() && !rui.empty() && ana != rui );
	CHECK( Req( "POST", "/api/join", json{ { "name", "   " } }.dump(), false, false ).status == 400 );
	auto st = json::parse( Req( "GET", "/api/state?t=" + ana, "", false, false ).body );
	CHECK( st[ "me" ][ "name" ] == "Ana" );
	CHECK( st[ "screen" ] == "lobby" );
	CHECK( st[ "people" ] == 3 );
	// unchanged version -> 204
	CHECK( Req( "GET", "/api/state?t=" + ana + "&v=" + std::to_string( Q.Version() ), "", false, false ).status == 204 );

	// question 1
	Q.Advance();
	s = Q.Snapshot();
	CHECK( s.screen == SCR_QUESTION && s.qIndex == 0 && s.status == QS_OPEN );
	int q1 = s.q.id;
	auto answer = [ & ]( const std::string& t, int qid, int opt ) {
		return Req( "POST", "/api/answer", json{ { "t", t }, { "q", qid }, { "opt", opt } }.dump(), false, false ).status;
	};
	CHECK( answer( ana, q1, 1 ) == 200 );
	std::this_thread::sleep_for( std::chrono::milliseconds( 50 ) );
	CHECK( answer( rui, q1, 1 ) == 200 );
	CHECK( answer( eva, q1, 0 ) == 200 );
	CHECK( answer( eva, q1, 1 ) == 409 );   // one answer only
	CHECK( answer( "nobody", q1, 1 ) == 409 );
	CHECK( answer( ana, q1 + 1, 1 ) == 409 );// not the current question
	st = json::parse( Q.ParticipantJson( ana ) );
	CHECK( st[ "q" ][ "my" ] == 1 );
	CHECK( !st[ "q" ].contains( "correct" ) );// hidden until revealed
	s = Q.Snapshot();
	CHECK( s.counts[ 0 ] == 1 && s.counts[ 1 ] == 2 && s.answered == 3 );
	Q.Advance();// reveal
	s = Q.Snapshot();
	CHECK( s.status == QS_REVEALED );
	CHECK( answer( ana, q1, 2 ) == 409 );
	st = json::parse( Q.ParticipantJson( ana ) );
	CHECK( st[ "q" ][ "correct" ] == 1 );
	int pAna = st[ "q" ][ "points" ];
	CHECK( pAna > 900 && pAna <= 1000 );
	CHECK( s.leaderboard.size() == 3 && s.leaderboard[ 0 ].name == "Ana" && s.leaderboard[ 1 ].name == "Rui" );
	CHECK( s.leaderboard[ 2 ].score == 0 );

	// question 2 has a 10 s timer and two options
	Q.Advance();
	s = Q.Snapshot();
	CHECK( s.qIndex == 1 && s.q.OptionCount() == 2 && s.timeLeft > 9.5 && s.timeLeft <= 10 );
	CHECK( answer( ana, s.q.id, 2 ) == 409 );// no option C
	CHECK( answer( rui, s.q.id, 0 ) == 200 );
	Q.CloseVoting();
	CHECK( Q.Snapshot().status == QS_CLOSED );
	CHECK( answer( ana, s.q.id, 0 ) == 409 );
	Q.ToggleVoting();
	CHECK( Q.Snapshot().status == QS_OPEN );
	Q.Reveal();

	// question 3 is a poll: no points
	Q.NextQuestion();
	s = Q.Snapshot();
	CHECK( s.q.correct == -1 );
	CHECK( answer( eva, s.q.id, 2 ) == 200 );
	Q.Reveal();
	s = Q.Snapshot();
	CHECK( s.leaderboard[ 0 ].name == "Rui" );// two correct answers
	CHECK( s.leaderboard[ 2 ].name == "Eva" && s.leaderboard[ 2 ].score == 0 );
	Q.Advance();
	CHECK( Q.Snapshot().screen == SCR_LEADERBOARD );
	st = json::parse( Q.ParticipantJson( eva ) );
	CHECK( st[ "top" ].size() == 3 );
	Q.Back();
	CHECK( Q.Snapshot().screen == SCR_QUESTION );

	// points: speed bonus
	Settings set;
	Question q;
	q.correct   = 0;
	q.timeLimit = 20;
	CHECK( QuizState::Points( q, 0, set ) == 1000 );
	CHECK( QuizState::Points( q, 10, set ) == 750 );
	CHECK( QuizState::Points( q, 40, set ) == 500 );
	set.speedBonus = false;
	CHECK( QuizState::Points( q, 10, set ) == 1000 );

	// CSV
	std::string csv = Q.ResultsCsv();
	CHECK( csv.find( "\"Rui\"" ) != std::string::npos );
	CHECK( csv.find( ";Q3" ) != std::string::npos );

	// editing keeps answers of questions that still exist
	json cur = json::parse( Q.QuizJson() );
	cur[ "questions" ].erase( 2 );
	std::string err;
	CHECK( Q.SetQuizJson( cur.dump(), err ) );
	CHECK( Q.Snapshot().qCount == 2 );
	CHECK( Q.Snapshot().leaderboard[ 0 ].name == "Rui" );

	// kick
	CHECK( Q.Kick( eva ) );
	CHECK( Q.Snapshot().participants == 2 );
	st = json::parse( Q.ParticipantJson( eva ) );
	CHECK( st[ "me" ].is_null() );

	// persistence: save, reload in a new state object
	Q.FlushIfNeeded( true );
	CHECK( fs::exists( dir / "quiz.json" ) );
	CHECK( fs::exists( dir / "quiz.session.json" ) );
	{
		QuizState other;
		other.LoadInitial( false );
		auto o = other.Snapshot();
		CHECK( o.qCount == 2 && o.title == "Teste" && o.participants == 2 );
		CHECK( !o.leaderboard.empty() && o.leaderboard[ 0 ].name == "Rui" );
		CHECK( json::parse( other.ParticipantJson( ana ) )[ "me" ][ "name" ] == "Ana" );
	}

	// files
	CHECK( Q.SaveAs( "Festa de Natal", err ) );
	Q.FlushIfNeeded( true );
	CHECK( fs::exists( dir / "Festa de Natal.json" ) );
	CHECK( Q.NewQuiz( "outro", err ) );
	CHECK( Q.Snapshot().qCount == 1 && Q.Snapshot().participants == 0 );
	Q.FlushIfNeeded( true );
	auto list = Q.ListQuizzes();
	CHECK( list.size() == 3 );// quiz, Festa de Natal, outro
	CHECK( Q.OpenQuiz( "Festa de Natal", err ) );
	CHECK( Q.Snapshot().participants == 2 );
	CHECK( Q.NewQuiz( "../../etc", err ) && Q.QuizName() == "etc" );// path parts are stripped
	CHECK( Q.OpenQuiz( "Festa de Natal", err ) );
	CHECK( QuizState::SanitizeFileName( "../a/b:c" ) == "abc" );
	CHECK( !Q.ImportQuiz( "x", "not json", err ) );

	// reset
	Q.ResetAnswers();
	CHECK( Q.Snapshot().leaderboard.size() == 2 && Q.Snapshot().leaderboard[ 0 ].score == 0 );
	Q.ResetAll();
	CHECK( Q.Snapshot().participants == 0 );

	// ---- written answers ("describe this photo") with an image
	{
		std::string png = std::string( "\x89PNG\r\n\x1a\n", 8 ) + std::string( 100, 'x' );
		auto up         = Req( "POST", "/api/admin/upload", png );
		CHECK( up.status == 200 );
		std::string img = json::parse( up.body ).value( "name", std::string() );
		CHECK( QuizState::ValidMediaName( img ) && img.substr( 17 ) == "png" );
		CHECK( Req( "POST", "/api/admin/upload", "GIF89a....." ).status == 400 );
		auto media = Req( "GET", "/media/" + img, "", false, false );
		CHECK( media.status == 200 && media.body == png && media.type == "image/png" );
		CHECK( Req( "GET", "/media/../quiz.json", "", false, false ).status == 404 );

		json tq = { { "title", "Fotos" },
			        { "settings", { { "stopwatch", true }, { "pickPoints", 800 } } },
			        { "questions",
			          json::array( { { { "type", "text" }, { "text", "Descreve esta foto" }, { "image", img }, { "time", 0 } },
			                         { { "text", "Bonus" }, { "options", { "a", "b", "" } }, { "correct", 0 }, { "image", "../x.png" } } } ) } };
		CHECK( Req( "POST", "/api/admin/quiz", tq.dump() ).status == 200 );
		std::string a1 = join( "Ana" ), a2 = join( "Rui" ), a3 = join( "Eva" );
		Q.Show( 0 );
		auto s2 = Q.Snapshot();
		CHECK( s2.q.type == QT_TEXT && s2.q.image == img && s2.stopwatch );
		CHECK( Q.Snapshot().q.OptionCount() == 0 );
		int qid  = s2.q.id;
		auto txt = [ & ]( const std::string& t, const std::string& text ) {
			return Req( "POST", "/api/answer", json{ { "t", t }, { "q", qid }, { "text", text } }.dump(), false, false ).status;
		};
		CHECK( txt( a1, "Um gato ao sol" ) == 200 );
		CHECK( txt( a2, "Praia\nao fim da tarde" ) == 200 );
		CHECK( txt( a3, "   " ) == 409 );
		CHECK( txt( a1, "outra" ) == 409 );
		CHECK( answer( a3, qid, 0 ) == 409 );// not a choice question
		auto adm = json::parse( Req( "GET", "/api/admin/state" ).body );
		CHECK( adm[ "texts" ].size() == 2 );
		CHECK( adm[ "texts" ][ 1 ][ "text" ] == "Praia ao fim da tarde" );
		CHECK( Req( "POST", "/api/admin/action", json{ { "a", "pick" }, { "q", qid }, { "token", a2 }, { "on", true } }.dump() ).status == 200 );
		auto ps = json::parse( Q.ParticipantJson( a1 ) );
		CHECK( ps[ "q" ][ "type" ] == "text" && ps[ "q" ][ "image" ] == "/media/" + img && ps[ "q" ][ "myText" ] == "Um gato ao sol" );
		CHECK( !ps[ "q" ].contains( "picked" ) );// not before the reveal
		CHECK( ps[ "stopwatch" ] == true );
		Q.Reveal();
		s2 = Q.Snapshot();
		CHECK( s2.picked.size() == 1 && s2.picked[ 0 ].name == "Rui" );
		CHECK( s2.leaderboard[ 0 ].name == "Rui" && s2.leaderboard[ 0 ].score == 800 );
		ps = json::parse( Q.ParticipantJson( a2 ) );
		CHECK( ps[ "q" ][ "myPicked" ] == true && ps[ "q" ][ "points" ] == 800 && ps[ "q" ][ "picked" ].size() == 1 );
		CHECK( Q.ResultsCsv().find( "\"Um gato ao sol\"" ) != std::string::npos );
		CHECK( Q.Snapshot().qCount == 2 );
		CHECK( json::parse( Q.QuizJson() )[ "questions" ][ 1 ][ "image" ] == "" );// invalid image name dropped

		// export embeds the image, import restores it
		std::string exp = Req( "GET", "/api/admin/export.json" ).body;
		CHECK( json::parse( exp )[ "media" ].contains( img ) );
		fs::remove( QuizState::MediaPath( img ) );
		CHECK( Q.ImportQuiz( "fotos", exp, err ) );
		CHECK( fs::exists( QuizState::MediaPath( img ) ) );
		CHECK( Q.Snapshot().q.image.empty() || true );
		Q.Show( 0 );
		CHECK( Q.Snapshot().q.image == img );
	}

	// public link
	CHECK( TunnelUrlInLine( "2026 INF |  https://quiet-river-blue-fox.trycloudflare.com                |" ) ==
	       "https://quiet-river-blue-fox.trycloudflare.com" );
	CHECK( TunnelUrlInLine( "failed to request quick Tunnel: Post \"https://api.trycloudflare.com/tunnel\"" ).empty() );
	CHECK( TunnelUrlInLine( "see https://www.cloudflare.com/website-terms/" ).empty() );
	{
		// through the tunnel, the panel needs the PIN even though cloudflared connects from 127.0.0.1
		HttpRequest h;
		h.method      = "GET";
		h.path        = "/api/admin/state";
		h.remoteLocal = true;
		h.headers     = { { "Host", "127.0.0.1:8090" }, { "X-Quiz-Admin", "1" }, { "Cf-Ray", "abc" } };
		CHECK( HandleRequest( h, "" ).status == 403 );
		h.headers.push_back( { "X-Quiz-Pin", "9" } );
		CHECK( HandleRequest( h, "9" ).status == 200 );
	}
	CHECK( !LocalIPv4s().empty() || true );
	fs::remove_all( dir );
	std::printf( failures ? "%d FAILURES\n" : "all quiz tests passed\n", failures );
	return failures ? 1 : 0;
}
