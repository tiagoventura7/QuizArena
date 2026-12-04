#include "HttpServer.h"
#include "Platform.h"
#include "QrMatrix.h"
#include "QuizState.h"
#include "Tunnel.h"
#include "WebAssets.h"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <thread>

#ifdef _WIN32
#	include <winsock2.h>
#	include <ws2tcpip.h>
#	include <iphlpapi.h>
typedef SOCKET sock_t;
static const sock_t kBadSock = INVALID_SOCKET;
#	define CloseSock closesocket
#else
#	include <arpa/inet.h>
#	include <fcntl.h>
#	include <ifaddrs.h>
#	include <net/if.h>
#	include <netinet/in.h>
#	include <netinet/tcp.h>
#	include <sys/select.h>
#	include <sys/socket.h>
#	include <unistd.h>
typedef int sock_t;
static const sock_t kBadSock = -1;
#	define CloseSock close
#endif

#ifndef MSG_NOSIGNAL
#	define MSG_NOSIGNAL 0
#endif

using json = nlohmann::json;

namespace qz
{
static double Now()
{
	using namespace std::chrono;
	static const auto t0 = steady_clock::now();
	return duration< double >( steady_clock::now() - t0 ).count();
}

static std::string Lower( std::string s )
{
	for( auto& c : s )
		c = (char)std::tolower( (unsigned char)c );
	return s;
}

std::string UrlDecode( const std::string& s )
{
	std::string o;
	for( size_t i = 0; i < s.size(); ++i )
	{
		if( s[ i ] == '+' )
			o += ' ';
		else if( s[ i ] == '%' && i + 2 < s.size() && std::isxdigit( (unsigned char)s[ i + 1 ] ) &&
		         std::isxdigit( (unsigned char)s[ i + 2 ] ) )
		{
			o += (char)std::stoi( s.substr( i + 1, 2 ), nullptr, 16 );
			i += 2;
		}
		else
			o += s[ i ];
	}
	return o;
}

std::string HttpRequest::Header( const std::string& n ) const
{
	std::string ln = Lower( n );
	for( auto& h : headers )
		if( Lower( h.first ) == ln )
			return h.second;
	return {};
}

std::string HttpRequest::Param( const std::string& n ) const
{
	size_t p = 0;
	while( p <= query.size() )
	{
		size_t amp     = query.find( '&', p );
		std::string kv = query.substr( p, amp == std::string::npos ? std::string::npos : amp - p );
		size_t eq      = kv.find( '=' );
		if( UrlDecode( kv.substr( 0, eq ) ) == n )
			return eq == std::string::npos ? std::string() : UrlDecode( kv.substr( eq + 1 ) );
		if( amp == std::string::npos )
			break;
		p = amp + 1;
	}
	return {};
}

// ---------------------------------------------------------------------------
// Local addresses
// ---------------------------------------------------------------------------

static int IpRank( const std::string& ip )
{
	unsigned a = 0, b = 0, c = 0, d = 0;
	if( std::sscanf( ip.c_str(), "%u.%u.%u.%u", &a, &b, &c, &d ) != 4 )
		return 99;
	if( a == 127 || ( a == 169 && b == 254 ) || a == 0 )
		return 99;
	if( a == 192 && b == 168 )
		return c == 56 ? 6 : 1;// 192.168.56.x = VirtualBox host-only
	if( a == 10 )
		return 2;
	if( a == 172 && b >= 16 && b <= 31 )
		return 4;// often Docker / WSL / Hyper-V
	if( a == 100 && b >= 64 && b <= 127 )
		return 5;// CGNAT / Tailscale
	return 3;
}

static std::string DefaultRouteIp()
{
	sock_t s = socket( AF_INET, SOCK_DGRAM, 0 );
	if( s == kBadSock )
		return {};
	sockaddr_in a{};
	a.sin_family = AF_INET;
	a.sin_port   = htons( 53 );
	inet_pton( AF_INET, "8.8.8.8", &a.sin_addr );
	std::string out;
	if( connect( s, (sockaddr*)&a, sizeof( a ) ) == 0 )
	{
		sockaddr_in me{};
		socklen_t len = sizeof( me );
		if( getsockname( s, (sockaddr*)&me, &len ) == 0 )
		{
			char buf[ 64 ] = {};
			inet_ntop( AF_INET, &me.sin_addr, buf, sizeof( buf ) );
			out = buf;
		}
	}
	CloseSock( s );
	return out;
}

std::vector< std::string > LocalIPv4s()
{
	std::vector< std::string > all;
#ifdef _WIN32
	ULONG size = 32 * 1024;
	std::vector< unsigned char > buf( size );
	auto* aa = (IP_ADAPTER_ADDRESSES*)buf.data();
	ULONG r  = GetAdaptersAddresses( AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa,
	                                 &size );
	if( r == ERROR_BUFFER_OVERFLOW )
	{
		buf.resize( size );
		aa = (IP_ADAPTER_ADDRESSES*)buf.data();
		r  = GetAdaptersAddresses( AF_INET, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, nullptr, aa,
		                           &size );
	}
	if( r == NO_ERROR )
		for( auto* a = aa; a; a = a->Next )
		{
			if( a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK )
				continue;
			for( auto* u = a->FirstUnicastAddress; u; u = u->Next )
			{
				if( u->Address.lpSockaddr->sa_family != AF_INET )
					continue;
				char b[ 64 ] = {};
				inet_ntop( AF_INET, &( (sockaddr_in*)u->Address.lpSockaddr )->sin_addr, b, sizeof( b ) );
				all.push_back( b );
			}
		}
#else
	ifaddrs* ifs = nullptr;
	if( getifaddrs( &ifs ) == 0 )
	{
		for( ifaddrs* i = ifs; i; i = i->ifa_next )
		{
			if( !i->ifa_addr || i->ifa_addr->sa_family != AF_INET || !( i->ifa_flags & IFF_UP ) || ( i->ifa_flags & IFF_LOOPBACK ) )
				continue;
			char b[ 64 ] = {};
			inet_ntop( AF_INET, &( (sockaddr_in*)i->ifa_addr )->sin_addr, b, sizeof( b ) );
			all.push_back( b );
		}
		freeifaddrs( ifs );
	}
#endif
	all.erase( std::remove_if( all.begin(), all.end(), []( const std::string& s ) { return IpRank( s ) >= 99; } ), all.end() );
	std::stable_sort( all.begin(), all.end(), []( const std::string& a, const std::string& b ) { return IpRank( a ) < IpRank( b ); } );
	all.erase( std::unique( all.begin(), all.end() ), all.end() );
	std::string def = DefaultRouteIp();
	auto it         = std::find( all.begin(), all.end(), def );
	if( it != all.end() )
		std::rotate( all.begin(), it, it + 1 );
	return all;
}

// ---------------------------------------------------------------------------
// Service state
// ---------------------------------------------------------------------------

namespace
{
struct Service
{
	std::mutex m;
	int refs = 0;
	ServiceConfig cfg;
	std::string preferredIp;
	std::thread thread;
	std::atomic< bool > stop{ false };

	// server
	sock_t listenSock = kBadSock;
	int boundPort     = 0;
	std::string error;
	std::thread acceptThread;
	std::vector< std::thread > workers;
	std::atomic< bool > serverRun{ false };
	std::mutex qm;
	std::condition_variable qcv;
	std::deque< std::pair< sock_t, bool > > queue;

	// local addresses (for "is this request from this computer")
	std::mutex ipm;
	std::vector< std::string > ips;

	// PIN attempts
	std::mutex pinm;
	int pinFails      = 0;
	double pinWindow  = 0;
	double pinBlocked = -1;
};

Service& Svc()
{
	static Service s;
	return s;
}

bool IsLocalPeer( const sockaddr_storage& ss )
{
	char b[ 64 ] = {};
	if( ss.ss_family == AF_INET )
		inet_ntop( AF_INET, &( (const sockaddr_in*)&ss )->sin_addr, b, sizeof( b ) );
	else
		return false;
	std::string ip = b;
	if( ip.rfind( "127.", 0 ) == 0 )
		return true;
	std::lock_guard< std::mutex > lock( Svc().ipm );
	return std::find( Svc().ips.begin(), Svc().ips.end(), ip ) != Svc().ips.end();
}

void SendAll( sock_t s, const std::string& data )
{
	size_t off = 0;
	while( off < data.size() )
	{
		int n = (int)send( s, data.data() + off, (int)std::min< size_t >( data.size() - off, 1 << 20 ), MSG_NOSIGNAL );
		if( n <= 0 )
			return;
		off += (size_t)n;
	}
}

const char* StatusText( int s )
{
	switch( s )
	{
		case 200: return "OK";
		case 204: return "No Content";
		case 400: return "Bad Request";
		case 401: return "Unauthorized";
		case 403: return "Forbidden";
		case 404: return "Not Found";
		case 405: return "Method Not Allowed";
		case 413: return "Payload Too Large";
		case 429: return "Too Many Requests";
		default: return "Error";
	}
}

void HandleConnection( sock_t s, bool local )
{
#ifdef _WIN32
	DWORD tv = 5000;
	setsockopt( s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv, sizeof( tv ) );
	setsockopt( s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv, sizeof( tv ) );
#else
	timeval tv{ 5, 0 };
	setsockopt( s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof( tv ) );
	setsockopt( s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof( tv ) );
#	ifdef SO_NOSIGPIPE
	int one = 1;
	setsockopt( s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof( one ) );
#	endif
#endif
	std::string buf;
	char tmp[ 8192 ];
	size_t headerEnd = std::string::npos;
	while( headerEnd == std::string::npos )
	{
		int n = (int)recv( s, tmp, sizeof( tmp ), 0 );
		if( n <= 0 )
			return;
		buf.append( tmp, (size_t)n );
		headerEnd = buf.find( "\r\n\r\n" );
		if( headerEnd == std::string::npos && buf.size() > 32 * 1024 )
			return;
	}
	HttpRequest req;
	req.remoteLocal = local;
	{
		size_t le          = buf.find( "\r\n" );
		std::string line   = buf.substr( 0, le );
		size_t a           = line.find( ' ' ), b = line.find( ' ', a + 1 );
		if( a == std::string::npos || b == std::string::npos )
			return;
		req.method        = line.substr( 0, a );
		std::string target = line.substr( a + 1, b - a - 1 );
		size_t q          = target.find( '?' );
		req.path          = UrlDecode( target.substr( 0, q ) );
		if( q != std::string::npos )
			req.query = target.substr( q + 1 );
		size_t p = le + 2;
		while( p < headerEnd )
		{
			size_t e        = buf.find( "\r\n", p );
			std::string hl  = buf.substr( p, e - p );
			size_t c        = hl.find( ':' );
			if( c != std::string::npos )
			{
				std::string v = hl.substr( c + 1 );
				v.erase( 0, v.find_first_not_of( ' ' ) );
				req.headers.emplace_back( hl.substr( 0, c ), v );
			}
			p = e + 2;
		}
	}
	size_t len = (size_t)std::max( 0L, std::atol( req.Header( "Content-Length" ).c_str() ) );
	HttpResponse res;
	if( len > 24 * 1024 * 1024 )
	{
		res.status = 413;
		res.body   = "{\"error\":\"too large\"}";
	}
	else
	{
		req.body = buf.substr( headerEnd + 4 );
		while( req.body.size() < len )
		{
			int n = (int)recv( s, tmp, sizeof( tmp ), 0 );
			if( n <= 0 )
				return;
			req.body.append( tmp, (size_t)n );
		}
		req.body.resize( len );
		std::string pin;
		{
			std::lock_guard< std::mutex > lock( Svc().m );
			pin = Svc().cfg.pin;
		}
		try
		{
			res = HandleRequest( req, pin );
		}
		catch( const std::exception& e )
		{
			res        = HttpResponse();
			res.status = 400;
			res.body   = json{ { "error", e.what() } }.dump();
		}
	}
	std::string out = "HTTP/1.1 " + std::to_string( res.status ) + " " + StatusText( res.status ) + "\r\n";
	if( res.status != 204 )
		out += "Content-Type: " + res.type + "\r\nContent-Length: " + std::to_string( res.body.size() ) + "\r\n";
	bool cacheSet = false;
	for( auto& h : res.headers )
		cacheSet |= h.first == "Cache-Control";
	if( !cacheSet )
		out += "Cache-Control: no-store\r\n";
	out += "X-Content-Type-Options: nosniff\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n";
	for( auto& h : res.headers )
		out += h.first + ": " + h.second + "\r\n";
	out += "\r\n";
	if( res.status != 204 && req.method != "HEAD" )
		out += res.body;
	SendAll( s, out );
#ifdef _WIN32
	shutdown( s, SD_SEND );
#else
	shutdown( s, SHUT_WR );
#endif
	// drain briefly so the client gets the whole response before the close
	int n = 0;
	for( int i = 0; i < 4 && ( n = (int)recv( s, tmp, sizeof( tmp ), 0 ) ) > 0; ++i )
	{
	}
}

void StopServer( Service& S )
{
	if( !S.serverRun.exchange( false ) )
		return;
	if( S.acceptThread.joinable() )
		S.acceptThread.join();
	S.qcv.notify_all();
	for( auto& t : S.workers )
		if( t.joinable() )
			t.join();
	S.workers.clear();
	if( S.listenSock != kBadSock )
		CloseSock( S.listenSock );
	S.listenSock = kBadSock;
	for( auto& q : S.queue )
		CloseSock( q.first );
	S.queue.clear();
	S.boundPort = 0;
}

bool StartServer( Service& S, int port, std::string& err )
{
	sock_t ls = socket( AF_INET, SOCK_STREAM, 0 );
	if( ls == kBadSock )
	{
		err = "socket";
		return false;
	}
#ifndef _WIN32
	int one = 1;
	setsockopt( ls, SOL_SOCKET, SO_REUSEADDR, &one, sizeof( one ) );
#else
	BOOL excl = TRUE;
	setsockopt( ls, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char*)&excl, sizeof( excl ) );
#endif
	sockaddr_in a{};
	a.sin_family      = AF_INET;
	a.sin_port        = htons( (unsigned short)port );
	a.sin_addr.s_addr = htonl( INADDR_ANY );
	if( bind( ls, (sockaddr*)&a, sizeof( a ) ) != 0 || listen( ls, 128 ) != 0 )
	{
		CloseSock( ls );
		err = "port " + std::to_string( port ) + " busy";
		return false;
	}
	S.listenSock = ls;
	S.boundPort  = port;
	S.serverRun  = true;
	S.acceptThread = std::thread( [ &S ]() {
		while( S.serverRun )
		{
			fd_set set;
			FD_ZERO( &set );
			FD_SET( S.listenSock, &set );
			timeval tv{ 0, 200000 };
			int r = select( (int)S.listenSock + 1, &set, nullptr, nullptr, &tv );
			if( r <= 0 )
				continue;
			sockaddr_storage peer{};
			socklen_t len = sizeof( peer );
			sock_t c      = accept( S.listenSock, (sockaddr*)&peer, &len );
			if( c == kBadSock )
				continue;
			bool local = IsLocalPeer( peer );
			std::lock_guard< std::mutex > lock( S.qm );
			if( S.queue.size() > 1000 )
			{
				CloseSock( c );
				continue;
			}
			S.queue.emplace_back( c, local );
			S.qcv.notify_one();
		}
	} );
	for( int i = 0; i < 16; ++i )
		S.workers.emplace_back( [ &S ]() {
			while( true )
			{
				std::pair< sock_t, bool > job;
				{
					std::unique_lock< std::mutex > lock( S.qm );
					S.qcv.wait( lock, [ & ] { return !S.queue.empty() || !S.serverRun; } );
					if( !S.serverRun )
						return;
					job = S.queue.front();
					S.queue.pop_front();
				}
				HandleConnection( job.first, job.second );
				CloseSock( job.first );
			}
		} );
	Log( "web server listening on port %d", port );
	return true;
}

std::string NetworkFile()
{
	return ( std::filesystem::u8path( DataDir() ) / "network.txt" ).u8string();
}

void ServiceLoop()
{
	Service& S       = Svc();
	double lastTry   = -100;
	double lastUrls  = -100;
	int failedPort   = 0;
	while( !S.stop )
	{
		ServiceConfig cfg;
		std::string pref;
		{
			std::lock_guard< std::mutex > lock( S.m );
			cfg  = S.cfg;
			pref = S.preferredIp;
		}
		const double now = Now();
		if( S.serverRun && S.boundPort != cfg.port )
			StopServer( S );
		if( !S.serverRun && ( now - lastTry > 3.0 || failedPort != cfg.port ) )
		{
			lastTry = now;
			std::string err;
			if( cfg.port < 1 || cfg.port > 65535 )
				err = "invalid port";
			else if( StartServer( S, cfg.port, err ) )
				err.clear();
			if( !err.empty() && ( failedPort != cfg.port || S.error != err ) )
				Log( "web server: %s", err.c_str() );
			failedPort = err.empty() ? 0 : cfg.port;
			S.error    = err;
			lastUrls   = -100;
		}
		if( now - lastUrls > 3.0 )
		{
			lastUrls = now;
			auto ips = LocalIPv4s();
			{
				std::lock_guard< std::mutex > lock( S.ipm );
				S.ips = ips;
			}
			std::string ip = !pref.empty() && std::find( ips.begin(), ips.end(), pref ) != ips.end() ? pref
			                 : ips.empty()                                                       ? "127.0.0.1"
			                                                                                     : ips[ 0 ];
			std::string portPart = cfg.port == 80 ? "" : ":" + std::to_string( cfg.port );
			std::string join     = cfg.publicUrl.empty() ? "http://" + ip + portPart + "/" : cfg.publicUrl;
			TunnelInfo ti        = TunnelStatus();
			if( cfg.publicUrl.empty() && ti.state == 3 && !ti.url.empty() )
				join = ti.url + "/";
			Quiz().SetTunnel( ti );
			Quiz().SetUrls( join, "http://127.0.0.1" + portPart + "/admin", ips, cfg.port, !cfg.pin.empty(), S.error );
		}
		{
			// the public link follows the panel switch (remembered in tunnel.txt) and the port
			static int lastTunnelState = -1;
			TunnelUpdate( TunnelWanted(), cfg.port );
			int ts = TunnelStatus().state;
			if( ts != lastTunnelState )
				lastUrls = -100, lastTunnelState = ts;
		}
		Quiz().Tick();
		Quiz().FlushIfNeeded();
		std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
	}
	TunnelUpdate( false, 0 );
	StopServer( S );
	Quiz().FlushIfNeeded( true );
}

}// namespace

void ServiceAcquire( const ServiceConfig& cfg )
{
	Service& S = Svc();
	std::lock_guard< std::mutex > lock( S.m );
	S.cfg = cfg;
	if( S.refs++ > 0 )
		return;
#ifdef _WIN32
	static bool wsa = false;
	if( !wsa )
	{
		WSADATA d;
		wsa = WSAStartup( MAKEWORD( 2, 2 ), &d ) == 0;
	}
#endif
	static bool loaded = false;
	if( !loaded )
	{
		Quiz().LoadInitial( cfg.portuguese );
		std::ifstream f( std::filesystem::u8path( NetworkFile() ) );
		std::getline( f, S.preferredIp );
		loaded = true;
	}
	S.stop   = false;
	S.thread = std::thread( ServiceLoop );
}

void ServiceConfigure( const ServiceConfig& cfg )
{
	Service& S = Svc();
	std::lock_guard< std::mutex > lock( S.m );
	S.cfg = cfg;
}

void ServiceRelease()
{
	Service& S = Svc();
	std::thread t;
	{
		std::lock_guard< std::mutex > lock( S.m );
		if( S.refs <= 0 || --S.refs > 0 )
			return;
		S.stop = true;
		t      = std::move( S.thread );
	}
	if( t.joinable() )
		t.join();
}

// ---------------------------------------------------------------------------
// Routes
// ---------------------------------------------------------------------------

static HttpResponse Json( const json& j, int status = 200 )
{
	HttpResponse r;
	r.status = status;
	r.body   = j.dump();
	return r;
}

static HttpResponse Error( const std::string& e, int status = 400 )
{
	return Json( { { "ok", false }, { "error", e } }, status );
}

static HttpResponse Asset( const unsigned char* data, size_t size, const char* type )
{
	HttpResponse r;
	r.type = type;
	r.body.assign( (const char*)data, size );
	r.headers.emplace_back( "Content-Security-Policy",
	                        "default-src 'self'; style-src 'self' 'unsafe-inline'; script-src 'self' 'unsafe-inline'; img-src 'self' "
	                        "data: blob:; connect-src 'self'; frame-ancestors 'none'" );
	return r;
}

static std::string QrSvg( const std::string& text )
{
	QrMatrix m = EncodeQr( text, 2 /*M*/, 0, 1 );
	if( !m.ok )
		return "<svg xmlns='http://www.w3.org/2000/svg'/>";
	const int q = 2, n = m.size + 2 * q;
	std::string path;
	for( int y = 0; y < m.size; ++y )
		for( int x = 0; x < m.size; ++x )
			if( m.At( x, y ) )
				path += "M" + std::to_string( x + q ) + " " + std::to_string( y + q ) + "h1v1h-1z";
	return "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 " + std::to_string( n ) + " " + std::to_string( n ) +
	       "' shape-rendering='crispEdges'><rect width='100%' height='100%' fill='#fff'/><path fill='#000' d='" + path + "'/></svg>";
}

static bool HostIsSafe( const std::string& host )
{
	// against DNS rebinding: the panel without a PIN only answers to IP addresses / localhost
	std::string h = Lower( host );
	if( !h.empty() && h[ 0 ] == '[' )
		return h.rfind( "[::1]", 0 ) == 0;
	h = h.substr( 0, h.find( ':' ) );
	if( h == "localhost" )
		return true;
	unsigned a, b, c, d;
	char extra;
	return std::sscanf( h.c_str(), "%u.%u.%u.%u%c", &a, &b, &c, &d, &extra ) == 4;
}

static bool AdminAllowed( const HttpRequest& req, const std::string& pin, int& status, std::string& why )
{
	// CSRF: the panel sends a custom header, which a foreign web page cannot add without CORS approval.
	if( req.Header( "X-Quiz-Admin" ) != "1" )
	{
		status = 403, why = "forbidden";
		return false;
	}
	std::string origin = req.Header( "Origin" );
	if( !origin.empty() )
	{
		std::string host = req.Header( "Host" );
		if( origin != "http://" + host && origin != "https://" + host )
		{
			status = 403, why = "origin";
			return false;
		}
	}
	// requests that come through the public link (Cloudflare tunnel) are never "this computer"
	const bool viaTunnel = !req.Header( "Cf-Ray" ).empty() || !req.Header( "Cf-Connecting-Ip" ).empty() ||
	                       !req.Header( "X-Forwarded-For" ).empty();
	if( req.remoteLocal && !viaTunnel && HostIsSafe( req.Header( "Host" ) ) )
		return true;
	if( pin.empty() )
	{
		status = 403, why = "local-only";
		return false;
	}
	Service& S = Svc();
	std::lock_guard< std::mutex > lock( S.pinm );
	double now = Now();
	if( now < S.pinBlocked )
	{
		status = 429, why = "blocked";
		return false;
	}
	if( req.Header( "X-Quiz-Pin" ) == pin )
		return true;
	if( now - S.pinWindow > 60 )
		S.pinWindow = now, S.pinFails = 0;
	if( ++S.pinFails >= 10 )
		S.pinBlocked = now + 60;
	status = 401, why = "pin";
	return false;
}

HttpResponse HandleRequest( const HttpRequest& req, const std::string& pin )
{
	const std::string& p = req.path;
	const bool get       = req.method == "GET" || req.method == "HEAD";
	const bool post      = req.method == "POST";

	if( get && ( p == "/" || p == "/index.html" || p == "/join" ) )
		return Asset( kPlayHtml, kPlayHtmlSize, "text/html; charset=utf-8" );
	if( get && ( p == "/admin" || p == "/admin/" ) )
		return Asset( kAdminHtml, kAdminHtmlSize, "text/html; charset=utf-8" );
	if( get && p == "/qr.svg" )
	{
		HttpResponse r;
		r.type = "image/svg+xml";
		r.body = QrSvg( Quiz().JoinUrl() );
		return r;
	}
	if( get && p.rfind( "/media/", 0 ) == 0 )
	{
		std::string n = p.substr( 7 ), data;
		std::ifstream f( std::filesystem::u8path( QuizState::MediaPath( n ) ), std::ios::binary );
		if( !QuizState::ValidMediaName( n ) || !f )
			return Error( "not found", 404 );
		HttpResponse r;
		r.type = n.substr( 17 ) == "png" ? "image/png" : "image/jpeg";
		r.body.assign( std::istreambuf_iterator< char >( f ), std::istreambuf_iterator< char >() );
		r.headers.emplace_back( "Cache-Control", "public, max-age=31536000, immutable" );// name = content hash
		return r;
	}
	if( get && p == "/favicon.ico" )
	{
		HttpResponse r;
		r.status = 204;
		return r;
	}

	// ---- participants
	if( get && p == "/api/state" )
	{
		std::string v = req.Param( "v" );
		if( !v.empty() && v == std::to_string( Quiz().Version() ) )
		{
			HttpResponse r;
			r.status = 204;
			return r;
		}
		HttpResponse r;
		r.body = Quiz().ParticipantJson( req.Param( "t" ) );
		return r;
	}
	if( post && p == "/api/join" )
	{
		json j = json::parse( req.body, nullptr, false );
		if( !j.is_object() )
			return Error( "json" );
		std::string err;
		std::string t = Quiz().Join( j.value( "name", std::string() ), err );
		if( t.empty() )
			return Error( err );
		return Json( { { "ok", true }, { "token", t } } );
	}
	if( post && p == "/api/answer" )
	{
		json j = json::parse( req.body, nullptr, false );
		if( !j.is_object() )
			return Error( "json" );
		std::string err;
		bool ok = j.contains( "text" ) ? Quiz().AnswerText( j.value( "t", std::string() ), j.value( "q", -1 ), j.value( "text", std::string() ), err )
		                               : Quiz().Answer( j.value( "t", std::string() ), j.value( "q", -1 ), j.value( "opt", -1 ), err );
		if( !ok )
			return Error( err, 409 );
		return Json( { { "ok", true } } );
	}

	// ---- control panel
	if( p.rfind( "/api/admin/", 0 ) == 0 )
	{
		int status = 403;
		std::string why;
		if( !AdminAllowed( req, pin, status, why ) )
			return Json( { { "ok", false }, { "error", why }, { "pinRequired", !pin.empty() } }, status );
		const std::string sub = p.substr( 11 );
		if( get && sub == "state" )
		{
			HttpResponse r;
			r.body = Quiz().AdminJson();
			return r;
		}
		if( get && sub == "quizzes" )
			return Json( { { "list", Quiz().ListQuizzes() }, { "current", Quiz().QuizName() } } );
		if( get && sub == "export.csv" )
		{
			HttpResponse r;
			r.type = "text/csv; charset=utf-8";
			r.body = Quiz().ResultsCsv();
			r.headers.emplace_back( "Content-Disposition", "attachment; filename=\"results.csv\"" );
			return r;
		}
		if( get && sub == "export.json" )
		{
			HttpResponse r;
			r.body = Quiz().ExportJson();
			r.headers.emplace_back( "Content-Disposition", "attachment; filename=\"quiz.json\"" );
			return r;
		}
		if( post && sub == "upload" )
		{
			std::string err, name = QuizState::SaveMedia( req.body, err );
			if( name.empty() )
				return Error( err );
			return Json( { { "ok", true }, { "name", name } } );
		}
		if( post && sub == "quiz" )
		{
			std::string err;
			if( !Quiz().SetQuizJson( req.body, err ) )
				return Error( err );
			return Json( { { "ok", true }, { "v", Quiz().Version() } } );
		}
		if( post && sub == "action" )
		{
			json j = json::parse( req.body, nullptr, false );
			if( !j.is_object() )
				return Error( "json" );
			std::string a = j.value( "a", std::string() );
			QuizState& Q  = Quiz();
			if( a == "show" )
				Q.Show( j.value( "i", 0 ) );
			else if( a == "advance" )
				Q.Advance();
			else if( a == "back" )
				Q.Back();
			else if( a == "next" )
				Q.NextQuestion();
			else if( a == "prev" )
				Q.PrevQuestion();
			else if( a == "reveal" )
				Q.Reveal();
			else if( a == "open" )
				Q.OpenVoting();
			else if( a == "close" )
				Q.CloseVoting();
			else if( a == "lobby" )
				Q.SetScreen( SCR_LOBBY );
			else if( a == "leaderboard" )
				Q.SetScreen( SCR_LEADERBOARD );
			else if( a == "hide" )
				Q.SetScreen( SCR_HIDDEN );
			else if( a == "resetAnswers" )
				Q.ResetAnswers();
			else if( a == "resetAll" )
				Q.ResetAll();
			else if( a == "kick" )
				Q.Kick( j.value( "token", std::string() ) );
			else if( a == "pick" )
				Q.Pick( j.value( "q", -1 ), j.value( "token", std::string() ), j.value( "on", true ) );
			else if( a == "tunnel" )
				TunnelSetWanted( j.value( "on", false ) );
			else if( a == "ip" )
			{
				std::string ip = j.value( "ip", std::string() );
				{
					std::lock_guard< std::mutex > lock( Svc().m );
					Svc().preferredIp = ip;
				}
				std::ofstream f( std::filesystem::u8path( NetworkFile() ), std::ios::trunc );
				f << ip;
			}
			else
				return Error( "action" );
			return Json( { { "ok", true } } );
		}
		if( post && sub == "file" )
		{
			json j = json::parse( req.body, nullptr, false );
			if( !j.is_object() )
				return Error( "json" );
			std::string a = j.value( "a", std::string() ), n = j.value( "name", std::string() ), err;
			bool ok = false;
			if( a == "open" )
				ok = Quiz().OpenQuiz( n, err );
			else if( a == "new" )
				ok = Quiz().NewQuiz( n, err );
			else if( a == "saveas" )
				ok = Quiz().SaveAs( n, err );
			else if( a == "delete" )
				ok = Quiz().DeleteQuiz( n, err );
			else if( a == "import" )
				ok = Quiz().ImportQuiz( n, j.value( "data", std::string() ), err );
			else
				err = "action";
			if( !ok )
				return Error( err );
			Quiz().FlushIfNeeded( true );
			return Json( { { "ok", true } } );
		}
		return Error( "not found", 404 );
	}
	return Error( "not found", 404 );
}

}// namespace qz
