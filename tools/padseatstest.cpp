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
	using V = std::vector<pad_seats::seen>;
	const std::string both[2] = { "auto", "auto" }, one[2] = { "auto", "none" }, x2[2] = { "auto", "X" }, x1[2] = { "X", "auto" };
	{ pad_seats s; s.deal(V{ { 1, "A" } }, both); is("one pad", s, 1, 0); s.pressed(1);
	  s.deal(V{ { 2, "B" }, { 1, "A" } }, both); is("a second one SDL lists first: player 1 keeps theirs", s, 1, 2);
	  s.deal(V{ { 1, "A" } }, both); is("the second pulled out", s, 1, 0);
	  s.deal(V{ { 3, "B" }, { 1, "A" } }, both); is("and back", s, 1, 3); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, both); s.deal(V{ { 2, "B" }, { 1, "A" } }, both); is("the same before a button's pressed", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "B" } }, both); s.pressed(1); s.pressed(2);
	  s.deal(V{ { 2, "B" } }, both); is("player 1's drops out in a match: player 2's stays theirs", s, 0, 2);
	  s.deal(V{ { 2, "B" }, { 3, "A" } }, both); is("and is player 1's again", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both); s.pressed(1); s.pressed(2);
	  s.deal(V{ { 2, "A" } }, both); s.deal(V{ { 3, "A" }, { 2, "A" } }, both); is("two of the same model, player 1's back", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both); s.pressed(1);
	  s.deal(V{ { 2, "A" } }, both); is("one playing, theirs drops out: the idle one is theirs meanwhile", s, 2, 0);
	  s.deal(V{ { 2, "A" }, { 3, "A" } }, both); is("theirs back", s, 3, 2);
	  s.pressed(3); s.deal(V{ { 2, "A" }, { 3, "A" }, { 4, "A" } }, both); is("a third of the model: nothing moves", s, 3, 2); }
	{ pad_seats s; s.deal(V{ { 1, "bt" } }, both); s.pressed(1);
	  s.deal(V{ { 1, "bt" }, { 2, "usb" } }, both); is("Bluetooth, plugged in by USB: a second pad at first", s, 1, 2);
	  s.deal(V{ { 2, "usb" } }, both); is("then the Bluetooth one goes: player 1 on USB", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "bt" } }, both); s.pressed(1);
	  s.deal(V{}, both); is("none left", s, 0, 0); s.deal(V{ { 2, "usb" } }, both); is("Bluetooth gone first, then USB", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "kb", true } }, both); is("a joystick SDL doesn't know, alone", s, 1, 0);
	  s.deal(V{ { 1, "kb", true }, { 2, "A" } }, both); is("a real pad then: player 1's", s, 2, 1); }
	{ pad_seats s; s.deal(V{ { 1, "st", true } }, both); s.pressed(1);
	  s.deal(V{ { 1, "st", true }, { 2, "A" } }, both); is("but not from a stick being played on", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, one); s.deal(V{ { 2, "B" }, { 1, "A" } }, one); is("player 2 on none", s, 1, 0); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, x2); is("player 2's chosen pad not there", s, 1, 0);
	  s.deal(V{ { 1, "A" }, { 2, "X" } }, x2); is("it comes", s, 1, 2); }
	{ pad_seats s; s.deal(V{ { 1, "A" } }, x1); is("player 1's chosen pad not there: they have the one there is", s, 1, 0);
	  s.pressed(1); s.deal(V{ { 1, "A" }, { 2, "X" } }, x1); is("it comes: player 1's, the other for player 2", s, 2, 1); }
	const char *const BT = "050000004c050000e60c000000000000", *const USB = "030000004c050000e60c000000000000";
	const std::string bt1[2] = { BT, "auto" }, bt2[2] = { "auto", BT };
	{ pad_seats s; s.deal(V{ { 1, BT } }, bt1); s.pressed(1); s.deal(V{ { 1, BT }, { 2, USB } }, bt1); is("chosen by name on Bluetooth, plugged in by USB", s, 1, 2);
	  s.deal(V{ { 2, USB } }, bt1); is("the Bluetooth one goes: still player 1", s, 2, 0); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, BT } }, bt2); s.pressed(1); s.pressed(2); s.deal(V{ { 1, "A" } }, bt2); s.deal(V{ { 3, USB }, { 1, "A" } }, bt2);
	  is("player 2's from Bluetooth to USB", s, 1, 3); }
	{ pad_seats s; s.deal(V{ { 1, USB } }, both); s.pressed(1); s.deal(V{ { 1, USB } }, bt2); is("player 2's chosen isn't there: player 1's of that model stays theirs", s, 1, 0); }
	{ pad_seats s; s.deal(V{ { 1, "X" } }, both); s.pressed(1); s.deal(V{ { 1, "X" } }, x2); is("chosen by name: from whoever holds it", s, 0, 1); }
	{ pad_seats s; s.deal(V{ { 1, "A" }, { 2, "A" } }, both); s.swap(); is("swapped by hand", s, 2, 1);
	  s.deal(V{ { 1, "A" }, { 2, "A" }, { 3, "B" } }, both); is("and another plugged in: still swapped", s, 2, 1); }
	printf(bad ? "padseatstest: %d BAD\n" : "padseatstest: all right\n", bad);
	return bad != 0;
}
