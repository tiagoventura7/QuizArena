#pragma once
#include "QuizState.h"

namespace qz
{
/// Public link through a Cloudflare quick tunnel (https://<words>.trycloudflare.com, no account needed):
/// players can join from any network (4G/5G, another Wi-Fi). cloudflared is downloaded on first use
/// into Documents/QuizArena/bin (or taken from an existing install). The address changes each time it starts.
bool TunnelWanted();                 // the panel switch, remembered in Documents/QuizArena/tunnel.txt
void TunnelSetWanted( bool on );
void TunnelUpdate( bool want, int port );// starts / stops / restarts (port change); cheap, call often
TunnelInfo TunnelStatus();

/// Finds "https://xxx.trycloudflare.com" in a line of cloudflared output ("" if none). Exposed for tests.
std::string TunnelUrlInLine( const std::string& line );

}// namespace qz
