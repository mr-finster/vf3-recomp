// Which pad each player holds (the same file in VF1-VF3, VF4 can take it as it is; tools/padseatstest.cpp). No SDL here.
//
// A pad plugged in or pulled out mustn't touch the others: every pad was closed, the pads dealt out afresh in SDL's
// order and opened again, in the middle of a fight. So held buttons were let go, a slow pad held the game up, and a new
// pad that SDL lists first took player 1 from the one playing.
//
// Now a player keeps their pad while it's there. A pad that drops out and comes back goes to the player who had it. A
// pad nobody has pressed anything on may still move: to a player left with none (a pad on Bluetooth plugged in by USB
// is a new pad first, and the old one goes after), so the one in use is never the wrong player's.
#pragma once
#include <cstdint>
#include <iterator>
#include <set>
#include <string>
#include <utility>
#include <vector>

struct pad_seats {
	struct seen { uint32_t id = 0; std::string guid; bool stick = false; };   // (stick: given a stick's layout here, SDL didn't know it: a last choice, as it can be a keyboard's lights)
	uint32_t held[2] = { 0, 0 };   // (each player's pad now, 0 none)

	void pressed(uint32_t id) { touched.insert(id); }
	void swap() { std::swap(held[0], held[1]); std::swap(guid[0], guid[1]); std::swap(lost[0], lost[1]); }
	void forget() { for (int p = 0; p < 2; p++) { held[p] = 0; guid[p].clear(); lost[p].clear(); } }   // (dealt out afresh: the player chose in the menu)

	// The pads there now, in SDL's order; choice: each player's in Controls ("auto", "none", or a pad's GUID)
	void deal(const std::vector<seen> &pads, const std::string (&choice)[2])
	{
		auto find = [&](uint32_t id) -> const seen * { for (const seen &s : pads) if (id && s.id == id) return &s; return nullptr; };
		const seen *was[2], *now[2] = { nullptr, nullptr };
		for (int p = 0; p < 2; p++) {
			was[p] = find(held[p]);
			if (held[p] && !was[p]) lost[p] = guid[p];
			if (choice[p] == "none") { was[p] = nullptr; lost[p].clear(); }
		}
		for (auto it = touched.begin(); it != touched.end();) it = find(*it) ? std::next(it) : touched.erase(it);
		auto taken = [&](const seen &s) { return now[0] == &s || now[1] == &s; };
		// the first free pad that will do: one nobody holds before one the other player holds and never pressed
		auto first = [&](int p, auto will_do) -> const seen * {
			const seen *theirs = nullptr;
			for (const seen &s : pads) {
				if (taken(s) || !will_do(s)) continue;
				if (was[1 - p] != &s || now[1 - p]) return &s;   // (or they've another now)
				if (!touched.count(s.id)) theirs = &s;
			}
			return theirs;
		};
		// a pad chosen by name: that one, whoever holds it
		for (int p = 0; p < 2; p++) {
			if (choice[p] == "auto" || choice[p] == "none") continue;
			if (was[p] && !taken(*was[p]) && was[p]->guid == choice[p]) { now[p] = was[p]; continue; }
			for (const seen &s : pads) if (!now[p] && !taken(s) && s.guid == choice[p]) now[p] = &s;
		}
		// the one they're playing with
		for (int p = 0; p < 2; p++)
			if (!now[p] && was[p] && !taken(*was[p]) && touched.count(was[p]->id)) now[p] = was[p];
		// then player 1, then 2 ("auto", or the chosen pad isn't there: player 1 alone at the game has the only pad)
		auto back = [&](int p, auto it) {   // (their own again: not one the other player holds)
			for (const seen &s : pads)
				if (!now[p] && !taken(s) && was[0] != &s && was[1] != &s && it(s)) { now[p] = &s; lost[p].clear(); }
		};
		for (int p = 0; p < 2; p++) if (!now[p] && !lost[p].empty()) back(p, [&](const seen &s) { return s.guid == lost[p]; });
		for (int p = 0; p < 2; p++) if (!now[p] && !lost[p].empty()) back(p, [&](const seen &s) { return same_model(s.guid, lost[p]); });
		for (int p = 0; p < 2; p++) if (!now[p] && choice[p] != "none") back(p, [&](const seen &s) { return same_model(s.guid, choice[p]); });
		for (int p = 0; p < 2; p++) {
			if (now[p] || choice[p] == "none") continue;
			const seen *mine = was[p] && !taken(*was[p]) ? was[p] : nullptr;
			if (mine && !mine->stick) now[p] = mine;
			if (!now[p]) now[p] = first(p, [](const seen &s) { return !s.stick; });
			if (!now[p]) now[p] = mine;
			if (!now[p]) now[p] = first(p, [](const seen &s) { return s.stick; });
		}
		for (int p = 0; p < 2; p++) {
			held[p] = now[p] ? now[p]->id : 0;
			guid[p] = now[p] ? now[p]->guid : std::string();
			if (now[p] && touched.count(now[p]->id)) lost[p].clear();
		}
	}

	// The same maker and model, whatever it's plugged in by: a pad's GUID isn't the same on Bluetooth as on USB
	static bool same_model(const std::string &a, const std::string &b)
	{
		return a.size() == 32 && b.size() == 32 && a.compare(8, 4, "0000") != 0 && a.compare(8, 4, b, 8, 4) == 0 && a.compare(16, 4, b, 16, 4) == 0;
	}

private:
	std::string guid[2], lost[2];   // (its GUID; the GUID of the one that dropped out, till they play on another)
	std::set<uint32_t> touched;     // (pads a button or a stick has been pressed on)
};
