#include "Tunnel.h"
#include "Platform.h"
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef _WIN32
#	include <windows.h>
#	include <urlmon.h>
#else
#	include <csignal>
#	include <fcntl.h>
#	include <spawn.h>
#	include <sys/stat.h>
#	include <sys/wait.h>
#	include <unistd.h>
extern char** environ;
#endif

namespace fs = std::filesystem;

namespace qz
{
namespace
{
struct Tunnel
{
	std::mutex m;
	TunnelInfo info;
	std::thread worker;
	std::atomic< bool > stop{ false };
	bool running = false;
	int port     = 0;
	int wanted   = -1;// -1 = not read from disk yet
#ifdef _WIN32
	HANDLE proc = nullptr;
	HANDLE job  = nullptr;
#else
	pid_t pid = 0;
#endif
};

Tunnel& T()
{
	static Tunnel t;
	return t;
}

void SetState( int state, const std::string& msg, const std::string& url = {} )
{
	std::lock_guard< std::mutex > lock( T().m );
	T().info.state   = state;
	T().info.message = msg;
	T().info.url     = url;
}

std::string U8( const fs::path& p )
{
	auto s = p.u8string();
	return std::string( s.begin(), s.end() );
}

fs::path BinDir()
{
	return fs::u8path( DataDir() ) / "bin";
}

std::string FindCloudflared()
{
	if( const char* e = std::getenv( "QZ_CLOUDFLARED" ) )
		return e;
	std::error_code ec;
#ifdef _WIN32
	fs::path own = BinDir() / "cloudflared.exe";
	const char* others[] = { "C:\\Program Files (x86)\\cloudflared\\cloudflared.exe", "C:\\Program Files\\cloudflared\\cloudflared.exe" };
#else
	fs::path own = BinDir() / "cloudflared";
	const char* others[] = { "/opt/homebrew/bin/cloudflared", "/usr/local/bin/cloudflared", "/usr/bin/cloudflared" };
#endif
	if( fs::exists( own, ec ) && fs::file_size( own, ec ) > 1000000 )
		return U8( own );
	for( const char* o : others )
		if( fs::exists( o, ec ) )
			return o;
	return {};
}

// Downloads cloudflared from its official GitHub releases into Documents/QuizArena/bin.
std::string Download( std::string& err )
{
	std::error_code ec;
	fs::create_directories( BinDir(), ec );
#ifdef _WIN32
	fs::path dst = BinDir() / "cloudflared.exe";
	fs::path tmp = BinDir() / "cloudflared.download";
	fs::remove( tmp, ec );
	HRESULT hr = URLDownloadToFileW( nullptr, L"https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-windows-amd64.exe",
	                                 tmp.c_str(), 0, nullptr );
	if( FAILED( hr ) || !fs::exists( tmp, ec ) || fs::file_size( tmp, ec ) < 1000000 )
	{
		err = "download failed";
		fs::remove( tmp, ec );
		return {};
	}
	fs::remove( dst, ec );
	fs::rename( tmp, dst, ec );
#else
	fs::path dst = BinDir() / "cloudflared";
#	if defined( __APPLE__ )
#		if defined( __aarch64__ ) || defined( __arm64__ )
	const char* url = "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-darwin-arm64.tgz";
#		else
	const char* url = "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-darwin-amd64.tgz";
#		endif
	fs::path tmp    = BinDir() / "cloudflared.tgz";
	std::string cmd = "curl -fsSL --max-time 300 -o \"" + U8( tmp ) + "\" \"" + url + "\" && tar -xzf \"" + U8( tmp ) + "\" -C \"" +
	                  U8( BinDir() ) + "\"";
#	else
	const char* url = "https://github.com/cloudflare/cloudflared/releases/latest/download/cloudflared-linux-amd64";
	fs::path tmp    = dst;
	std::string cmd = std::string( "curl -fsSL --max-time 300 -o \"" ) + U8( dst ) + "\" \"" + url + "\"";
#	endif
	int rc = std::system( cmd.c_str() );
	if( tmp != dst )
		fs::remove( tmp, ec );
	if( rc != 0 || !fs::exists( dst, ec ) || fs::file_size( dst, ec ) < 1000000 )
	{
		err = "download failed";
		return {};
	}
	chmod( dst.c_str(), 0755 );
#endif
	Log( "cloudflared downloaded to %s", U8( dst ).c_str() );
	return U8( dst );
}

void Kill()
{
	Tunnel& t = T();
#ifdef _WIN32
	if( t.proc )
		TerminateProcess( t.proc, 0 );
#else
	if( t.pid > 0 )
		kill( t.pid, SIGTERM );
#endif
}

// Runs cloudflared and reads its output until it exits. Returns the last output line.
std::string RunOnce( const std::string& exe, int port )
{
	Tunnel& t       = T();
	std::string arg = "http://127.0.0.1:" + std::to_string( port );
	std::string last;
	auto onLine = [ & ]( const std::string& line ) {
		if( line.find_first_not_of( " \r\n" ) == std::string::npos )
			return;
		last           = line;
		std::string u  = TunnelUrlInLine( line );
		if( !u.empty() )
		{
			SetState( 3, "online", u );
			Log( "public link: %s", u.c_str() );
		}
	};
#ifdef _WIN32
	SECURITY_ATTRIBUTES sa{ sizeof( sa ), nullptr, TRUE };
	HANDLE rd = nullptr, wr = nullptr;
	if( !CreatePipe( &rd, &wr, &sa, 0 ) )
		return "pipe";
	SetHandleInformation( rd, HANDLE_FLAG_INHERIT, 0 );
	STARTUPINFOW si{};
	si.cb         = sizeof( si );
	si.dwFlags    = STARTF_USESTDHANDLES;
	si.hStdOutput = wr;
	si.hStdError  = wr;
	si.hStdInput  = GetStdHandle( STD_INPUT_HANDLE );
	PROCESS_INFORMATION pi{};
	std::wstring cmd = L"\"" + fs::u8path( exe ).wstring() + L"\" tunnel --no-autoupdate --url " + fs::u8path( arg ).wstring();
	std::vector< wchar_t > buf( cmd.begin(), cmd.end() );
	buf.push_back( 0 );
	if( !CreateProcessW( nullptr, buf.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, nullptr, nullptr, &si, &pi ) )
	{
		CloseHandle( rd );
		CloseHandle( wr );
		return "could not start cloudflared";
	}
	if( !t.job )
	{
		// the tunnel dies with Resolume, even after a crash
		t.job = CreateJobObjectW( nullptr, nullptr );
		JOBOBJECT_EXTENDED_LIMIT_INFORMATION li{};
		li.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
		SetInformationJobObject( t.job, JobObjectExtendedLimitInformation, &li, sizeof( li ) );
	}
	AssignProcessToJobObject( t.job, pi.hProcess );
	ResumeThread( pi.hThread );
	CloseHandle( pi.hThread );
	CloseHandle( wr );
	{
		std::lock_guard< std::mutex > lock( t.m );
		t.proc = pi.hProcess;
	}
	std::string acc;
	char chunk[ 1024 ];
	DWORD n = 0;
	while( ::ReadFile( rd, chunk, sizeof( chunk ), &n, nullptr ) && n > 0 )
	{
		acc.append( chunk, n );
		size_t p;
		while( ( p = acc.find( '\n' ) ) != std::string::npos )
		{
			onLine( acc.substr( 0, p ) );
			acc.erase( 0, p + 1 );
		}
	}
	WaitForSingleObject( pi.hProcess, 3000 );
	CloseHandle( rd );
	{
		std::lock_guard< std::mutex > lock( t.m );
		CloseHandle( t.proc );
		t.proc = nullptr;
	}
#else
	int fds[ 2 ];
	if( pipe( fds ) != 0 )
		return "pipe";
	posix_spawn_file_actions_t fa;
	posix_spawn_file_actions_init( &fa );
	posix_spawn_file_actions_adddup2( &fa, fds[ 1 ], 1 );
	posix_spawn_file_actions_adddup2( &fa, fds[ 1 ], 2 );
	posix_spawn_file_actions_addclose( &fa, fds[ 0 ] );
	std::string a0 = exe;
	const char* argv[] = { a0.c_str(), "tunnel", "--no-autoupdate", "--url", arg.c_str(), nullptr };
	pid_t pid          = 0;
	int rc             = posix_spawn( &pid, exe.c_str(), &fa, nullptr, (char* const*)argv, environ );
	posix_spawn_file_actions_destroy( &fa );
	close( fds[ 1 ] );
	if( rc != 0 )
	{
		close( fds[ 0 ] );
		return "could not start cloudflared";
	}
	{
		std::lock_guard< std::mutex > lock( t.m );
		t.pid = pid;
	}
	std::string acc;
	char chunk[ 1024 ];
	ssize_t n;
	while( ( n = read( fds[ 0 ], chunk, sizeof( chunk ) ) ) > 0 )
	{
		acc.append( chunk, (size_t)n );
		size_t p;
		while( ( p = acc.find( '\n' ) ) != std::string::npos )
		{
			onLine( acc.substr( 0, p ) );
			acc.erase( 0, p + 1 );
		}
	}
	close( fds[ 0 ] );
	int status = 0;
	waitpid( pid, &status, 0 );
	{
		std::lock_guard< std::mutex > lock( t.m );
		t.pid = 0;
	}
#endif
	return last;
}

void Worker( int port )
{
	Tunnel& t = T();
	SetState( 1, "preparing" );
	std::string exe = FindCloudflared();
	if( exe.empty() )
	{
		SetState( 1, "downloading" );
		std::string err;
		exe = Download( err );
		if( exe.empty() )
		{
			SetState( 4, "download failed (no internet?)" );
			Log( "cloudflared download failed" );
			return;
		}
	}
	int delay = 3;
	while( !t.stop )
	{
		SetState( 2, "connecting" );
		std::string last = RunOnce( exe, port );
		if( t.stop )
			break;
		Log( "cloudflared stopped: %s", last.c_str() );
		std::string msg = last.size() > 160 ? last.substr( last.size() - 160 ) : last;
		SetState( 4, msg.empty() ? "cloudflared stopped" : msg );
		for( int i = 0; i < delay * 10 && !t.stop; ++i )
			std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
		delay = std::min( delay * 2, 30 );
	}
}

void StopWorker()
{
	Tunnel& t = T();
	if( !t.running )
		return;
	t.stop = true;
	Kill();
	if( t.worker.joinable() )
		t.worker.join();
	t.running = false;
	SetState( 0, "" );
}

}// namespace

std::string TunnelUrlInLine( const std::string& line )
{
	const std::string dom = ".trycloudflare.com";
	size_t p              = 0;
	while( ( p = line.find( "https://", p ) ) != std::string::npos )
	{
		size_t s = p + 8, e = s;
		while( e < line.size() && ( std::isalnum( (unsigned char)line[ e ] ) || line[ e ] == '-' || line[ e ] == '.' ) )
			++e;
		std::string host = line.substr( s, e - s );
		if( host.size() > dom.size() && host.compare( host.size() - dom.size(), dom.size(), dom ) == 0 && host.rfind( "api.", 0 ) != 0 &&
		    host.find( '.' ) == host.size() - dom.size() )
			return "https://" + host;
		p = e;
	}
	return {};
}

bool TunnelWanted()
{
	Tunnel& t = T();
	std::lock_guard< std::mutex > lock( t.m );
	if( t.wanted < 0 )
	{
		std::ifstream f( fs::u8path( DataDir() ) / "tunnel.txt" );
		std::string v;
		std::getline( f, v );
		t.wanted = v == "1" ? 1 : 0;
	}
	return t.wanted == 1;
}

void TunnelSetWanted( bool on )
{
	Tunnel& t = T();
	std::lock_guard< std::mutex > lock( t.m );
	t.wanted = on ? 1 : 0;
	std::ofstream f( fs::u8path( DataDir() ) / "tunnel.txt", std::ios::trunc );
	f << ( on ? "1" : "0" );
}

void TunnelUpdate( bool want, int port )
{
	Tunnel& t = T();
	{
		std::lock_guard< std::mutex > lock( t.m );
		t.info.enabled = want;
	}
	if( t.running && ( !want || port != t.port ) )
		StopWorker();
	if( want && !t.running && port > 0 )
	{
		// a worker that gave up (download failed) is retried when the switch is turned off and on again
		t.stop    = false;
		t.port    = port;
		t.running = true;
		t.worker  = std::thread( Worker, port );
	}
}

TunnelInfo TunnelStatus()
{
	std::lock_guard< std::mutex > lock( T().m );
	return T().info;
}

}// namespace qz
