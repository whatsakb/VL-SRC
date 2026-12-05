#pragma once

class Connection;

// The settings API the in-game component calls into VapeLite.exe (FUN_14019b5f0 thread).
//
// FUN_14019b5f0: Connection on port DAT_1404fe158 (set by unrecovered code), accept, then a
// 0x50-byte server object (FUN_14017ba90, vtable 0x140447398 = { FUN_14017bae0 loop,
// FUN_14017bbc0 factory }, +8 Connection*, +0x18 running) → DAT_1404fe150; run the loop;
// FUN_14017e420 when it returns.
//
// Loop (FUN_14017bae0): while running, read a request id; 0 ends the loop. The factory
// builds a one-shot handler object per id (ctors at 0x14017c530 + 0x30*k); an id with no
// handler (18, 19, > 27) makes the thread Sleep(100) forever. Handlers read their own
// arguments and write their replies on the same connection.
namespace SettingsApi {
    // FUN_14019b5f0 — blocking; run it on its own thread.
    void serve(int port);

    // FUN_14017bae0, exposed for a connection that is already accepted.
    void loop(Connection* c);

    // FUN_14017bbc0 + slot 0 of the built handler. Returns false for an unknown id.
    bool dispatch(int id, Connection* c);
}
