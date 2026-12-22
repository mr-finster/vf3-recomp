// padseatstest: which player holds which pad as they come and go (src/host/pad_seats.h)
#include "../src/host/pad_seats.h"
#include <cstdio>

static int bad = 0;
static void is(const char *what, const pad_seats &s, uint32_t a, uint32_t b)
{
	const bool ok = s.held[0] == a && s.held[1] == b;
	if (!ok) bad++;
	printf("%s: %s (player 1 %u, player 2 %u%s)\n", ok ? "ok" : "BAD", what, s.held[0], s.held[1], ok ? "" : ", not as wanted");
}

int main()
{
	uint64_t t = 1000;   // (the time, ms)
	using V = std::vector<pad_seats::seen>;
	const std::string both[2] = { "auto", "auto" }, one[2] = { "auto", "none" }, x2[2] = { "auto", "X" }, x1[2] = { "X", "auto" };
	{ pad_seats s; s.deal(V{ { 1, "A" } }, both, t); is("one pad", s, 1, 0); s.pressed(1, t);
	  s.deal(V{ { 2, "B" }, { 1, "A" } }, both, t); is("a second one SDL lists first: player 1 keeps theirs", s, 1, 2);
	  s.deal(V{ { 1, "A" } }, both, t); is("the second pulled out", s, 1, 0);
	  s.deal(V{ { 3, "B" }, { 1, "A" } }, both, t); is("and back", s, 1, 3); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, both, t); s.deal(V{ { 2, "B" }, { 1, "A" } }, both, t); is("the same before a button's pressed", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "B" } }, both, t); s.pressed(1, t); s.pressed(2, t);
	  s.deal(V{ { 2, "B" } }, both, t); is("player 1's drops out in a match: player 2's stays theirs", s, 0, 2);
	  s.deal(V{ { 2, "B" }, { 3, "A" } }, both, t); is("and is player 1's again", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both, t); s.pressed(1, t); s.pressed(2, t);
	  s.deal(V{ { 2, "A" } }, both, t); s.deal(V{ { 3, "A" }, { 2, "A" } }, both, t); is("two of the same model, player 1's back", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both, t); s.pressed(1, t);
	  s.deal(V{ { 2, "A" } }, both, t); is("one playing, theirs drops out: the idle one is theirs meanwhile", s, 2, 0);
	  s.deal(V{ { 2, "A" }, { 3, "A" } }, both, t); is("theirs back", s, 3, 2);
	  s.pressed(3, t); s.deal(V{ { 2, "A" }, { 3, "A" }, { 4, "A" } }, both, t); is("a third of the model: nothing moves", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "bt" } }, both, t); s.pressed(1, t);
	  s.deal(V{ { 1, "bt" }, { 2, "usb" } }, both, t); is("Bluetooth, plugged in by USB: a second pad at first", s, 1, 2);
	  s.deal(V{ { 2, "usb" } }, both, t); is("then the Bluetooth one goes: player 1 on USB", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "bt" } }, both, t); s.pressed(1, t);
	  s.deal(V{}, both, t); is("none left", s, 0, 0); s.deal(V{ { 2, "usb" } }, both, t); is("Bluetooth gone first, then USB", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "kb", true } }, both, t); is("a joystick SDL doesn't know, alone", s, 1, 0);
	  s.deal(V{ { 1, "kb", true }, { 2, "A" } }, both, t); is("a real pad then: player 1's", s, 2, 1); }
	{ pad_seats s; s.deal(V{ { 1, "st", true } }, both, t); s.pressed(1, t);
	  s.deal(V{ { 1, "st", true }, { 2, "A" } }, both, t); is("but not from a stick being played on", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, one, t); s.deal(V{ { 2, "B" }, { 1, "A" } }, one, t); is("player 2 on none", s, 1, 0); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, x2, t); is("player 2's chosen pad not there", s, 1, 0);
	  s.deal(V{ { 1, "A" }, { 2, "X" } }, x2, t); is("it comes", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, x1, t); is("player 1's chosen pad not there: they have the one there is", s, 1, 0);
	  s.pressed(1, t); s.deal(V{ { 1, "A" }, { 2, "X" } }, x1, t); is("it comes: player 1's, the other for player 2", s, 2, 1); }
	const char *const BT = "050000004c050000e60c000000000000", *const USB = "030000004c050000e60c000000000000";
	const std::string bt1[2] = { BT, "auto" }, bt2[2] = { "auto", BT };
	{ pad_seats s; s.deal(V{ { 1, BT } }, bt1, t); s.pressed(1, t); s.deal(V{ { 1, BT }, { 2, USB } }, bt1, t); is("chosen by name on Bluetooth, plugged in by USB", s, 1, 2);
	  s.deal(V{ { 2, USB } }, bt1, t); is("the Bluetooth one goes: still player 1", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, BT } }, bt2, t); s.pressed(1, t); s.pressed(2, t); s.deal(V{ { 1, "A" } }, bt2, t); s.deal(V{ { 3, USB }, { 1, "A" } }, bt2, t);
	  is("player 2's from Bluetooth to USB", s, 1, 3); }
	{ pad_seats s; s.deal(V{ { 1, USB } }, both, t); s.pressed(1, t); s.deal(V{ { 1, USB } }, bt2, t); is("player 2's chosen isn't there: player 1's of that model stays theirs", s, 1, 0); }
	{ pad_seats s; s.deal(V{ { 1, "X" } }, both, t); s.pressed(1, t); s.deal(V{ { 1, "X" } }, x2, t); is("chosen by name: from whoever holds it", s, 0, 1); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both, t); s.swap(); is("swapped by hand", s, 2, 1);
	  s.deal(V{ { 1, "A" }, { 2, "A" }, { 3, "B" } }, both, t); is("and another plugged in: still swapped", s, 2, 1); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "B" } }, both, t); s.deal(V{}, both, t); s.deal(V{ { 5, "B" } }, both, t); is("both gone, player 2's back: player 1's meanwhile", s, 5, 0);
	  s.deal(V{ { 5, "B" } }, both, t); is("and said twice: nothing moves", s, 5, 0);
	  s.held[0] = 0; s.deal(V{ { 5, "B" } }, both, t); is("it couldn't be opened: tried again", s, 5, 0);
	  s.deal(V{ { 5, "B" }, { 6, "A" } }, both, t); is("player 1's back: each their own", s, 6, 5); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "B" } }, both, t); s.pressed(1, t); s.pressed(2, t); t += 70000; s.pressed(1, t);
	  s.deal(V{ { 2, "B" } }, both, t); is("a friend's pad put down over a minute ago: player 1's when theirs dies", s, 2, 0); }
	const std::string a1[2] = { "A", "auto" }, a2[2] = { "auto", "A" };
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, a1, t); s.pressed(1, t); s.pressed(2, t); s.deal(V{ { 2, "A" } }, a1, t); is("alike, player 1's chosen by name drops out: player 2 keeps theirs", s, 0, 2);
	  s.deal(V{ { 2, "A" }, { 3, "A" } }, a1, t); is("and it's back", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, a2, t); const uint32_t one1 = s.held[0], two = s.held[1]; s.pressed(1, t); s.pressed(2, t);
	  s.deal(V{ { one1, "A" } }, a2, t); is("alike, player 2's chosen by name drops out", s, one1, 0);
	  s.deal(V{ { 3, "A" }, { one1, "A" } }, a2, t); is("and it's back", s, one1, 3); (void)two; }
	printf(bad ? "padseatstest: %d BAD\n" : "padseatstest: all right\n", bad);
	return bad != 0;
}
