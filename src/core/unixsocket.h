// Plain AF_UNIX stream sockets. QLocalSocket would bring in QtNetwork, a
// library to load before the first frame, for what is three system calls.
#pragma once

#include <QByteArray>

#include <optional>

namespace core {

// A connected socket with send and receive timeouts, or -1.
int connectUnix(const QByteArray& path, int timeoutMs);

// A bound, listening, non-blocking socket, or -1.
int listenUnix(const QByteArray& path);

bool writeAll(int fd, QByteArrayView data);

// Reads until the peer closes or the timeout passes.
QByteArray readAll(int fd);

// The process on the other end of a connected socket, or 0.
int peerPid(int fd);

// Connect, send, read the whole reply, close.
std::optional<QByteArray> unixRequest(const QByteArray& path, QByteArrayView payload, int timeoutMs = 300);

} // namespace core
