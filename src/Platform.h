#pragma once
#include <string>
#include <vector>

namespace qz
{
/// Appends a line to the plugin log (%TEMP%\QuizArena.log or ~/Library/Logs/QuizArena.log).
void Log( const char* fmt, ... );

/// Reads a whole file. UTF-8 path.
bool ReadFile( const std::string& path, std::vector< unsigned char >& out );

struct SystemFont
{
	std::string name;// display name ("Arial Bold") or file stem
	std::string path;
};

/// Installed fonts (Windows registry / macOS & Linux font folders). Cached after the first call.
const std::vector< SystemFont >& ListSystemFonts();

/// Lowercase, only [a-z0-9].
std::string NormalizeName( const std::string& s );

/// Finds the font file for a name like "Arial Black", "Bahnschrift", "Helvetica Neue Light" or a full path.
/// Returns an empty string when nothing matches.
std::string FindFontFile( const std::string& query );

/// Seconds since epoch (wall clock, with fraction). An optional time scale for tests:
/// env QZ_TIME_SCALE=10 makes the plugin's clocks run 10x faster.
double NowEpoch();
double NowSteady();
/// The clock the plugin reads once per frame (NowSteady, or a fixed step in tests: env QZ_FRAME_DT).
double FrameClock();

/// Folder with the quizzes (Documents/QuizArena), created on demand. Env QZ_DATA_DIR overrides it (tests).
std::string DataDir();

/// Opens a URL in the default browser.
void OpenUrl( const std::string& url );

}// namespace qz
