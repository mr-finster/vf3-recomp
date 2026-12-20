// Rooms 2 (docs/ROOMS2-DESIGN.md): a room the lobby owns, winner stays on, a visible line, READY or AWAY. The game
// is a member of the room (RoomMember): in its line, watching its match or not, or at its table playing. The
// membership sits above what Online is doing (an activity: watching, a seat's session), never torn down by it: a
// seat's match ending, or watching stopping, leaves the player in the room; only leaving it (Leave room, Leave line,
// another match started, the lobby letting them go) ends it.
//
// The lobby's side is tools/lobby/src/index.js (/v2/room/*, r2_* and Room.v2): every state change pushed on the
// member's WebSocket ({state}), or a poll's answer every 10 s without one. What the game does with a state:
//   at the table with an opponent and a token it hasn't played: a fresh session with them (seat), watching stopped;
//   in the line and not watching: the room's match watched (its watch id, one for the room's life);
//   getting ready (the next READY one after a match, ready.you): GET READY and its 3 s, the chime; then seated by the
//   lobby itself (Start: now; Esc or B: AWAY, kept in the line, passed over); an empty seat is taken at once, no countdown;
//   in the line again after playing (the match lost): the session ended, back to watching.
// A seat's match decided (one player out of the game, as its RAM has it) is reported once (result: a, b or draw);
// a session that ended otherwise reports how (disconnect, desync). With someone READY in the line the out player's
// Start is taken out of the input before it's sent (step), so there's no rematch and the next comes on; with nobody
// READY in it the two play on, the loser's Start a rematch as ever.
//
// Kept for a game that crashed or was restarted: each room's code, member id and key, in memory and in the data
// folder's room2.txt, so entering the same room within the lobby's 30 s takes back the same place (enter with mid and
// mkey). Shared with VF1 and VF2 (phase 3): this file and online_room.cpp have nothing of VF3's but Online's names.
#pragma once
#include "../net/http.h"
#include "../net/json.h"
#include "../net/room_link.h"
#include <algorithm>
#include <memory>
#include <string>
#include <vector>

struct RoomMember
{
	// who and where
	std::string code, mid, mkey, owner_key, wid;   // (owner_key: the creator's, for settings and close; "" others)
	bool creating = false;          // (create, not enter: the first answer's)
	bool rejoining = false;         // (entered with a membership from before (room2.txt): back at its table, perhaps)
	bool play_next = false;         // (entered by Play next: a room as before's code joined in its line, not as Enter code)
	bool back = false;              // (the lobby took back a membership from before: a rejoin)
	// The room as the lobby last said (its state)
	struct Who { std::string name, country; bool ready = true, too_far = false; };   // (ready: in the line, READY (played when it's their turn) or AWAY (passed over); far: not READY for Max ping, too far from the one who stays at the table (the lobby's word))
	struct Seat
	{
		std::string role, side, token, as, them, wkey;
		Who peer;
		std::vector<std::string> cands;
		std::string relay;
		int n = 0;
	};
	std::string room_name;
	bool listed = false, locked = false, owner = false;
	// (the room's rules, the creator's, as the lobby has them: none for a room an older build made, each game its own settings then)
	bool has_rules = false, rule_side = false, rule_dural = false, rule_custom = false, rule_stage = true;
	// (the rules as the lobby's last state had them: a change of the creator's it refused put back to these, never left
	// showing as if taken; the log's line of them, said again only when they change)
	struct LobbyRules { bool known = false, side = false, change = false, dural = false, stage = true; int max = 0; bool custom = false; int ping = 0; } lobby_rules;
	std::string rules_said;
	bool hc_known = false, hc = false;   // (release: the lobby's word that the holder's game is connecting, a challenger's seat waiting for it)
	std::string wait_token;
	double wait_since = 0;
	bool rule_change = false;       // (the winner may change character: the lobby's "change"; none said, off)
	int rule_max = 0;
	int rule_ping = 0;              // (Max ping, the lobby's "ping", ms: a new pair's ping measured before its match, over it not played; 0 none)
	bool check_ping = false;        // (this seat's session: its ping measured before the match (a new pair's, the rule on))
	int ready_ms = 15000;
	Who a, b;                       // (the table: side a is the session's host)
	bool has_a = false, has_b = false;
	std::string phase = "EMPTY", holder;   // (holder: the streak's side, "a" or "b", "" none)
	int streak = 0, n = 0;
	std::string last_result, last_why, last_winner;   // (how the last match ended: a, b, draw, forfeit, void)
	bool last_twice = false;   // (6h: a void (connect) for the same two the second time in a row: the lobby keeps them apart a while)
	// (Max ping: the one at the table this player is too far from (you.far): passed over in the line while they stay; and
	// the last match void for it (table.last: why far, its newcomer's name), said once to the two it was)
	std::string far_name, last_name;
	std::string them_far;           // (Max ping, this player at the table: who waits in the line, too far to play them; this game's own word of it)
	int them_far_ms = 0, them_far_limit = 0;
	int far_ms = 0, far_limit = 0, last_ms = 0, last_limit = 0;
	std::string bar_name;      // (6h: the one the lobby keeps this player from (you.bar): passed over in the line while they're at the table)
	int last_n = -1;
	std::vector<Who> line;
	int pos = -1;                   // (0 at the table, 1.. in the line, -1 not known yet or a watcher)
	double ready_at = -1e9;         // (when this player last said READY: a mashed Start after it isn't READY: off)
	bool from_line = false;         // (came to the table from the line: not alone at it before, the room's creator)
	bool me_ready = true;           // (this member READY, or AWAY)
	double away_asked = -1e9;       // (when this player last set READY or AWAY: a change the lobby made itself is said)
	bool watcher = false;           // (in the room watching, no place in the line: Leave line; Join the line puts them back)
	int watchers = 0;               // (the room's members watching without a place)
	// The match on and the streak it's played for (the lobby's table.match), and what's shown over the match on screen:
	// the streak its match began with and its holder's side ("a": player 1, the session's host; "b": player 2), taken
	// while the table's match is the one on screen: at the table, this seat's (or a rematch's after it); watching, the
	// seat the watched match's start came in (a watcher behind the lobby keeps the last seat's while it's still on
	// screen). By the lobby's sides, never by names (a name the lobby blocks is "PLAYER" there; two can be the same):
	// names are only shown
	int match_n = -1, match_streak = 0;
	std::string match_holder;       // (its holder's name, as the lobby has it: only to find its side if the table's moved on)
	std::string match_side;         // (its holder's side, "" none or not known)
	int match_side_n = -1;          // (the match number match_side was taken for)
	int shown_n = -1, shown_streak = 0, shown_epoch = -1;
	std::string shown_side;
	// The seats as the lobby's states show them, counted (epoch): a new pair, or the same two seated again cold (each a
	// session of its own, a watched match's start of its own), by the table's CONNECTING and its two (the lobby's names
	// compared only with its own); the seat a watched match's start came in (watch_epoch)
	int epoch = 0, epoch_n = -1, watch_epoch = -1;
	std::string epoch_pair;
	double watch_started_at = -1e18, applied_at = -1e18;   // (a watched match's start; the last state's applying)
	std::string side;               // ("a" or "b" at the table)
	std::string stayer;             // (this seat's one who stays, "a" or "b": the streak's holder against a challenger; "" a cold pair)
	bool seated = false;            // (a seat: an opponent, a token)
	Seat seat;
	int misses = 0;
	bool ready_on = false, ready_you = false;
	int ready_pos = 0;
	double ready_until = 0;         // (GET READY's end, on Online's clock)
	int version = 0;                // (counted up when what the room page shows changes: the page made again)
	std::string shown_key;          // (what the room page shows, as the last state had it: a state that changes none of it isn't a new page)
	bool have_state = false;
	// The states' order: the lobby's seq if it sends one; else when each was known (a socket's push as it came, a POST's
	// answer as its request was sent) and the table's match number (table.n, which only grows): a state older than the
	// last applied one is not applied (a poll's answer that took longer than an op's after it, a push since)
	double state_at = -1e18;
	int state_n = -1;
	double state_seq = -1;
	bool lobby_ready = true;        // (READY or AWAY as the lobby last said, not as this player last asked)

	// What became of it ("" still a member): left, removed (ready, gone, version), closed
	std::string ended;

	// The membership's own link (STUN and TURN gathered once), handed to each seat's session and back
	std::unique_ptr<vfnet::RoomLink> link;
	double gathered_at = 0;
	bool turn_given = false;        // (the lobby gave a relay's login when it was gathered: a link without the relay then is gathered again soon)
	std::string kept;               // (what room2.txt last said: written again only when it changes)

	// The lobby: its socket (pushed states; ping every 15 s), or polling every 10 s over HTTPS
	std::shared_ptr<vfnet::http::Socket> ws;
	int ws_tries = 0;
	double ws_at = 0, ping_at = 0, poll_at = 0, polled_at = -1e18;
	double ws_heard_at = 0, ws_polled_at = 0;   // (the socket's last word, any; its last poll sent: a socket quiet too long is dead)
	double ws_open_at = 0;          // (when the socket last opened: open a minute, its tries counted afresh)
	bool ws_first = false;          // (the socket's first state not come yet: the order's marks start again from it)
	int ws_fails = 0;               // (handshakes refused or failed in a row: polling meanwhile, the socket tried again later and later)
	// The ops not yet seen taken (the socket gives no answer to an op, and the lobby drops a member's calls past its rate:
	// a burst of 10, then one per 2 s; a POST's can be lost or answered busy): each sent again 3 s, 6, 12, 24 after,
	// while the state doesn't show it (started: still CONNECTING, or a few times in PLAYING (a session started again
	// after a lost one must say it again); result: the match still on or DECIDED; ready, away: this player's READY not as
	// asked), given up after a few
	struct Op { std::string op, extra; int n = -1; double at = 0; int tries = 0; bool connecting = false, now = false; };   // (connecting: started first said while
	                                // CONNECTING; now: ready as READY NOW, seated at once while called, not READY: ON)
	std::vector<Op> outbox;

	// The activity's bookkeeping
	int step = 0;                   // (0 getting ready: the link's addresses; 1 asking the lobby: create or enter; 2 a member)
	bool touched = false;          // (this player's own input in the seat's match so far: none, away)
	bool idle_away = false;        // (said AWAY for this match's loss: lost with no input at all, or a play-on's rematch not taken)
	double playon_out_at = 0;       // (a play-on's loser: out of the game since, waiting for their Start)
	double connecting_since = 0;    // (seated, the session not running while the match is on: since when)
	bool playon_pressed = false;
	int out_n = -1, out_tries = 0; double out_at = 0;   // (round 9: "out" said for match out_n, how often, when next)    // (this player's Start pressed since they lost the match on now: their rematch asked for)
	double decided_at = 0;          // (when this match was first seen decided: room2_win_sequence)
	uint32_t decided_frame = 0;     // (6d: its session frame then: the ending's allowance counted in the game's own time)
	bool decided_seen = false;      // (this match seen decided: the next one's start resets touched and idle_away)
	bool in_seat = false;           // (a seat's session on (connecting or playing): the link is Online's room meanwhile)
	bool test = false;              // (menutest's made-up state: shown, nothing done about it)
	std::string played_token;       // (the seat's token whose session was started: one session a seat)
	std::string retry_token;        // (a seat's session lost (cut off, out of step): the lobby playing on with the same pair and token
	                                // (the holder kept, nobody next) has it started again, fresh)
	std::string failed_token;       // (a seat whose session ended before it began: not tried again; the lobby moves on, told
	                                // disconnect if it's PLAYING (a rematch's restart), never left seated with no session)
	int stuck_n = -1;               // (the match number a seat with no session was last told disconnect for)
	std::string stuck_token;        // (and its token: the same seat stuck again told only after STUCK_AGAIN_MS)
	double stuck_since = 0, stuck_told = 0;   // (seated, its token played, no session, the table PLAYING: since when; told when)
	int seat_n = -1;                // (the match number the seat's session was started for: no state older unseats it)
	int won_n = -1;                 // (6g: the match this game reported a result for, and whether this side won it: what the
	bool won_it = false;            // line moving on says, not who's still in the game then (the winner gone in the ending))
	int played_n = -1;              // (6g: the match number the seat's session is playing, the last state of its seat's: a later
	                                // seat's n never the one a dead session's result is told for)
	bool settling = false;          // (a seat's start failed: not between seats till the lobby's word on it (re-gathering waits))
	bool started_said = false;      // (started sent for played_token)
	int started_n = -1;             // (the match number started was last said for: a rematch's PLAYING said too, harmless)
	int reported_n = -1;            // (the match number a result was sent for)
	bool result_armed = false;      // (both in the game since the last report: the next decided match is a new one)
	bool want_watch = false;        // (hotfix 5: none on entering, the room page's WATCH button; back in the line after
	                                // playing, or entered as a watcher: on; Stop watching turns it off)
	double watch_retry_at = 0;
	std::string seen_peer;          // (the opponent at the table last time: a new one is a new challenger)
	std::string seen_token;         // (and that seat's token: a new seat but the same two seated again cold (a desync, a cut, a
	                                // rejoin) is no new challenger)
	int last_pos = -1;
	bool was_called = false;
	double banner_until = 0;        // (a moment's banner: you lost, a new challenger, you're next)
	int banner = 0;                 // (0 none, 1 you lost, 2 new challenger, 3 you're next, 4 you won, 5 forfeit)
	std::string banner_name;
	bool ready_sent = false;
	double ready_auto_at = 0;       // (tests: the game's ROOM2_READY hook's press, VF3_/VF1_/VF2_ROOM2_READY)
	bool test_away_done = false;    // (tests: ROOM2_READY=away, AWAY once a member)
	double regather_at = 0;         // (the link's addresses gathered again (the relay's login past its hours, or a seat that
	                                // didn't get going): not before this)
	int no_relay_tries = 0;         // (the link gathered again for a relay it hasn't got: each try the next one twice as late, capped)

	// The first READY one in the line (the next to play), or null
	const Who *next_ready() const { for (const Who &w : line) if (w.ready) return &w; return nullptr; }
	// Who's next to play: the one being called (GET READY), else the first READY one in the line; "" none
	std::string next_name() const
	{
		if (ready_on && ready_pos >= 1 && ready_pos <= int(line.size())) return line[size_t(ready_pos - 1)].name;
		return next_ready() ? next_ready()->name : std::string();
	}
	// An op of this kind still waiting to be seen taken
	bool pending(const std::string &op) const { for (const Op &o : outbox) if (o.op == op) return true; return false; }
	// This member's place among the READY ones in the line (1: the next to play), 0 not in it or AWAY
	// (this player's own place counted by its READY as asked, not the line's as the lobby last had it)
	// (passed over while the one too far, or kept from, stays at the table: no place, they play when someone else is there)
	// (the seat's match void for Max ping, by the lobby's word: the other's game found the ping over the rule)
	bool far_void() const { return last_result == "void" && last_why == "far" && last_n == seat_n; }
	tr::line far_void_said() const { return tr::line(tr::ROOM2_FAR, { { "limit", std::to_string(last_limit > 0 ? last_limit : rule_ping) } }); }
	int ready_place() const { if (pos <= 0 || !me_ready || pos > int(line.size()) || !far_name.empty() || !bar_name.empty()) return 0; int k = 0; for (int i = 0; i < pos; i++) if (i == pos - 1 || line[size_t(i)].ready) k++; return k; }
};

// The creator's settings and rules to the lobby (Online::room2_owner_send): the newest of each kind kept. A call that failed
// (busy, not reached) is sent again 3 s later, 6, 12, 24 (tries in all: OwnerAsks::TRIES), then given up, but only if it's
// still the newest of its kind asked: one a newer change went out after (in flight or done) is never sent again over it,
// and one kind waits to be sent again once at most
struct OwnerAsks
{
	static constexpr int TRIES = 5;
	static constexpr double AGAIN_MS = 3000;
	struct Ask { std::string op, body; int seq = 0, tries = 1; double at = 0; };
	int seq = 0;
	std::vector<std::pair<std::string, int>> newest;   // (each kind's newest asked)
	std::vector<Ask> again;                             // (to send again, at .at: one a kind at most)
	int newest_of(const std::string &op) const { for (const auto &n : newest) if (n.first == op) return n.second; return 0; }
	// a call going out now (a new change, or one sent again): its seq, the newest of its kind; nothing of its kind waits after it
	int sent(const std::string &op)
	{
		again.erase(std::remove_if(again.begin(), again.end(), [&](const Ask &a) { return a.op == op; }), again.end());
		for (auto &n : newest) if (n.first == op) return n.second = ++seq;
		newest.emplace_back(op, ++seq);
		return seq;
	}
	// a call that failed: sent again later if it's still the newest of its kind and has tries left (true), else dropped
	bool failed(const std::string &op, const std::string &body, int s, int tries, double now)
	{
		if (s != newest_of(op) || tries >= TRIES) return false;
		again.erase(std::remove_if(again.begin(), again.end(), [&](const Ask &a) { return a.op == op; }), again.end());
		again.push_back({ op, body, s, tries, now + AGAIN_MS * double(1 << (tries - 1)) });
		return true;
	}
	// one due to be sent again (taken off), false none
	bool due(double now, Ask &out)
	{
		for (size_t i = 0; i < again.size(); i++)
			if (now >= again[i].at) { out = again[i]; again.erase(again.begin() + long(i)); return true; }
		return false;
	}
	void clear() { seq = 0; newest.clear(); again.clear(); }
};
