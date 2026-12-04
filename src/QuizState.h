#pragma once
#include <atomic>
#include <cstdint>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace qz
{
static const int kMaxOptions = 3;// A, B, C

enum Screen
{
	SCR_LOBBY = 0,
	SCR_QUESTION,
	SCR_LEADERBOARD,
	SCR_HIDDEN
};

enum QType
{
	QT_CHOICE = 0,// A / B / C
	QT_TEXT       // written answer ("describe this photo"); the host picks the best ones
};

enum QStatus
{
	QS_IDLE = 0,// not started yet
	QS_OPEN,    // voting open
	QS_CLOSED,  // voting closed, answer not shown yet
	QS_REVEALED // correct answer shown, points counted
};

struct Question
{
	int id = 0;
	std::string text;
	std::string opts[ kMaxOptions ];
	int correct   = 0; // 0..2, -1 = no correct answer (opinion poll, no points)
	int timeLimit = 0; // seconds, 0 = no limit
	int type      = QT_CHOICE;
	std::string image;// file in <data>/media ("" = none)
	int OptionCount() const;// 2 or 3 (C may be empty); 0 for written answers
};

struct Settings
{
	bool autoOpen   = true; // voting opens when a question is shown
	bool autoReveal = false;// reveal the answer as soon as the timer ends
	int basePoints  = 1000; // points for a correct answer (fast answers get up to all of them, slow ones half)
	bool speedBonus = true;
	bool stopwatch   = false;// show the elapsed / answer time
	bool soundPhones = true; // sound effects on the players' phones
	bool soundPanel  = false;// sound effects in the control panel (to send to the PA)
	int pickPoints   = 1000; // points for a written answer the host picks
};

struct TunnelInfo
{
	bool enabled = false;
	int state    = 0;// 0 off, 1 preparing / downloading, 2 connecting, 3 online, 4 error
	std::string url, message;
};

/// What the plugin draws. Copied once per change (cheap).
struct ScreenSnapshot
{
	uint64_t version = 0;
	int screen       = SCR_LOBBY;
	std::string title;
	int qIndex = -1, qCount = 0;
	Question q;
	int status          = QS_IDLE;
	int counts[ kMaxOptions ] = { 0, 0, 0 };
	int answered = 0, participants = 0;
	double timeLeft = -1, timeTotal = 0;// timer of the current question (-1 = none)
	struct Row
	{
		std::string name;
		int score   = 0;
		int correct = 0;
	};
	std::vector< Row > leaderboard;      // top 20
	std::vector< std::string > recentNames;// most recent first
	struct Picked
	{
		std::string name, text;
	};
	std::vector< Picked > picked;// written answers chosen by the host (current question)
	double elapsed = 0;          // seconds the current question has been open
	bool stopwatch = false;
	std::string joinUrl, adminUrl, serverError;
};

/// The quiz, its participants and answers. One per process (shared by every plugin instance and the HTTP server).
/// All public methods are thread-safe.
class QuizState
{
public:
	QuizState();

	// ---- files (Documents/QuizArena/<name>.json, answers in <name>.session.json)
	void LoadInitial( bool portuguese );
	bool OpenQuiz( const std::string& name, std::string& err );
	bool NewQuiz( const std::string& name, std::string& err );
	bool SaveAs( const std::string& name, std::string& err );
	bool DeleteQuiz( const std::string& name, std::string& err );
	bool ImportQuiz( const std::string& name, const std::string& json, std::string& err );
	std::vector< std::string > ListQuizzes() const;
	std::string QuizName() const;
	void FlushIfNeeded( bool force = false );// writes pending changes (called ~5x/s by the server)

	// ---- editing
	bool SetQuizJson( const std::string& body, std::string& err );
	std::string QuizJson() const;// title, settings, questions (file format)

	// ---- flow
	void Show( int index );
	void Advance();// lobby -> question -> reveal -> next question ... -> leaderboard
	void Back();
	void NextQuestion();
	void PrevQuestion();
	void Reveal();
	void OpenVoting();
	void CloseVoting();
	void ToggleVoting();
	void SetScreen( int screen );
	void ResetAnswers();
	void ResetAll();// answers and participants
	bool Kick( const std::string& token );
	void Tick();// timers (called often)

	// ---- participants
	std::string Join( const std::string& name, std::string& err );// returns a token
	bool Answer( const std::string& token, int questionId, int opt, std::string& err );
	bool AnswerText( const std::string& token, int questionId, const std::string& text, std::string& err );
	bool Pick( int questionId, const std::string& token, bool on );

	// ---- views
	std::string ParticipantJson( const std::string& token ) const;
	std::string AdminJson() const;
	std::string ResultsCsv() const;
	std::string ExportJson() const;// quiz file with its images embedded (base64)
	Settings GetSettings() const;

	// ---- images (<data>/media/<hash>.jpg|png)
	static std::string SaveMedia( const std::string& bytes, std::string& err );
	static bool ValidMediaName( const std::string& name );
	static std::string MediaPath( const std::string& name );
	ScreenSnapshot Snapshot() const;
	uint64_t Version() const { return version.load(); }

	void SetUrls( const std::string& join, const std::string& admin, const std::vector< std::string >& allIps, int port,
	              bool adminPin, const std::string& serverError );
	std::string JoinUrl() const;
	void SetTunnel( const TunnelInfo& t );

	static std::string SanitizeName( const std::string& s );
	static std::string SanitizeFileName( const std::string& s );
	static int Points( const Question& q, double secs, const Settings& s );

private:
	struct AnswerRec
	{
		int opt     = -1;
		double secs = 0;// seconds after voting opened
		std::string text;
	};
	struct Participant
	{
		std::string token, name;
		int64_t joined = 0;
		std::map< int, AnswerRec > answers;// question id -> answer
	};
	struct QRun
	{
		int status      = QS_IDLE;
		double openedAt = 0;// steady clock
		double elapsedBefore = 0;// time already spent open (voting re-opened)
		std::vector< std::string > picked;// tokens of the written answers the host chose
	};
	struct Score
	{
		const Participant* p = nullptr;
		int score = 0, correct = 0;
		double time = 0;
	};

	void Touch( bool quiz, bool session );
	int IndexOfId( int id ) const;
	QRun& Run( int qid );
	const QRun* FindRun( int qid ) const;
	void ShowLocked( int index );
	void OpenLocked();
	void CloseLocked();
	double ElapsedLocked( int qid ) const;
	double TimeLeftLocked( const Question& q ) const;
	std::vector< Score > ScoresLocked() const;
	void CountsLocked( const Question& q, int counts[ kMaxOptions ], int& answered ) const;
	bool LoadFileLocked( const std::string& name, std::string& err );
	void LoadSessionLocked();
	std::string QuizJsonLocked() const;
	std::string SessionJsonLocked() const;
	std::string PathFor( const std::string& name, bool session ) const;
	std::string NewToken();

	mutable std::mutex m;
	std::atomic< uint64_t > version{ 1 };

	std::string name = "quiz";
	std::string title;
	Settings settings;
	std::vector< Question > questions;
	int nextId = 1;

	int screen  = SCR_LOBBY;
	int current = -1;// index into questions
	std::map< int, QRun > runs;// question id -> state
	std::vector< Participant > people;
	std::map< std::string, size_t > byToken;

	std::string joinUrl, adminUrl, serverError;
	std::vector< std::string > ips;
	TunnelInfo tunnel;
	int port      = 0;
	bool pinSet   = false;
	bool dirtyQuiz = false, dirtySession = false;
	double lastSave = 0;
	uint64_t rng;
};

QuizState& Quiz();

}// namespace qz
