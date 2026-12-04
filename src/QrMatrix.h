#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace qz
{
struct QrMatrix
{
	int size    = 0;  // modules per side (without quiet zone)
	int version = 0;
	int ecc     = 0;  // 0 L, 1 M, 2 Q, 3 H
	std::vector< uint8_t > dark;// size*size, row 0 = top
	int excavated   = 0;        // dark+light modules cleared under the logo
	float logoArea  = 0;        // share of the symbol covered by the logo hole
	int holeX0 = 0, holeY0 = 0, holeX1 = 0, holeY1 = 0;// logo hole, module range [x0, x1)
	bool ok         = false;
	std::string error;

	bool At( int x, int y ) const { return x >= 0 && y >= 0 && x < size && y < size && dark[ (size_t)y * size + x ]; }
};

/// eccSetting: 0 = auto, 1..4 = L, M, Q, H. logoFrac: logo side / symbol side (0 = no logo).
/// minEcc: minimum required by the payload format.
QrMatrix EncodeQr( const std::string& data, int eccSetting, float logoFrac, int minEcc );

/// Share of codewords each level can recover.
float EccRecovery( int ecc );
const char* EccName( int ecc );

}// namespace qz
