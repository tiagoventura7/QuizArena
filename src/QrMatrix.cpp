#include "QrMatrix.h"
#include <qrcodegen.hpp>
#include <algorithm>
#include <cmath>

namespace qz
{
float EccRecovery( int ecc )
{
	static const float r[] = { 0.07f, 0.15f, 0.25f, 0.30f };
	return r[ std::clamp( ecc, 0, 3 ) ];
}

const char* EccName( int ecc )
{
	static const char* n[] = { "L", "M", "Q", "H" };
	return n[ std::clamp( ecc, 0, 3 ) ];
}

QrMatrix EncodeQr( const std::string& data, int eccSetting, float logoFrac, int minEcc )
{
	using qrcodegen::QrCode;
	using qrcodegen::QrSegment;
	QrMatrix m;
	if( data.empty() )
	{
		m.error = "empty";
		return m;
	}
	int ecc;
	if( eccSetting <= 0 )
		ecc = logoFrac > 0 ? 3 : 1;// auto: M, H with a logo
	else
		ecc = std::clamp( eccSetting - 1, 0, 3 );
	ecc = std::max( ecc, std::clamp( minEcc, 0, 3 ) );

	static const QrCode::Ecc levels[] = { QrCode::Ecc::LOW, QrCode::Ecc::MEDIUM, QrCode::Ecc::QUARTILE, QrCode::Ecc::HIGH };
	try
	{
		std::vector< QrSegment > segs = QrSegment::makeSegments( data.c_str() );
		// Text containing a NUL would be cut by makeSegments: fall back to bytes.
		if( data.find( '\0' ) != std::string::npos )
			segs = { QrSegment::makeBytes( std::vector< uint8_t >( data.begin(), data.end() ) ) };
		// boostEcl is only allowed in auto mode (it raises the level when it costs no extra size).
		QrCode qr = QrCode::encodeSegments( segs, levels[ ecc ], 1, 40, -1, eccSetting <= 0 );
		m.size    = qr.getSize();
		m.version = qr.getVersion();
		switch( qr.getErrorCorrectionLevel() )
		{
			case QrCode::Ecc::LOW: m.ecc = 0; break;
			case QrCode::Ecc::MEDIUM: m.ecc = 1; break;
			case QrCode::Ecc::QUARTILE: m.ecc = 2; break;
			default: m.ecc = 3; break;
		}
		m.dark.assign( (size_t)m.size * m.size, 0 );
		for( int y = 0; y < m.size; ++y )
			for( int x = 0; x < m.size; ++x )
				m.dark[ (size_t)y * m.size + x ] = qr.getModule( x, y ) ? 1 : 0;
	}
	catch( const std::exception& e )
	{
		m.error = "too long";
		return m;
	}

	// Clear the modules under the logo (finder patterns and timing lines are kept).
	if( logoFrac > 0 )
	{
		const int n    = m.size;
		const float hs = logoFrac * n * 0.5f;
		const float c  = n * 0.5f;
		m.holeX0 = m.holeY0 = n;
		m.holeX1 = m.holeY1 = 0;
		for( int y = 0; y < n; ++y )
			for( int x = 0; x < n; ++x )
			{
				float cx = x + 0.5f, cy = y + 0.5f;
				if( std::fabs( cx - c ) > hs || std::fabs( cy - c ) > hs )
					continue;
				bool finder = ( x < 8 && y < 8 ) || ( x >= n - 8 && y < 8 ) || ( x < 8 && y >= n - 8 );
				if( finder || x == 6 || y == 6 )
					continue;
				m.dark[ (size_t)y * n + x ] = 0;
				++m.excavated;
				m.holeX0 = std::min( m.holeX0, x ), m.holeY0 = std::min( m.holeY0, y );
				m.holeX1 = std::max( m.holeX1, x + 1 ), m.holeY1 = std::max( m.holeY1, y + 1 );
			}
		m.logoArea = (float)m.excavated / (float)( n * n );
	}
	m.ok = true;
	return m;
}

}// namespace qz
