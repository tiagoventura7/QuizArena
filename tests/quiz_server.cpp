// Standalone web server for testing the participant page and the control panel without Resolume.
//   quiz_server [port] [seconds] [pin]      (env QZ_DATA_DIR = quiz folder, QZ_SAMPLE_LANG=pt|en)
#include "HttpServer.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main( int argc, char** argv )
{
	qz::ServiceConfig cfg;
	cfg.port    = argc > 1 ? std::atoi( argv[ 1 ] ) : 8090;
	double secs = argc > 2 ? std::atof( argv[ 2 ] ) : 0;
	if( argc > 3 )
		cfg.pin = argv[ 3 ];
	qz::ServiceAcquire( cfg );
	std::printf( "Quiz server on http://127.0.0.1:%d/  (panel: /admin)\n", cfg.port );
	std::fflush( stdout );
	auto t0 = std::chrono::steady_clock::now();
	while( secs <= 0 || std::chrono::duration< double >( std::chrono::steady_clock::now() - t0 ).count() < secs )
		std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
	qz::ServiceRelease();
	return 0;
}
