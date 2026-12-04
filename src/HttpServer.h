#pragma once
#include <string>
#include <vector>

namespace qz
{
/// The quiz web service: one per process, shared by every plugin instance.
/// Serves the participant page (/), the control panel (/admin) and the JSON API.
struct ServiceConfig
{
	int port = 8090;
	std::string pin;      // control panel PIN for other devices ("" = panel only on this computer)
	std::string publicUrl;// overrides the automatic http://<LAN IP>:<port>/ join address
	bool portuguese = false;
};

void ServiceAcquire( const ServiceConfig& cfg );// first call loads the quiz and starts the server
void ServiceConfigure( const ServiceConfig& cfg );// applies changes (restarts the server when the port changes)
void ServiceRelease();                          // last call stops the server and saves

/// LAN IPv4 addresses of this computer, best guess first.
std::vector< std::string > LocalIPv4s();

/// Request handling, exposed for tests. remoteLocal = request came from this computer.
struct HttpRequest
{
	std::string method, path, query, body;
	std::vector< std::pair< std::string, std::string > > headers;
	bool remoteLocal = false;
	std::string Header( const std::string& name ) const;
	std::string Param( const std::string& name ) const;// query string
};
struct HttpResponse
{
	int status = 200;
	std::string type = "application/json; charset=utf-8";
	std::string body;
	std::vector< std::pair< std::string, std::string > > headers;
};
HttpResponse HandleRequest( const HttpRequest& req, const std::string& pin );

std::string UrlDecode( const std::string& s );

}// namespace qz
