// One instance per session: a second launch raises the first and exits.
#pragma once

namespace instance {

constexpr int AlreadyRunning = -2;

// The listening socket for later launches to knock on; AlreadyRunning when
// another instance answered and was asked to come forward; -1 when no
// socket could be made, in which case the app simply runs.
int claim();

// Takes one knock off the socket. Returns whether there was one.
bool accept(int listener);

void release(int listener);

} // namespace instance
